#pragma once

namespace native_reaction_particles {

inline bool matches_swimming_wake(Address resource, const native_scene::swimming_wake::Layer& layer) {
    using namespace native_scene::swimming_wake;
    return nx::ld<uint32_t>(resource + 0x954) == layer.program &&
           nx::ld<uint32_t>(resource + 0x958) == UINT32_MAX &&
           nx::ld<uint8_t>(resource + 0x792) == layer.mode &&
           nx::ld<uint64_t>(resource + 0x910) == (layer.surface == Surface::ribbon ? wake_model : no_binding) &&
           nx::ld<uint64_t>(resource + 0xa40) == layer.texture;
}

inline size_t sample_swimming_layer(Address set, Address emitter, Address resource,
                                    const native_scene::swimming_wake::Layer& layer,
                                    uint32_t mesh, std::span<ParticlePlacement> output) {
    namespace swim = native_scene::swimming_wake;
    const bool model = layer.surface == swim::Surface::ribbon;
    const bool droplet = layer.surface == swim::Surface::droplet;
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

    BillboardCurve size{}, alpha{};
    const auto angular = read_billboard_angular_motion(resource, nx::ld<uint32_t>(resource + 0x50));
    // The stroke and catch models invert their authored Y scale while the wake evolves.
    const uint32_t signed_growth = model ? 1u << 1 : 0u;
    if (!angular || !read_billboard_curve(resource + 0x600, size, nx::ld<uint32_t>(resource + 0x70), signed_growth) ||
        !read_billboard_curve(resource + 0x440, alpha, nx::ld<uint32_t>(resource + 0x64))) return 0;
    const auto finite = [](const auto& a) {
        return std::ranges::all_of(a, [](float v) { return std::isfinite(v); });
    };
    const auto scroll = nx::ld<Attribute>(resource + 0x2c0);
    const auto rate = nx::ld<Attribute>(resource + 0x2d0);
    const float height = nx::ld<float>(resource + 0x3b0);
    const float stretch = droplet ? nx::ld<float>(resource + 0x5f0) : 0.f;
    if (!(height > 0.f && height <= 256.f) || !finite(scroll) || !finite(rate) ||
        !std::ranges::all_of(dynamic, finite) || dynamic[3][0] <= 0.f || !(stretch >= 0.f && stretch <= 1.f)) return 0;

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
        if (!(opacity > 0.f)) continue;
        const auto rotation = angular->rotation(rotations[i], seed, age);
        const float yaw = rotation[1];
        const float c = std::cos(yaw), s = std::sin(yaw);
        const Vector right{c, 0.f, -s}, forward{s, 0.f, c}, up{0.f, 1.f, 0.f};
        const std::array axes = model ? std::array{right, up, forward}
                                     : std::array{right, Vector{-s, 0.f, -c}, up};
        const auto basis = world ? std::array{x[i], y[i], z[i]} : std::array{dynamic[4], dynamic[5], dynamic[6]};
        ParticlePlacement particle{.mesh = mesh, .effect = static_cast<uint32_t>(effects.size()), .emitter_source = set};
        const Vector center{positions[i][0], positions[i][1], positions[i][2]};
        const Vector velocity{births[i][0], births[i][1], births[i][2]};
        if (droplet) {
            if (!finite(velocity)) continue;
            particle.billboard = true;
            particle.roll = rotation[2];
            particle.rgba = {height * dynamic[0][0], height * dynamic[0][1], height * dynamic[0][2],
                             opacity * dynamic[3][0]};
            for (size_t axis = 0; axis < 3; ++axis)
                particle.billboard_scale[axis] = .5f * scales[i][axis] * growth[axis] * dynamic[3][axis + 1];
        } else {
            // The wake material consumes UV offset, height and opacity in the particle color row.
            particle.rgba = {
                std::remainder(age * (rate[2] - scroll[0]) + (1.f - 2.f * seed[0]) * rate[0], 1.f),
                std::remainder(age * (rate[3] + scroll[1]) + (2.f * seed[1] - 1.f) * rate[1], 1.f),
                height * dynamic[0][0], opacity * dynamic[3][0],
            };
        }
        for (size_t row = 0; row < 3; ++row) {
            const Vector direction{basis[row][0], basis[row][1], basis[row][2]};
            particle.model[row * 4 + 3] = basis[row][3] + dot(center, direction);
            if (droplet) {
                // These CPU emitters publish stepped positions. Velocity controls their projected stretch.
                particle.billboard_stretch[row] = stretch * scales[i][3] * dot(velocity, direction);
            } else {
                for (size_t axis = 0; axis < 3; ++axis)
                    particle.model[row * 4 + axis] = scales[i][axis] * growth[axis] * dynamic[3][axis + 1] *
                                                       dot(axes[axis], direction);
            }
        }
        if (finite(particle.model) && finite(particle.rgba) &&
            (!droplet || (finite(particle.billboard_scale) && finite(particle.billboard_stretch))))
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
