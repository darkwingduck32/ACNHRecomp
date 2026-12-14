#pragma once

namespace native_reaction_particles {

inline std::array<Vector, 3> shovel_mesh_axes(const Vector& rotation) {
    const auto [x, y, z] = rotation;
    const float sx = std::sin(x), cx = std::cos(x), sy = std::sin(y), cy = std::cos(y);
    const float sz = std::sin(z), cz = std::cos(z);
    return {{{cz * cy, sz * cy, -sy},
             {sx * sy * cz - cx * sz, sx * sy * sz + cx * cz, sx * cy},
             {cx * sy * cz + sx * sz, cx * sy * sz - sx * cz, cx * cy}}};
}

inline size_t sample_shovel_contact(Address emitter, const native_scene::shovel_contact::Effect& effect,
                                    uint32_t mesh, std::span<ParticlePlacement> output) {
    constexpr size_t max_births = 64;
    const auto count = nx::ld<uint32_t>(emitter + 0x28);
    const auto active = nx::ld<uint32_t>(emitter + 0x30);
    const auto resource = nx::ld<Address>(emitter + 0xa0);
    if (!resource || !count || count > max_births || active >= 3 ||
        nx::ld<uint32_t>(resource + 0x954) != effect.program ||
        nx::ld<uint64_t>(resource + 0xa40) != effect.mask ||
        nx::ld<uint64_t>(resource + 0xa60) != effect.secondary ||
        nx::ld<uint64_t>(resource + 0xa80) != no_binding || nx::ld<uint64_t>(resource + 0x910) != effect.model.id) return 0;
    const bool stamp = effect.secondary != no_binding;
    const auto flags = nx::ld<uint32_t>(resource + 0x50);
    if (flags & ~0x7f000fu) return 0;
    const auto angular = read_billboard_angular_motion(resource, flags);
    const auto buffer = nx::ld<Address>(emitter + 0x750 + active * sizeof(Address));
    std::array<Attribute, 11> uniform{};
    std::array<Attribute, max_births> positions, velocities, scales, seeds, rotations, offsets;
    BillboardCurve growth, alpha, gain;
    if (!angular || !read(uniform.data(), buffer, sizeof(uniform)) ||
        !read_billboard_curve(resource + 0x600, growth, 3) ||
        !read_billboard_curve(resource + 0x440, alpha, 2) ||
        (stamp && !read_billboard_curve(resource + 0x540, gain, 3)) ||
        !read_attributes(emitter, 0x1d0, std::span(positions).first(count)) ||
        !read_attributes(emitter, 0x1d8, std::span(velocities).first(count)) ||
        !read_attributes(emitter, 0x1e8, std::span(scales).first(count)) ||
        !read_attributes(emitter, 0x1f0, std::span(seeds).first(count)) ||
        !read_attributes(emitter, 0x1f8, std::span(rotations).first(count)) ||
        !read_particle_uv_offsets(emitter, std::span(offsets).first(count))) return 0;

    const auto gravity = nx::ld<Attribute>(resource + 0xb0);
    const auto drag = nx::ld<float>(resource + 0xc0);
    const auto origin = nx::ld<Vector>(resource + 0xd0);
    const auto atlas = nx::ld<Attribute>(resource + 0x300);
    const auto offset = nx::ld<float>(resource + 0x2e0);
    const auto detail_atlas = stamp ? nx::ld<Attribute>(resource + 0x350) : Attribute{1.f, 1.f, 1.f, 1.f};
    const auto detail_drift = stamp ? nx::ld<Attribute>(resource + 0x310) : Attribute{};
    const auto detail_jitter = stamp ? nx::ld<Attribute>(resource + 0x320) : Attribute{};
    const auto detail_scale = stamp ? nx::ld<Attribute>(resource + 0x330) : Attribute{};
    const auto turn = stamp ? nx::ld<Attribute>(resource + 0x340) : Attribute{};
    const auto brightness = nx::ld<float>(resource + 0x3b0);
    const auto primary = nx::ld<Vector>(resource + 0x3c0);
    const auto shade = nx::ld<Vector>(resource + 0x4c0);
    const auto finite = [](const auto& values) {
        return std::ranges::all_of(values, [](float v) { return std::isfinite(v) && std::abs(v) < 100000.f; });
    };
    const auto valid_atlas = [](const auto& values) {
        return std::ranges::all_of(values, [](float v) { return v > 0.f && v <= 128.f; });
    };
    if (!(drag > 0.f && drag <= 1.f && brightness >= 0.f && brightness <= 8.f &&
          uniform[2][3] >= 0.f && uniform[2][3] <= 1.f) ||
        !std::ranges::all_of(uniform, finite) || !finite(gravity) || !finite(origin) || !finite(primary) ||
        !finite(shade) || !finite(turn) || !finite(detail_drift) || !finite(detail_jitter) || !finite(detail_scale) ||
        !valid_atlas(atlas) || detail_atlas != Attribute{1.f, 1.f, 1.f, 1.f}) return 0;
    const DampedMotion motion{{gravity[0] * gravity[3], gravity[1] * gravity[3], gravity[2] * gravity[3]}, drag, 0.f};
    const std::array emitter_axes{unit_axis({uniform[8][0], uniform[8][1], uniform[8][2]}),
                                  unit_axis({uniform[9][0], uniform[9][1], uniform[9][2]}),
                                  unit_axis({uniform[10][0], uniform[10][1], uniform[10][2]})};

    size_t written{};
    for (size_t i = 0; i < count && written < output.size(); ++i) {
        const auto lifetime = std::trunc(positions[i][3]);
        const auto elapsed = uniform[2][0] - velocities[i][3];
        if (!(elapsed >= 0.f && elapsed < lifetime && lifetime <= 600.f) || !finite(scales[i]) ||
            !std::ranges::all_of(seeds[i], [](float v) { return v >= 0.f && v <= 1.f; })) continue;
        const auto phase = elapsed / lifetime;
        const auto scale = growth.evaluate(phase);
        const auto displacement = motion.displacement(velocities[i], elapsed + uniform[2][3]);
        const auto curve = alpha.evaluate(phase)[0] * uniform[0][3];
        const auto opacity = stamp ? gain.evaluate(phase)[0] * uniform[1][3] : curve;
        ParticlePlacement particle{.mesh = mesh, .effect = static_cast<uint32_t>(effects.size()),
                                   .view_aligned_model = stamp};
        const auto axes = shovel_mesh_axes(angular->rotation(rotations[i], seeds[i], elapsed));
        const Vector size{scale[0] * scales[i][0] * uniform[3][1], scale[1] * scales[i][1] * uniform[3][2],
                          scale[2] * scales[i][2] * uniform[3][3]};
        if (stamp) {
            particle.origin_x = .5f * origin[0];
            particle.origin_y = .5f * origin[1];
            particle.view_offset = .5f * origin[2];
        }
        particle.rgba[3] = 1.f;
        auto& material = particle.material_motion.emplace();
        material.primary_uv = {atlas[0] / atlas[2], atlas[1] / atlas[3], offsets[i][0] * offset, 0.f};
        material.secondary_uv = {};
        if (stamp) {
            // The second mask rotates about its center before the authored time and seed scale and translation.
            for (size_t axis = 0; axis < 2; ++axis)
                material.secondary_uv[axis] = std::fma(elapsed, detail_jitter[axis + 2],
                    std::fma(seeds[i][axis], detail_scale[axis + 2], detail_scale[axis + 2] + detail_scale[axis]));
            material.secondary_uv[2] = .5f + offsets[i][1] * detail_scale[0] + std::fma(-elapsed, detail_drift[0],
                std::fma(seeds[i][0] * detail_jitter[0], -2.f, detail_drift[2] + detail_jitter[0]));
            material.secondary_uv[3] = .5f + std::fma(elapsed, detail_drift[1],
                std::fma(seeds[i][1] * detail_jitter[1], -2.f, detail_drift[3] + detail_jitter[1]));
            material.mask_uv = {-std::fma(elapsed, turn[0], std::fma(seeds[i][2], turn[2], turn[2] + turn[1])),
                               (flags & 0x200000u) && seeds[i][2] > .5f ? 1.f : 0.f,
                               (flags & 0x400000u) && seeds[i][3] > .5f ? 1.f : 0.f, 0.f};
        }
        material.opacity = {1.f, stamp ? curve : 0.f, opacity, uniform[3][0]};
        for (size_t row = 0; row < 3; ++row) {
            particle.rgba[row] = primary[row] * uniform[0][row] * brightness;
            material.texture_mix[row] = shade[row] * uniform[1][row] * brightness;
            const auto& basis = uniform[4 + row];
            auto& center = particle.model[row * 4 + 3];
            center = basis[3];
            for (size_t axis = 0; axis < 3; ++axis)
                center += basis[axis] * std::fma(displacement[axis], scales[i][3], positions[i][axis]);
            const Vector emitter_row{emitter_axes[0][row], emitter_axes[1][row], emitter_axes[2][row]};
            for (size_t axis = 0; axis < 3; ++axis) {
                auto& coefficient = particle.model[row * 4 + axis];
                coefficient = (stamp ? axes[axis][row] : dot(emitter_row, axes[axis])) * size[axis];
                if (!stamp) center += .5f * origin[axis] * coefficient;
            }
        }
        if (opacity > 0.f && material.opacity[3] > 0.f && finite(material.opacity) &&
            finite(material.primary_uv) && finite(material.secondary_uv) && finite(material.mask_uv) &&
            finite(material.texture_mix) && finite(particle.model) && finite(particle.rgba))
            output[written++] = particle;
    }
    return written;
}

inline void observe_shovel_contact(Address set, const native_scene::shovel_contact::Effect& effect, uint64_t frame) {
    const auto emitter = nx::ld<Address>(set + 0x160);
    const auto mesh = native_furniture_source::reaction_reference(effect.name, 0);
    std::array<ParticlePlacement, 64> particles;
    const auto count = emitter && mesh ? sample_shovel_contact(emitter, effect, *mesh, particles) : 0;
    for (auto& particle : std::span(particles).first(count)) particle.emitter_source = set;
    publish(frame, std::span(particles).first(count), set);
}

}
