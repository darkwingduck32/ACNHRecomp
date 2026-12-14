#pragma once

namespace native_reaction_particles {

inline size_t sample_shovel_opening(Address emitter, Address resource, const native_scene::shovel_opening::Material& asset,
                                    uint32_t program, uint32_t mesh, std::span<ParticlePlacement> output) {
    using native_scene::shovel_opening::Surface;
    constexpr size_t max_births = 32;
    const auto count = nx::ld<uint32_t>(emitter + 0x28);
    const auto active = nx::ld<uint32_t>(emitter + 0x30);
    if (!count || count > max_births || active >= 3 ||
        nx::ld<uint64_t>(resource + 0xa40) != asset.albedo || nx::ld<uint64_t>(resource + 0xa60) != asset.normal ||
        nx::ld<uint64_t>(resource + 0xa80) != asset.palette ||
        nx::ld<uint64_t>(resource + 0x910) != (asset.model ? asset.model->id : no_binding)) return 0;
    const bool paletted = asset.surface == Surface::palette_clump;
    const bool clump = paletted || asset.surface == Surface::clump;
    const bool stamp = asset.surface == Surface::stamp;
    const auto flags = nx::ld<uint32_t>(resource + 0x50);
    const auto angular = read_billboard_angular_motion(resource, flags);
    const auto buffer = nx::ld<Address>(emitter + 0x750 + active * sizeof(Address));
    const auto palette_row = paletted ? leaf_palette_row(emitter) : std::optional<float>{0.f};
    std::array<Attribute, 7> uniform{};
    std::array<Attribute, max_births> positions, velocities, scales, seeds, rotations, offsets;
    BillboardCurve growth, alpha;
    const uint32_t growth_keys = clump ? 1 : program == 0x47a ? 2 : 3;
    if (!angular || !palette_row || !read(uniform.data(), buffer, sizeof(uniform)) ||
        !read_billboard_curve(resource + 0x600, growth, growth_keys) ||
        (stamp && !read_billboard_curve(resource + 0x440, alpha, 3)) ||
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
    const auto source_offset = nx::ld<float>(resource + 0x2e0);
    const auto normal_atlas = clump ? nx::ld<Attribute>(resource + 0x350) : Attribute{1.f, 1.f, 1.f, 1.f};
    const auto normal_offset = clump ? nx::ld<float>(resource + 0x330) : 0.f;
    const auto brightness = nx::ld<float>(resource + 0x3b0);
    const auto tint = nx::ld<Vector>(resource + 0x3c0);
    const auto shade = nx::ld<Vector>(resource + 0x4c0);
    const auto constant_alpha = nx::ld<float>(resource + 0x440) * uniform[0][3];
    const auto constant_gain = nx::ld<float>(resource + 0x540) * uniform[1][3];
    const auto finite = [](const auto& values) {
        return std::ranges::all_of(values, [](float v) { return std::isfinite(v) && std::abs(v) < 100000.f; });
    };
    const auto valid_atlas = [](const auto& values) {
        return std::ranges::all_of(values, [](float v) { return v > 0.f && v <= 128.f; });
    };
    if (!(drag > 0.f && drag <= 1.f && brightness >= 0.f && brightness <= 8.f && uniform[2][3] >= 0.f &&
          uniform[2][3] <= 1.f) || !std::ranges::all_of(uniform, finite) || !finite(gravity) ||
        !finite(origin) || !finite(tint) || !finite(shade) || !valid_atlas(atlas) || !valid_atlas(normal_atlas)) return 0;
    const DampedMotion motion{{gravity[0] * gravity[3], gravity[1] * gravity[3], gravity[2] * gravity[3]}, drag, 0.f};

    size_t written{};
    for (size_t i = 0; i < count && written < output.size(); ++i) {
        const auto lifetime = std::trunc(positions[i][3]);
        const auto elapsed = uniform[2][0] - velocities[i][3];
        if (!(elapsed >= 0.f && elapsed < lifetime && lifetime <= 600.f) || !finite(scales[i]) ||
            !std::ranges::all_of(seeds[i], [](float v) { return v >= 0.f && v <= 1.f; })) continue;
        const auto phase = elapsed / lifetime;
        const auto scale = growth.evaluate(phase);
        const auto displacement = motion.displacement(velocities[i], elapsed + uniform[2][3]);
        ParticlePlacement particle{.mesh = mesh, .effect = static_cast<uint32_t>(effects.size()), .billboard = !asset.model};
        const auto rotation = angular->rotation(rotations[i], seeds[i], elapsed);
        const Vector size{scale[0] * scales[i][0] * uniform[3][1], scale[1] * scales[i][1] * uniform[3][2],
                          scale[2] * scales[i][2] * uniform[3][3]};
        if (particle.billboard) {
            particle.billboard_rotation = rotation;
            particle.billboard_scale = {.5f * size[0], .5f * size[1], 1.f};
            particle.origin_x = origin[0];
            particle.origin_y = origin[1];
            particle.view_offset = .5f * origin[2];
        }
        const auto axes = rotated_billboard_axes(rotation);
        const std::array model_axes{axes[0], axes[1], cross(axes[0], axes[1])};
        particle.rgba[3] = 1.f;
        auto& lanes = particle.material_motion.emplace();
        lanes.primary_uv = {atlas[0] / atlas[2], atlas[1] / atlas[3], offsets[i][0] * source_offset, 0.f};
        lanes.secondary_uv = clump ? native_scene::ParticleMaterialParameters::Row{normal_atlas[0] / normal_atlas[2],
            normal_atlas[1] / normal_atlas[3], offsets[i][1] * normal_offset, 0.f} : native_scene::ParticleMaterialParameters::Row{};
        if (stamp) {
            const auto threshold = 1.f - alpha.evaluate(phase)[0] * uniform[0][3];
            lanes.opacity = {1.f, threshold, 2.f, uniform[3][0]};
        } else {
            const auto coverage = clump ? constant_alpha * constant_gain : std::clamp(2.f * constant_alpha, 0.f, 1.f);
            lanes.opacity = {1.f, 0.f, coverage, uniform[3][0]};
        }
        for (size_t row = 0; row < 3; ++row) {
            particle.rgba[row] = tint[row] * uniform[0][row] * brightness;
            lanes.texture_mix[row] = shade[row] * uniform[1][row] * brightness;
            const auto& basis = uniform[4 + row];
            auto& center = particle.model[row * 4 + 3];
            center = basis[3];
            for (size_t axis = 0; axis < 3; ++axis)
                center += basis[axis] * std::fma(displacement[axis], scales[i][3], positions[i][axis]);
            if (asset.model) {
                const Vector direction{basis[0], basis[1], basis[2]};
                for (size_t axis = 0; axis < 3; ++axis) {
                    auto& coefficient = particle.model[row * 4 + axis];
                    coefficient = dot(direction, model_axes[axis]) * size[axis];
                    center += .5f * origin[axis] * coefficient;
                }
            }
        }
        if (paletted) lanes.texture_mix = {lanes.texture_mix[0], *palette_row, 0.f, 0.f};
        if (lanes.opacity[2] > 0.f && lanes.opacity[3] > 0.f && finite(lanes.opacity) && finite(lanes.primary_uv) &&
            finite(lanes.secondary_uv) && finite(lanes.texture_mix) && finite(particle.model) && finite(particle.rgba) &&
            finite(particle.billboard_scale) && finite(rotation))
            output[written++] = particle;
    }
    return written;
}

inline void observe_shovel_opening(Address set, const native_scene::shovel_opening::Effect& effect, uint64_t frame) {
    std::array<Address, 3> emitters{};
    std::array<ParticlePlacement, 96> particles;
    size_t count{};
    const auto active = std::span(emitters).first(effect.count);
    if (!read(active.data(), set + 0x160, active.size_bytes())) return;
    for (size_t slot = 0; slot < active.size(); ++slot) {
        const auto emitter = active[slot];
        const auto preceding = active.first(slot);
        if (!emitter || std::ranges::find(preceding, emitter) != preceding.end()) continue;
        const auto resource = nx::ld<Address>(emitter + 0xa0);
        if (!resource) continue;
        const auto program = nx::ld<uint32_t>(resource + 0x954);
        const auto* asset = native_scene::shovel_opening::material(effect, program);
        if (!asset) continue;
        if (const auto mesh = native_furniture_source::reaction_reference(asset->name, asset->slot))
            count += sample_shovel_opening(emitter, resource, *asset, program, *mesh, std::span(particles).subspan(count));
    }
    for (auto& particle : std::span(particles).first(count)) particle.emitter_source = set;
    publish(frame, std::span(particles).first(count), set);
}

}
