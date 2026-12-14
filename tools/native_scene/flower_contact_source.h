#pragma once

namespace native_reaction_particles {

inline std::array<Vector, 3> flower_rotation(const Vector& angles) {
    const auto [x, y, z] = angles;
    const float sx = std::sin(x), cx = std::cos(x);
    const float sy = std::sin(y), cy = std::cos(y);
    const float sz = std::sin(z), cz = std::cos(z);
    return {{{cz * cy, cz * sy * sx - sz * cx, cz * sy * cx + sz * sx},
             {sz * cy, sz * sy * sx + cz * cx, sz * sy * cx - cz * sx},
             {-sy, cy * sx, cy * cx}}};
}

inline size_t sample_flower_contact(Address emitter, const native_scene::flower_contact::Family& family,
                                   uint32_t mesh, std::span<ParticlePlacement> output) {
    const auto resource = nx::ld<Address>(emitter + 0xa0);
    const auto count = nx::ld<uint32_t>(emitter + 0x28);
    const auto active = nx::ld<uint32_t>(emitter + 0x30);
    const Attribute full_uv{1.f, 1.f, 0.f, 0.f};
    if (!resource || !count || count > emitter_limit || active >= 3 ||
        nx::ld<uint32_t>(resource + 0x954) != family.program ||
        nx::ld<uint32_t>(resource + 0x958) != UINT32_MAX ||
        nx::ld<uint64_t>(resource + 0x910) != family.model ||
        nx::ld<uint64_t>(resource + 0xa40) != family.albedo ||
        nx::ld<uint64_t>(resource + 0xa60) != family.normal ||
        nx::ld<uint64_t>(resource + 0xa80) != family.palette ||
        nx::ld<uint32_t>(resource + 0x50) != 1 ||
        nx::ld<uint32_t>(resource + 0x64) != 3 ||
        nx::ld<uint32_t>(resource + 0x70) != 1 ||
        nx::ld<Attribute>(resource + 0x2e0) != full_uv ||
        nx::ld<Attribute>(resource + 0x330) != full_uv)
        return 0;

    const auto finite = [](const auto& values) {
        return std::ranges::all_of(values, [](float value) { return std::isfinite(value); });
    };
    const auto angular = read_billboard_angular_motion(resource, 0);
    const auto gravity = nx::ld<Attribute>(resource + 0xb0);
    const auto drag = nx::ld<float>(resource + 0xc0);
    const auto origin = nx::ld<Vector>(resource + 0xd0);
    const auto scale = nx::ld<Vector>(resource + 0x600);
    const auto palette = nx::ld<float>(resource + 0xa0c);
    BillboardCurve alpha{};
    std::array<Attribute, 7> dynamic{};
    const auto buffer = nx::ld<Address>(emitter + 0x750 + active * sizeof(Address));
    if (!angular || !(drag > 0.f && drag <= 1.f) || !finite(gravity) || !finite(origin) || !finite(scale) ||
        !(palette >= 0.f && palette <= 1.f) || !read_billboard_curve(resource + 0x440, alpha, 3) ||
        !read(dynamic.data(), buffer, sizeof(dynamic)) || !std::ranges::all_of(dynamic, finite) ||
        !(dynamic[2][3] >= 0.f && dynamic[2][3] <= 1.f))
        return 0;

    std::array<Attribute, emitter_limit> positions, velocities, scales, seeds, turns;
    if (!read_attributes(emitter, 0x1d0, std::span(positions).first(count)) ||
        !read_attributes(emitter, 0x1d8, std::span(velocities).first(count)) ||
        !read_attributes(emitter, 0x1e8, std::span(scales).first(count)) ||
        !read_attributes(emitter, 0x1f0, std::span(seeds).first(count)) ||
        !read_attributes(emitter, 0x1f8, std::span(turns).first(count)))
        return 0;

    const DampedMotion motion{{gravity[0] * gravity[3], gravity[1] * gravity[3], gravity[2] * gravity[3]}, drag, 0.f};
    size_t written{};
    for (size_t i = 0; i < count && written < output.size(); ++i) {
        const float lifetime = std::trunc(positions[i][3]);
        const float age = dynamic[2][0] - velocities[i][3];
        if (!(age >= 0.f && age < lifetime && lifetime <= 600.f) ||
            !std::ranges::all_of(seeds[i], [](float seed) { return seed >= 0.f && seed <= 1.f; }))
            continue;
        const auto move = motion.displacement(velocities[i], age + dynamic[2][3]);
        Vector local{};
        for (size_t axis = 0; axis < 3; ++axis)
            local[axis] = std::fma(move[axis], scales[i][3], positions[i][axis]);
        const auto axes = flower_rotation(angular->rotation(turns[i], seeds[i], age));
        ParticlePlacement item{.mesh = mesh, .effect = UINT32_MAX, .rgba = {1.f, 1.f, 1.f, 1.f},
                               .view_aligned_model = true};
        for (size_t row = 0; row < 3; ++row) {
            const auto& basis = dynamic[4 + row];
            item.model[row * 4 + 3] = basis[3] + dot({basis[0], basis[1], basis[2]}, local);
            for (size_t axis = 0; axis < 3; ++axis)
                item.model[row * 4 + axis] = axes[row][axis] * scales[i][axis] * scale[axis] * dynamic[3][axis + 1];
        }
        item.origin_x = .5f * origin[0];
        item.origin_y = .5f * origin[1];
        item.view_offset = .5f * origin[2];
        auto& material = item.material_motion.emplace();
        material.texture_mix[1] = palette;
        material.opacity[2] = alpha.evaluate(age / lifetime)[0] * dynamic[0][3];
        material.opacity[3] = dynamic[3][0];
        if (material.opacity[2] > 0.f && material.opacity[3] > 0.f && finite(material.opacity) && finite(item.model))
            output[written++] = item;
    }
    return written;
}

inline void observe_flower_contact(Address set, const native_scene::flower_contact::Family& family, uint64_t frame) {
    const auto emitter = nx::ld<Address>(set + 0x160);
    const auto mesh = native_furniture_source::reaction_reference(family.asset, 0);
    std::array<ParticlePlacement, emitter_limit> particles;
    const auto count = emitter && mesh ? sample_flower_contact(emitter, family, *mesh, particles) : 0;
    for (auto& particle : std::span(particles).first(count)) particle.emitter_source = set;
    publish(frame, std::span(particles).first(count), set);
}

} // namespace native_reaction_particles
