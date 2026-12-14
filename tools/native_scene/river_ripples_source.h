#pragma once

namespace native_reaction_particles {

inline bool matches_river_ripple(Address resource, const native_scene::river_ripples::Layer& layer) {
    using namespace native_scene::river_ripples;
    return nx::ld<uint32_t>(resource + 0x954) == layer.program &&
           nx::ld<uint32_t>(resource + 0x958) == UINT32_MAX &&
           nx::ld<uint8_t>(resource + 0x792) == 0 &&
           nx::ld<uint64_t>(resource + 0x910) == (layer.geometry ? layer.geometry->id : unbound) &&
           nx::ld<uint64_t>(resource + 0xa40) == primary_texture &&
           nx::ld<uint64_t>(resource + 0xa60) == layer.secondary_texture;
}

inline bool read_river_ripple_color(Address resource, bool palette, BillboardCurve& color) {
    const auto count = nx::ld<uint32_t>(resource + 0x60);
    if (!palette) return read_billboard_color(resource + 0x3c0, color, count);
    if (!count || count > color.keys.size()) return false;
    const auto entries = std::span(color.keys).first(count);
    if (!read(entries.data(), resource + 0x3c0, entries.size_bytes())) return false;
    for (const auto& entry : entries)
        if (entry[3] != 0.f || !std::ranges::all_of(entry, [](float v) { return std::isfinite(v) && v >= 0.f; }))
            return false;
    color.count = count;
    return true;
}

inline size_t sample_river_ripple(Address emitter, Address resource, const native_scene::river_ripples::Layer& layer,
                                  uint32_t mesh, Address set, std::span<ParticlePlacement> output) {
    namespace ripples = native_scene::river_ripples;
    const auto count = std::min(size_t(nx::ld<uint32_t>(emitter + 0x28)), emitter_limit);
    const auto slot = nx::ld<uint32_t>(emitter + 0x30);
    if (!count || slot >= 3) return 0;
    const auto buffer = nx::ld<Address>(emitter + 0x750 + sizeof(Address) * slot);
    std::array<Attribute, 7> dynamic{};
    std::array<Attribute, emitter_limit> position, birth, size, seed, rotation, basis_x, basis_y, basis_z, uv;
    if (!read(dynamic.data(), buffer, sizeof(dynamic)) ||
        !read_attributes(emitter, 0xc8, {position.data(), count}) ||
        !read_attributes(emitter, 0xd0, {birth.data(), count}) ||
        !read_attributes(emitter, 0xe0, {size.data(), count}) ||
        !read_attributes(emitter, 0xe8, {seed.data(), count}) ||
        !read_attributes(emitter, 0xf0, {rotation.data(), count}) ||
        !read_particle_uv_offsets(emitter, {uv.data(), count})) return 0;

    const bool world = nx::ld<Address>(emitter + 0x108) || nx::ld<Address>(emitter + 0x110) ||
                       nx::ld<Address>(emitter + 0x118);
    if (world && (!read_attributes(emitter, 0x108, {basis_x.data(), count}) ||
                  !read_attributes(emitter, 0x110, {basis_y.data(), count}) ||
                  !read_attributes(emitter, 0x118, {basis_z.data(), count}))) return 0;

    BillboardCurve growth{}, primary_color{}, secondary_color{}, primary_alpha{}, secondary_alpha{};
    if (!read_billboard_curve(resource + 0x600, growth, nx::ld<uint32_t>(resource + 0x70)) ||
        !read_river_ripple_color(resource, layer.primary_palette(), primary_color) ||
        !read_billboard_color(resource + 0x4c0, secondary_color, nx::ld<uint32_t>(resource + 0x68)) ||
        !read_billboard_curve(resource + 0x440, primary_alpha, nx::ld<uint32_t>(resource + 0x64)) ||
        !read_billboard_curve(resource + 0x540, secondary_alpha, nx::ld<uint32_t>(resource + 0x6c))) return 0;

    const auto finite = [](const auto& row) {
        return std::ranges::all_of(row, [](float value) { return std::isfinite(value); });
    };
    const auto primary_scroll = nx::ld<Attribute>(resource + 0x2c0);
    const auto secondary_scroll = nx::ld<Attribute>(resource + 0x310);
    const auto primary_rate = nx::ld<Attribute>(resource + 0x2d0);
    const auto secondary_rate = nx::ld<Attribute>(resource + 0x320);
    const auto primary_scale = nx::ld<Attribute>(resource + 0x2e0);
    const auto secondary_scale = nx::ld<Attribute>(resource + 0x330);
    const float brightness = nx::ld<float>(resource + 0x3b0);
    const auto angular = read_billboard_angular_motion(resource, nx::ld<uint32_t>(resource + 0x50));
    if (!finite(primary_scroll) || !finite(secondary_scroll) || !finite(primary_rate) ||
        !finite(secondary_rate) || !finite(primary_scale) || !finite(secondary_scale) ||
        !(brightness >= 0.f && brightness <= 8.f) || !angular ||
        !std::ranges::all_of(dynamic, finite) || dynamic[0][3] < 0 || dynamic[1][3] < 0 ||
        dynamic[3][0] < 0) return 0;

    const bool pole = layer.geometry == &ripples::ring;
    const bool difference_color = layer.program != 0x4ba;
    const auto uv_transform = [](const Attribute& scale, const Attribute& scroll, const Attribute& rate,
                                 const Attribute& noise, float age, float offset, float repeat) -> Attribute {
        return {scale[0], scale[1], std::remainder(.5f * (1.f - scale[0]) + scale[0] *
                    (offset - age * scroll[0] + (noise[0] - .5f) * (2.f * rate[0] + scale[2]) +
                     age * rate[2]), repeat),
                std::remainder(.5f * (1.f - scale[1]) + scale[1] *
                    (age * scroll[1] + (noise[0] - .5f) * (2.f * rate[1] + scale[3]) +
                     age * rate[3]), repeat)};
    };
    size_t written = 0;
    for (size_t i = 0; i < count && written < output.size(); ++i) {
        const float age = dynamic[2][0] - birth[i][3];
        const float life = std::trunc(position[i][3]);
        if (!(age >= 0.f && age < life && life <= 4096.f) || !finite(position[i]) ||
            !finite(size[i]) || !finite(rotation[i]) || !finite(uv[i]) ||
            !std::ranges::all_of(seed[i], [](float value) { return value >= 0.f && value <= 1.f; })) continue;
        const float progress = age / life;
        const auto radius = growth.evaluate(progress);
        const auto primary = layer.primary_palette()
            ? primary_color.keys[std::min(uint32_t(seed[i][0] * primary_color.count), primary_color.count - 1)]
            : primary_color.evaluate(progress);
        const auto secondary = secondary_color.evaluate(progress);
        const auto euler = angular->rotation(rotation[i], seed[i], age);
        const float cx = std::cos(euler[0]), sx = std::sin(euler[0]);
        const float cy = std::cos(euler[1]), sy = std::sin(euler[1]);
        const float cz = std::cos(euler[2]), sz = std::sin(euler[2]);
        const std::array<Vector, 3> axes{{
            {cz * cy, sz * cy, -sy},
            {cz * sy * sx - sz * cx, sz * sy * sx + cz * cx, cy * sx},
            {cz * sy * cx + sz * sx, sz * sy * cx - cz * sx, cy * cx},
        }};
        const std::array basis = world ? std::array{basis_x[i], basis_y[i], basis_z[i]}
                                      : std::array{dynamic[4], dynamic[5], dynamic[6]};
        ParticlePlacement particle{.mesh = mesh, .effect = static_cast<uint32_t>(effects.size()),
                                   .rgba = {0.f, 0.f, 0.f, 1.f}, .emitter_source = set};
        auto& material = particle.material_motion.emplace();
        material.primary_uv = uv_transform(primary_scale, primary_scroll, primary_rate, seed[i], age, uv[i][0], 2.f);
        material.secondary_uv = uv_transform(secondary_scale, secondary_scroll, secondary_rate, seed[i], age, uv[i][1], 1.f);
        material.opacity = {1.f, primary_alpha.evaluate(progress)[0] * dynamic[0][3],
                            secondary_alpha.evaluate(progress)[0] * dynamic[1][3], dynamic[3][0]};
        // Ripple materials use the generic blend row for the second color and its detail-map contribution.
        material.texture_mix[3] = difference_color ? 1.f : 0.f;
        if (material.opacity[2] <= 0.f || material.opacity[3] <= 0.f) continue;

        for (size_t row = 0; row < 3; ++row) {
            particle.rgba[row] = primary[row] * dynamic[0][row] * brightness;
            material.texture_mix[row] = secondary[row] * dynamic[1][row] * brightness;
            particle.model[row * 4 + 3] = basis[row][3];
            for (size_t axis = 0; axis < 3; ++axis) {
                particle.model[row * 4 + 3] += position[i][axis] * basis[row][axis];
                auto direction = axes[axis];
                // The ribbons and glow sprite are authored in XY. The pole mesh is already horizontal.
                if (!pole) direction = {direction[0], direction[2], -direction[1]};
                const float scale = radius[axis] * size[i][axis] * dynamic[3][axis + 1];
                particle.model[row * 4 + axis] =
                    scale * (basis[row][0] * direction[0] + basis[row][1] * direction[1] + basis[row][2] * direction[2]);
            }
        }
        if (finite(particle.model) && finite(particle.rgba) && finite(material.primary_uv) &&
            finite(material.secondary_uv) && finite(material.opacity) && finite(material.texture_mix))
            output[written++] = particle;
    }
    return written;
}

inline void observe_river_ripple(Address set, const native_scene::river_ripples::Effect& effect) {
    std::array<ParticlePlacement, emitter_limit> particles;
    size_t count = 0;
    auto emitter = nx::ld<Address>(set + 0x160);
    for (size_t index = 0; emitter && index < effect.layer_count() && count < particles.size();
         ++index, emitter = nx::ld<Address>(emitter + 0x80)) {
        const auto resource = nx::ld<Address>(emitter + 0xa0);
        if (!resource) continue;
        for (uint32_t layer = 0; layer < effect.layer_count(); ++layer) {
            if (!matches_river_ripple(resource, effect.layers[layer])) continue;
            if (const auto mesh = native_furniture_source::reaction_reference(effect.name, layer))
                count += sample_river_ripple(emitter, resource, effect.layers[layer], *mesh, set,
                                             std::span(particles).subspan(count));
            break;
        }
    }
    publish(nx::g_frame.load(std::memory_order_relaxed), std::span(particles).first(count), set);
}

}  // namespace native_reaction_particles
