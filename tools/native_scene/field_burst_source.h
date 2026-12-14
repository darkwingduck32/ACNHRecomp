#pragma once

namespace native_reaction_particles {

inline size_t sample_field_burst(Address emitter, const native_scene::field_bursts::Profile& profile,
                                 uint32_t mesh, std::span<ParticlePlacement> output) {
    const auto count = nx::ld<uint32_t>(emitter + 0x28);
    const auto active = nx::ld<uint32_t>(emitter + 0x30);
    const auto resource = nx::ld<Address>(emitter + 0xa0);
    if (!resource || !count || count > emitter_limit || active >= 3 ||
        nx::ld<uint32_t>(resource + 0x954) != profile.program ||
        nx::ld<uint64_t>(resource + 0xa40) != profile.texture ||
        nx::ld<uint64_t>(resource + 0xa60) != profile.normal || nx::ld<uint64_t>(resource + 0xa80) != no_binding)
        return 0;
    const bool net = profile.program == 0x1b8;
    const bool mapped = profile.normal != native_scene::field_bursts::no_normal;
    const bool scaled_opacity = net || !profile.depth_fade;
    const auto flags = nx::ld<uint32_t>(resource + 0x50);
    const uint32_t supported_flags = (profile.depth_fade ? 0x3f0001u : 0x3f0009u) | (mapped ? 0x400000u : 0u);
    if (flags & ~supported_flags) return 0;
    const auto angular = scaled_opacity ? read_billboard_angular_motion(resource, flags) : std::nullopt;
    const auto buffer = nx::ld<Address>(emitter + 0x750 + active * sizeof(Address));
    std::array<Attribute, 4> dynamic{};
    std::array<Attribute, emitter_limit> positions, velocities, scales, seeds, rotations, row_x, row_y, row_z, custom;
    BillboardCurve growth, alpha, gain;
    if ((scaled_opacity && !angular) || !read(dynamic.data(), buffer, sizeof(dynamic)) ||
        !read_billboard_curve(resource + 0x600, growth, net ? 3 : 4) ||
        !read_billboard_curve(resource + 0x440, alpha, nx::ld<uint32_t>(resource + 0x64)) ||
        (!scaled_opacity && !read_billboard_curve(resource + 0x540, gain, 3)) ||
        !read_attributes(emitter, 0x1d0, std::span(positions).first(count)) ||
        !read_attributes(emitter, 0x1d8, std::span(velocities).first(count)) ||
        !read_attributes(emitter, 0x1e8, std::span(scales).first(count)) ||
        !read_attributes(emitter, 0x1f0, std::span(seeds).first(count)) ||
        (angular && !read_attributes(emitter, 0x1f8, std::span(rotations).first(count))) ||
        !read_attributes(emitter, 0x108, std::span(row_x).first(count)) ||
        !read_attributes(emitter, 0x110, std::span(row_y).first(count)) ||
        !read_attributes(emitter, 0x118, std::span(row_z).first(count)) ||
        !read_particle_uv_offsets(emitter, std::span(custom).first(count))) return 0;

    const auto gravity = nx::ld<Attribute>(resource + 0xb0);
    const auto drag = nx::ld<float>(resource + 0xc0);
    const auto origin = nx::ld<Vector>(resource + 0xd0);
    const auto atlas = nx::ld<Attribute>(resource + 0x300);
    const auto texture_offset = nx::ld<float>(resource + 0x2e0);
    const auto normal_atlas = mapped ? nx::ld<Attribute>(resource + 0x350) : Attribute{};
    const auto normal_offset = mapped ? nx::ld<float>(resource + 0x330) : 0.f;
    const auto texture_rotation = nx::ld<Attribute>(resource + 0x2f0);
    const auto brightness = nx::ld<float>(resource + 0x3b0);
    const auto color = nx::ld<Vector>(resource + 0x3c0);
    const auto shade = nx::ld<Vector>(resource + 0x4c0);
    const auto stretch = net ? nx::ld<float>(resource + 0x5f0) : 0.f;
    const auto distance_limit = net ? nx::ld<float>(resource + 0x5e0) : 0.f;
    const auto finite = [](const auto& v) {
        return std::ranges::all_of(v, [](float x) { return std::isfinite(x) && std::abs(x) < 100000.f; });
    };
    if (!(drag > 0.f && drag <= 1.f && dynamic[2][3] >= 0.f && dynamic[2][3] <= 1.f) ||
        !std::ranges::all_of(dynamic, finite) || !finite(gravity) || !finite(origin) || !finite(atlas) ||
        !finite(texture_rotation) || !finite(color) || !finite(shade) ||
        !(atlas[0] > 0.f && atlas[1] > 0.f && atlas[2] > 0.f && atlas[3] > 0.f) ||
        !(brightness >= 0.f && brightness <= 8.f && stretch >= 0.f && stretch <= 8.f && distance_limit >= 0.f)) return 0;
    if (mapped && !(finite(normal_atlas) && normal_atlas[0] > 0.f && normal_atlas[1] > 0.f &&
                    normal_atlas[2] > 0.f && normal_atlas[3] > 0.f)) return 0;
    const DampedMotion motion{{gravity[0] * gravity[3], gravity[1] * gravity[3], gravity[2] * gravity[3]}, drag, stretch};

    size_t written{};
    for (size_t i = 0; i < count && written < output.size(); ++i) {
        const float lifetime = std::trunc(positions[i][3]);
        const float elapsed = dynamic[2][0] - velocities[i][3];
        if (!(elapsed >= 0.f && elapsed < lifetime && lifetime <= 600.f) || !finite(scales[i]) ||
            !std::ranges::all_of(seeds[i], [](float v) { return v >= 0.f && v <= 1.f; })) continue;
        const auto progress = elapsed / lifetime;
        const auto shape = growth.evaluate(progress);
        const std::array basis{row_x[i], row_y[i], row_z[i]};
        auto birth_motion = motion;
        if (mapped) {
            for (size_t axis = 0; axis < 3; ++axis)
                birth_motion.acceleration[axis] = basis[0][axis] * motion.acceleration[0] +
                    basis[1][axis] * motion.acceleration[1] + basis[2][axis] * motion.acceleration[2];
        }
        const auto before = birth_motion.displacement(velocities[i], elapsed);
        const auto after = birth_motion.displacement(velocities[i], elapsed + dynamic[2][3]);
        ParticlePlacement particle{.mesh = mesh, .effect = static_cast<uint32_t>(effects.size()), .billboard = true};
        particle.billboard_scale = {.5f * shape[0] * scales[i][0] * dynamic[3][1],
                                    .5f * shape[1] * scales[i][1] * dynamic[3][2], 1.f};
        particle.origin_x = origin[0];
        particle.origin_y = origin[1];
        particle.view_offset = .5f * origin[2];
        if (angular) particle.billboard_rotation = angular->rotation(rotations[i], seeds[i], elapsed);
        auto& material = particle.material_motion.emplace();
        material.primary_uv = {atlas[0] / atlas[2], atlas[1] / atlas[3], custom[i][0] * texture_offset, 0.f};
        if (mapped) {
            material.secondary_uv = {normal_atlas[0] / normal_atlas[2], normal_atlas[1] / normal_atlas[3],
                                     custom[i][1] * normal_offset, 0.f};
            const auto mirror = [](auto& transform, size_t axis) {
                transform[axis + 2] += transform[axis];
                transform[axis] = -transform[axis];
            };
            if ((flags & 0x80000u) && seeds[i][0] > .5f) mirror(material.primary_uv, 0);
            if ((flags & 0x100000u) && seeds[i][1] > .5f) mirror(material.primary_uv, 1);
            if ((flags & 0x200000u) && seeds[i][2] > .5f) mirror(material.secondary_uv, 0);
            if ((flags & 0x400000u) && seeds[i][3] > .5f) mirror(material.secondary_uv, 1);
        } else {
            material.secondary_uv[0] = scaled_opacity ? 0.f : -std::fma(elapsed, texture_rotation[0],
                std::fma(seeds[i][2], texture_rotation[2], texture_rotation[2] + texture_rotation[1]));
            material.secondary_uv[1] = (flags & 0x80000u) && seeds[i][0] > .5f ? 1.f : 0.f;
            material.secondary_uv[2] = (flags & 0x100000u) && seeds[i][1] > .5f ? 1.f : 0.f;
        }
        material.texture_mix[3] = distance_limit;
        const float opacity = alpha.evaluate(progress)[0] * dynamic[0][3];
        material.opacity = {1.f, scaled_opacity ? 0.f : opacity,
            scaled_opacity ? opacity : gain.evaluate(progress)[0] * dynamic[1][3], dynamic[3][0]};
        particle.rgba[3] = 1.f;
        for (size_t row = 0; row < 3; ++row) {
            particle.rgba[row] = color[row] * dynamic[0][row] * brightness;
            material.texture_mix[row] = shade[row] * dynamic[1][row] * brightness;
            auto& center = particle.model[row * 4 + 3];
            center = basis[row][3];
            for (size_t axis = 0; axis < 3; ++axis) {
                center += basis[row][axis] * std::fma(after[axis], scales[i][3], positions[i][axis]);
                particle.billboard_stretch[row] += basis[row][axis] * (after[axis] - before[axis]) * motion.stretch;
            }
        }
        if (material.opacity[2] > 0.f && material.opacity[3] > 0.f && finite(material.opacity) &&
            finite(material.primary_uv) && finite(material.secondary_uv) && finite(material.texture_mix) &&
            finite(particle.model) && finite(particle.rgba) && finite(particle.billboard_scale) &&
            finite(particle.billboard_stretch) && (!particle.billboard_rotation || finite(*particle.billboard_rotation)))
            output[written++] = particle;
    }
    return written;
}

inline void observe_field_burst(Address set, const native_scene::field_bursts::Profile& profile, uint64_t frame) {
    const auto emitter = nx::ld<Address>(set + 0x160);
    const auto mesh = native_furniture_source::reaction_reference(profile.name, 0);
    std::array<ParticlePlacement, emitter_limit> particles;
    const auto count = emitter && mesh ? sample_field_burst(emitter, profile, *mesh, particles) : 0;
    for (auto& particle : std::span(particles).first(count)) particle.emitter_source = set;
    publish(frame, std::span(particles).first(count), set);
}

}
