#pragma once

namespace native_reaction_particles {

inline size_t sample_fire_ignition(Address set, Address emitter, Address resource, uint32_t mesh,
                                   std::span<ParticlePlacement> output) {
    namespace ignition = native_scene::fire_ignition;
    constexpr size_t max_births = 16;
    const auto count = nx::ld<uint32_t>(emitter + 0x28);
    const auto slot = nx::ld<uint32_t>(emitter + 0x30);
    if (!count || count > max_births || slot >= 3 || nx::ld<uint8_t>(resource + 0x792) != 1 ||
        nx::ld<uint32_t>(resource + 0x958) != UINT32_MAX || nx::ld<uint64_t>(resource + 0x910) != ignition::model_id ||
        nx::ld<uint64_t>(resource + 0xa40) != ignition::texture_ids[0] ||
        nx::ld<uint64_t>(resource + 0xa60) != ignition::texture_ids[1] ||
        nx::ld<uint64_t>(resource + 0xa80) != ignition::texture_ids[2]) return 0;

    const auto buffer = nx::ld<Address>(emitter + 0x750 + sizeof(Address) * slot);
    std::array<Attribute, 7> uniform{};
    std::array<Attribute, max_births> positions, speeds, scales, seeds, offsets;
    BillboardCurve growth{}, color{}, mask{}, opacity{}, optics{};
    if (!read(uniform.data(), buffer, sizeof(uniform)) ||
        !read_attributes(emitter, 0x1d0, std::span(positions).first(count)) ||
        !read_attributes(emitter, 0x1d8, std::span(speeds).first(count)) ||
        !read_attributes(emitter, 0x1e8, std::span(scales).first(count)) ||
        !read_attributes(emitter, 0x1f0, std::span(seeds).first(count)) ||
        !read_particle_uv_offsets(emitter, std::span(offsets).first(count)) ||
        !read_billboard_curve(resource + 0x600, growth, nx::ld<uint32_t>(resource + 0x70)) ||
        !read_billboard_color(resource + 0x3c0, color, nx::ld<uint32_t>(resource + 0x60)) ||
        !read_billboard_color(resource + 0x4c0, mask, nx::ld<uint32_t>(resource + 0x68)) ||
        !read_billboard_curve(resource + 0x540, opacity, nx::ld<uint32_t>(resource + 0x6c)) ||
        !read_billboard_curve(resource + 0x680, optics, nx::ld<uint32_t>(resource + 0x74))) return 0;

    const auto finite = [](const auto& row) {
        return std::ranges::all_of(row, [](float value) { return std::isfinite(value); });
    };
    const auto drag = nx::ld<float>(resource + 0xc0);
    const auto origin = nx::ld<Vector>(resource + 0xd0);
    const auto flicker = nx::ld<Attribute>(resource + 0xe0);
    const auto flicker_offset = nx::ld<Attribute>(resource + 0xf0);
    const auto flags = nx::ld<uint32_t>(resource + 0x50);
    const bool share_seed = (nx::ld<uint32_t>(resource + 0x54) & 1u) != 0;
    const auto silhouette_uv = nx::ld<Attribute>(resource + 0x2e0);
    const auto noise_scroll = nx::ld<Attribute>(resource + 0x310);
    const auto noise_jitter = nx::ld<Attribute>(resource + 0x320);
    const auto noise_uv = nx::ld<Attribute>(resource + 0x330);
    const auto brightness = nx::ld<float>(resource + 0x3b0);
    const auto erosion = nx::ld<float>(resource + 0x440) * uniform[0][3];
    if (!(drag > 0.f && drag <= 1.f && flicker[2] > 0.f && brightness > 0.f && brightness <= 8.f) ||
        nx::ld<float>(resource + 0xbc) != 0.f || origin[2] != 0.f || !finite(origin) || !finite(flicker) ||
        !finite(flicker_offset) || !finite(silhouette_uv) || !finite(noise_scroll) || !finite(noise_jitter) ||
        !finite(noise_uv) || !std::isfinite(erosion) || !std::ranges::all_of(uniform, finite)) return 0;

    const DampedMotion motion{{}, drag, 0.f};
    size_t written{};
    for (size_t i = 0; i < count && written < output.size(); ++i) {
        const float life = std::trunc(positions[i][3]);
        const float age = uniform[2][0] - speeds[i][3];
        if (!(age >= 0.f && age < life && life <= 600.f) || !finite(positions[i]) || !finite(speeds[i]) ||
            !finite(scales[i]) || !finite(offsets[i]) ||
            !std::ranges::all_of(seeds[i], [](float v) { return v >= 0.f && v <= 1.f; })) continue;
        const float progress = age / life;
        const auto size = growth.evaluate(progress);
        const auto shape = color.evaluate(progress);
        const auto rim = mask.evaluate(progress);
        const auto controls = optics.evaluate(progress);
        const auto before = motion.displacement(speeds[i], age);
        const auto after = motion.displacement(speeds[i], age + uniform[2][3]);
        const float wave = (age + flicker_offset[2]) / flicker[2] + seeds[i][0] * flicker_offset[0];
        const float fraction = wave - std::floor(wave);
        const float strength = (flags & 1u ? 1.f - flicker[0] * (.5f + .5f * std::cos(wave * 2.f * std::numbers::pi_v<float>)) : 0.f) +
                               (flags & 2u ? std::abs(1.f - flicker[0] * fraction) : 0.f) +
                               (flags & 4u ? std::abs(1.f - (fraction >= .5f ? 0.f : flicker[0])) : 0.f);
        ParticlePlacement flame{.mesh = mesh, .effect = static_cast<uint32_t>(effects.size()),
            .rgba = {shape[2] * brightness * uniform[0][2], 0.f, 0.f, strength * uniform[3][0]},
            .billboard_scale = {size[0] * scales[i][0] * uniform[3][1], size[1] * scales[i][1] * uniform[3][2],
                                size[2] * scales[i][2] * uniform[3][3]},
            .billboard = true, .direction_aligned_model = true, .origin_y = .5f * origin[1], .origin_x = .5f * origin[0],
            .emitter_source = set};
        for (size_t row = 0; row < 3; ++row) {
            const auto& basis = uniform[4 + row];
            auto& center = flame.model[4 * row + 3];
            center = basis[3];
            for (size_t axis = 0; axis < 3; ++axis) {
                center += basis[axis] * std::fma(after[axis], scales[i][3], positions[i][axis]);
                const float step = uniform[2][3] > 0.f ? after[axis] - before[axis] : speeds[i][axis];
                flame.billboard_direction[row] += basis[axis] * step;
            }
        }
        auto& material = flame.material_motion.emplace();
        material.primary_uv = {silhouette_uv[0], silhouette_uv[1],
            .5f * (1.f - silhouette_uv[0]) + offsets[i][0] * silhouette_uv[0], .5f * (1.f - silhouette_uv[1])};
        const float noise_u = noise_uv[0] + age * noise_jitter[2];
        const float noise_v = noise_uv[1] + age * noise_jitter[3];
        material.secondary_uv = {noise_u, noise_v, .5f * (1.f - noise_u) + offsets[i][1] * noise_uv[0] -
            age * noise_scroll[0] - noise_scroll[2] + (2.f * seeds[i][share_seed ? 0 : 1] - 1.f) * noise_jitter[0],
            .5f * (1.f - noise_v) + age * noise_scroll[1] + noise_scroll[3] -
            (2.f * seeds[i][share_seed ? 1 : 2] - 1.f) * noise_jitter[1]};
        material.mask_uv = {shape[0] * brightness * uniform[0][0], rim[0] * brightness * uniform[1][0],
                            rim[1] * brightness * uniform[1][1], shape[1] * brightness * uniform[0][1]};
        material.texture_mix = {controls[0], controls[1], controls[2], erosion};
        material.opacity = {1.f, rim[2] * brightness * uniform[1][2], opacity.evaluate(progress)[0] * uniform[1][3], 1.f};
        if (flame.rgba[3] > 0.f && material.opacity[2] > 0.f && controls[2] > 0.f &&
            std::ranges::all_of(flame.billboard_scale, [](float v) { return v > 0.f && std::isfinite(v); }) &&
            finite(flame.model) && finite(flame.rgba) && finite(flame.billboard_direction) && finite(material.primary_uv) &&
            finite(material.secondary_uv) && finite(material.mask_uv) && finite(material.opacity)) output[written++] = flame;
    }
    return written;
}

}
