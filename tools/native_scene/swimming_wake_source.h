#pragma once

namespace native_reaction_particles {

inline bool matches_swimming_wake(Address resource, const native_scene::swimming_wake::Layer& layer) {
    using namespace native_scene::swimming_wake;
    const bool sheet = layer.surface == Surface::sheet;
    return nx::ld<uint32_t>(resource + 0x954) == layer.program &&
           nx::ld<uint32_t>(resource + 0x958) == UINT32_MAX &&
           nx::ld<uint8_t>(resource + 0x792) == layer.mode &&
           nx::ld<uint64_t>(resource + 0x910) == model_binding(layer) &&
           nx::ld<uint64_t>(resource + 0xa40) == layer.texture &&
           nx::ld<uint64_t>(resource + 0xa60) == detail_binding(layer) &&
           nx::ld<uint64_t>(resource + 0xa80) == (sheet ? splash_intensity : no_binding);
}

inline size_t sample_swimming_layer(Address set, Address emitter, Address resource,
                                    const native_scene::swimming_wake::Layer& layer,
                                    uint32_t mesh, std::span<ParticlePlacement> output) {
    namespace swim = native_scene::swimming_wake;
    const bool ribbon = layer.surface == swim::Surface::ribbon;
    const bool ring = swim::is_depth_ring(layer.surface);
    const bool shore = layer.surface == swim::Surface::shore_ring;
    const bool model = ribbon || shore || layer.surface == swim::Surface::ring_mesh;
    const bool droplet = layer.surface == swim::Surface::droplet;
    const bool splash = swim::is_splash(layer.surface);
    const bool detailed = layer.surface == swim::Surface::sheet;
    const bool bubble = layer.surface == swim::Surface::bubble;
    const bool billboard = droplet || splash || bubble || layer.surface == swim::Surface::ring_quad;
    const auto count = std::min(size_t(nx::ld<uint32_t>(emitter + 0x28)), emitter_limit);
    const auto slot = nx::ld<uint32_t>(emitter + 0x30);
    if (!count || slot >= 3) return 0;
    const auto buffer = nx::ld<Address>(emitter + 0x750 + sizeof(Address) * slot);
    std::array<Attribute, 7> dynamic{};
    std::array<Attribute, emitter_limit> positions, births, scales, seeds, rotations, x, y, z;
    if (!read(dynamic.data(), buffer, sizeof(dynamic)) ||
        !read_attributes(emitter, 0xc8, {positions.data(), count}) ||
        !read_attributes(emitter, 0xd0, {births.data(), count}) ||
        !read_attributes(emitter, 0xe0, {scales.data(), count}) ||
        !read_attributes(emitter, 0xe8, {seeds.data(), count}) ||
        !read_attributes(emitter, 0xf0, {rotations.data(), count})) return 0;
    const bool world = nx::ld<Address>(emitter + 0x108) || nx::ld<Address>(emitter + 0x110) ||
                       nx::ld<Address>(emitter + 0x118);
    if (world && (!read_attributes(emitter, 0x108, {x.data(), count}) ||
                  !read_attributes(emitter, 0x110, {y.data(), count}) ||
                  !read_attributes(emitter, 0x118, {z.data(), count}))) return 0;

    BillboardCurve size{}, alpha{}, secondary_alpha_curve{}, depth_primary{}, depth_secondary{};
    const auto angular = read_billboard_angular_motion(resource, nx::ld<uint32_t>(resource + 0x50));
    // The stroke and catch models invert their authored Y scale while the wake evolves.
    const uint32_t signed_growth = ribbon ? 1u << 1 : 0u;
    if (!angular || !read_billboard_curve(resource + 0x600, size, nx::ld<uint32_t>(resource + 0x70), signed_growth) ||
        !read_billboard_curve(resource + 0x440, alpha, nx::ld<uint32_t>(resource + 0x64))) return 0;
    const auto finite = [](const auto& a) {
        return std::ranges::all_of(a, [](float v) { return std::isfinite(v); });
    };
    const auto scroll = nx::ld<Attribute>(resource + 0x2c0);
    const auto rate = nx::ld<Attribute>(resource + 0x2d0);
    const float gain = nx::ld<float>(resource + 0x3b0);
    const float stretch = billboard ? nx::ld<float>(resource + 0x5f0) : 0.f;
    if (!(gain > 0.f && gain <= 256.f) || !finite(scroll) || !finite(rate) ||
        !std::ranges::all_of(dynamic, finite) || dynamic[3][0] <= 0.f || !(stretch >= 0.f && stretch <= (splash ? 5.f : 1.f)))
        return 0;
    Vector primary{};
    Vector secondary{};
    DampedMotion splash_motion{};
    float opacity_u_gain{}, normal_u_gain{};
    Attribute opacity_scroll{}, opacity_rate{}, normal_scroll{}, normal_rate{};
    std::array<Attribute, emitter_limit> custom_uv;
    bool has_uv_offsets = false;
    if (splash || ((bubble || ring) && layer.mode)) {
        const auto gravity = nx::ld<Attribute>(resource + 0xb0);
        splash_motion = {{gravity[0] * gravity[3], gravity[1] * gravity[3], gravity[2] * gravity[3]},
                         nx::ld<float>(resource + 0xc0), stretch};
        if (!finite(gravity) || !(splash_motion.drag > 0.f && splash_motion.drag <= 1.f)) return 0;
    }
    if (bubble || ring) {
        const auto primary_keys = layer.keyed_palette ? nx::ld<uint32_t>(resource + 0x60) : 0u;
        const auto secondary_keys = layer.keyed_palette ? nx::ld<uint32_t>(resource + 0x68) : 0u;
        if (!read_billboard_color(resource + (primary_keys ? 0x3c0 : 0x9f0), depth_primary, primary_keys) ||
            !read_billboard_color(resource + (secondary_keys ? 0x4c0 : 0xa00), depth_secondary, secondary_keys) ||
            !read_billboard_curve(resource + 0x540, secondary_alpha_curve, nx::ld<uint32_t>(resource + 0x6c))) return 0;
    }
    if (splash) {
        primary = nx::ld<Vector>(resource + 0x9f0);
        secondary = nx::ld<Vector>(resource + 0xa00);
        opacity_u_gain = nx::ld<float>(resource + (detailed ? 0x380 : 0x2e0));
        normal_u_gain = nx::ld<float>(resource + 0x330);
        opacity_scroll = detailed ? nx::ld<Attribute>(resource + 0x360) : scroll;
        opacity_rate = detailed ? nx::ld<Attribute>(resource + 0x370) : rate;
        normal_scroll = nx::ld<Attribute>(resource + 0x310);
        normal_rate = nx::ld<Attribute>(resource + 0x320);
        if (!finite(primary) || !finite(secondary) ||
            !std::isfinite(opacity_u_gain) || !std::isfinite(normal_u_gain) ||
            !finite(opacity_scroll) || !finite(opacity_rate) || !finite(normal_scroll) || !finite(normal_rate) ||
            !read_billboard_curve(resource + 0x540, secondary_alpha_curve, nx::ld<uint32_t>(resource + 0x6c))) return 0;
    }
    if (splash || ring) has_uv_offsets = read_particle_uv_offsets(emitter, {custom_uv.data(), count});

    size_t written{};
    for (size_t i = 0; i < count && written < output.size(); ++i) {
        const auto& seed = seeds[i];
        const float age = dynamic[2][0] - births[i][3];
        const float life = std::trunc(positions[i][3]);
        if (!(age >= 0.f && age < life && life <= 4096.f) || !finite(positions[i]) ||
            !finite(scales[i]) || !finite(rotations[i]) ||
            !std::ranges::all_of(seed, [](float v) { return v >= 0.f && v <= 1.f; })) continue;
        const auto growth = size.evaluate(age / life);
        const float opacity = alpha.evaluate(age / life)[0] * dynamic[0][3];
        if (!splash && !ring && !(opacity > 0.f)) continue;
        const auto rotation = angular->rotation(rotations[i], seed, age);
        const float yaw = rotation[1];
        const float c = std::cos(yaw), s = std::sin(yaw);
        const Vector right{c, 0.f, -s}, forward{s, 0.f, c}, up{0.f, 1.f, 0.f};
        const std::array axes = model ? std::array{right, up, forward}
                                     : std::array{right, Vector{-s, 0.f, -c}, up};
        const auto basis = world ? std::array{x[i], y[i], z[i]} : std::array{dynamic[4], dynamic[5], dynamic[6]};
        ParticlePlacement particle{.mesh = mesh, .effect = static_cast<uint32_t>(effects.size()), .emitter_source = set};
        Vector center{positions[i][0], positions[i][1], positions[i][2]};
        Vector splash_step{};
        const Vector velocity{births[i][0], births[i][1], births[i][2]};
        if (bubble || ring) {
            if (!finite(velocity)) continue;
            const auto primary = depth_primary.evaluate(age / life);
            const auto secondary = depth_secondary.evaluate(age / life);
            const float secondary_alpha = (shore ? secondary_alpha_curve.keys[0][0]
                                                 : secondary_alpha_curve.evaluate(age / life)[0]) * dynamic[1][3];
            auto& material = particle.material_motion.emplace();
            particle.rgba[3] = ring ? opacity : opacity * secondary_alpha * dynamic[3][0];
            const auto step = layer.mode ? splash_motion.displacement(births[i], age + dynamic[2][3]) : Vector{};
            for (size_t axis = 0; axis < 3; ++axis) {
                center[axis] = std::fma(step[axis], scales[i][3], center[axis]);
                particle.rgba[axis] = primary[axis] * dynamic[0][axis] * gain;
                material.texture_mix[axis] = secondary[axis] * dynamic[1][axis] * gain;
            }
            if (!finite(material.texture_mix)) continue;
            if (ring) {
                const auto uv = has_uv_offsets ? custom_uv[i] : Attribute{};
                if (!finite(uv) || !(secondary_alpha > 0.f)) continue;
                material.primary_uv[2] = std::remainder(uv[0], 1.f);
                material.primary_uv[3] = std::remainder(age * scroll[1], 1.f);
                material.secondary_uv[2] = shore ? std::remainder(uv[1], 1.f) : uv[1];
                material.opacity = {1.f, opacity, secondary_alpha, dynamic[3][0]};
            }
        }
        if (billboard) {
            if (!finite(velocity)) continue;
            particle.billboard = true;
            particle.roll = rotation[2];
            if (ring) particle.billboard_rotation = rotation;
            if (!bubble && !ring)
                particle.rgba = {gain * dynamic[0][0], gain * dynamic[0][1], gain * dynamic[0][2],
                                 opacity * dynamic[3][0]};
            for (size_t axis = 0; axis < 3; ++axis)
                particle.billboard_scale[axis] = .5f * scales[i][axis] * growth[axis] * dynamic[3][axis + 1];
            if (splash) {
                const float secondary_alpha = secondary_alpha_curve.evaluate(age / life)[0] * dynamic[1][3];
                const auto uv = has_uv_offsets ? custom_uv[i] : Attribute{};
                if (!(secondary_alpha > 0.f) || !finite(uv)) continue;
                particle.billboard_rotation = rotation;
                auto& material = particle.material_motion.emplace();
                // The stock vertex shaders consume one texture cell shifted by the evaluated UV storage lanes.
                if (has_uv_offsets) {
                    material.primary_uv[2] = opacity_u_gain * uv[detailed ? 2 : 0];
                    material.secondary_uv[2] = normal_u_gain * uv[1];
                } else {
                    // The emitter may omit custom storage while the game is producing native scene data.
                    const auto scroll_uv = [&](Attribute& target, const Attribute& scroll, const Attribute& rate) {
                        target[2] = std::remainder(age * (rate[2] - scroll[0]) + (1.f - 2.f * seed[0]) * rate[0], 1.f);
                        target[3] = std::remainder(age * (rate[3] + scroll[1]) + (2.f * seed[1] - 1.f) * rate[1], 1.f);
                    };
                    scroll_uv(material.primary_uv, opacity_scroll, opacity_rate);
                    scroll_uv(material.secondary_uv, normal_scroll, normal_rate);
                }
                material.opacity = {1.f, opacity, secondary_alpha, dynamic[3][0]};
                // The sheet programs advance birth positions analytically and stretch along one motion step.
                const float blend = dynamic[2][3];
                const auto current = splash_motion.displacement(births[i], age + blend);
                const auto previous = splash_motion.displacement(births[i], age);
                const auto next = splash_motion.displacement(births[i], age + 1.f);
                for (size_t axis = 0; axis < 3; ++axis) {
                    center[axis] = std::fma(current[axis], scales[i][3], center[axis]);
                    splash_step[axis] = splash_motion.stretch * (blend > 0.f ? (current[axis] - previous[axis]) / blend
                                                                           : next[axis] - previous[axis]);
                    particle.rgba[axis] *= primary[axis];
                    material.texture_mix[axis] = secondary[axis] * dynamic[1][axis] * gain;
                }
                if (!finite(material.primary_uv) || !finite(material.secondary_uv) ||
                    !finite(material.opacity) || !finite(material.texture_mix)) continue;
            }
        } else if (!ring) {
            // The wake material consumes UV offset, height and opacity in the particle color row.
            particle.rgba = {
                std::remainder(age * (rate[2] - scroll[0]) + (1.f - 2.f * seed[0]) * rate[0], 1.f),
                std::remainder(age * (rate[3] + scroll[1]) + (2.f * seed[1] - 1.f) * rate[1], 1.f),
                gain * dynamic[0][0], opacity * dynamic[3][0],
            };
        }
        for (size_t row = 0; row < 3; ++row) {
            const Vector direction{basis[row][0], basis[row][1], basis[row][2]};
            particle.model[row * 4 + 3] = basis[row][3] + dot(center, direction);
            if (droplet) {
                // These CPU emitters publish stepped positions. Velocity controls their projected stretch.
                particle.billboard_stretch[row] = stretch * scales[i][3] * dot(velocity, direction);
            } else if (splash) {
                particle.billboard_stretch[row] = dot(splash_step, direction);
            } else if (!billboard) {
                for (size_t axis = 0; axis < 3; ++axis)
                    particle.model[row * 4 + axis] = scales[i][axis] * growth[axis] * dynamic[3][axis + 1] *
                                                       dot(axes[axis], direction);
            }
        }
        if (finite(particle.model) && finite(particle.rgba) &&
            (!billboard || (finite(particle.billboard_scale) && finite(particle.billboard_stretch))))
            output[written++] = particle;
    }
    return written;
}

inline void observe_swimming_wake(Address set, const native_scene::swimming_wake::Effect& effect) {
    std::array<ParticlePlacement, emitter_limit> particles;
    size_t count = 0;
    auto emitter = nx::ld<Address>(set + 0x160);
    for (size_t i = 0; emitter && i < 8 && count < particles.size(); ++i, emitter = nx::ld<Address>(emitter + 0x80)) {
        const auto resource = nx::ld<Address>(emitter + 0xa0);
        if (!resource) continue;
        for (uint32_t layer = 0; layer < effect.count; ++layer) {
            if (!matches_swimming_wake(resource, effect.layers[layer])) continue;
            if (const auto mesh = native_furniture_source::reaction_reference(effect.name, layer))
                count += sample_swimming_layer(set, emitter, resource, effect.layers[layer], *mesh,
                                                std::span(particles).subspan(count));
            break;
        }
    }
    publish(nx::g_frame.load(std::memory_order_relaxed), std::span(particles).first(count), set);
}

}  // namespace native_reaction_particles
