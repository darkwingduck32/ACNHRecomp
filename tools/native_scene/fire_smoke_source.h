#pragma once

namespace native_reaction_particles {

inline bool matches_fire_smoke(Address resource, uint32_t program) {
    using namespace native_scene::fire_smoke;
    return supports(program) && nx::ld<uint8_t>(resource + 0x792) == 1 &&
           nx::ld<uint32_t>(resource + 0x958) == UINT32_MAX &&
           nx::ld<uint64_t>(resource + 0x910) == no_binding &&
           nx::ld<uint64_t>(resource + 0xa40) == no_binding &&
           nx::ld<uint64_t>(resource + 0xa60) == shape_mask && nx::ld<uint64_t>(resource + 0xa80) == noise_mask;
}

inline size_t sample_fire_smoke(Address emitter, Address resource, uint32_t program,
                                uint32_t mesh, Address set, std::span<ParticlePlacement> output) {
    const auto count = std::min(size_t(nx::ld<uint32_t>(emitter + 0x28)), emitter_limit);
    const auto slot = nx::ld<uint32_t>(emitter + 0x30);
    if (!count || slot >= 3) return 0;
    const auto buffer = nx::ld<Address>(emitter + 0x750 + sizeof(Address) * slot);
    std::array<Attribute, 7> dynamic{};
    std::array<Attribute, emitter_limit> position, velocity, size, seed, rotation, uv, basis_x, basis_y, basis_z;
    // In these CPU-born programs the stock vertex shader advances the birth lanes analytically.
    if (!read(dynamic.data(), buffer, sizeof(dynamic)) ||
        !read_attributes(emitter, 0x1d0, {position.data(), count}) ||
        !read_attributes(emitter, 0x1d8, {velocity.data(), count}) ||
        !read_attributes(emitter, 0x1e8, {size.data(), count}) ||
        !read_attributes(emitter, 0x1f0, {seed.data(), count}) ||
        !read_attributes(emitter, 0x1f8, {rotation.data(), count}) ||
        !read_particle_uv_offsets(emitter, {uv.data(), count})) return 0;

    const bool world = nx::ld<Address>(emitter + 0x108) || nx::ld<Address>(emitter + 0x110) ||
                       nx::ld<Address>(emitter + 0x118);
    if (world && (!read_attributes(emitter, 0x108, {basis_x.data(), count}) ||
                  !read_attributes(emitter, 0x110, {basis_y.data(), count}) ||
                  !read_attributes(emitter, 0x118, {basis_z.data(), count}))) return 0;

    const bool threshold = native_scene::fire_smoke::has_threshold(program);
    BillboardCurve growth{}, color{}, alpha{}, trailing{};
    if (!read_billboard_curve(resource + 0x600, growth, nx::ld<uint32_t>(resource + 0x70)) ||
        !read_billboard_color(resource + 0x3c0, color, nx::ld<uint32_t>(resource + 0x60)) ||
        !read_billboard_curve(resource + 0x440, alpha, nx::ld<uint32_t>(resource + 0x64)) ||
        (threshold && !read_billboard_curve(resource + 0x540, trailing, nx::ld<uint32_t>(resource + 0x6c)))) return 0;

    const auto finite = [](const auto& row) {
        return std::ranges::all_of(row, [](float value) { return std::isfinite(value); });
    };
    const auto flags = nx::ld<uint32_t>(resource + 0x50);
    const auto angular = read_billboard_angular_motion(resource, flags);
    const auto gravity = nx::ld<Attribute>(resource + 0xb0);
    const auto drag = nx::ld<float>(resource + 0xc0);
    const auto noise_controls = nx::ld<Attribute>(resource + 0x370);
    const auto noise_scale = nx::ld<Attribute>(resource + 0x380);
    const auto brightness = nx::ld<float>(resource + 0x3b0);
    const auto uniforms = emitter_uniform_block(emitter, 0x28);
    uint32_t atlas_flags{};
    if (!uniforms || !read(&atlas_flags, uniforms + 0x54, sizeof(atlas_flags)) ||
        !angular || !finite(gravity) || !(drag > 0.f && drag <= 1.f) || !finite(noise_controls) || !finite(noise_scale) ||
        !(brightness >= 0.f && brightness <= 8.f) || !std::ranges::all_of(dynamic, finite)) return 0;
    const DampedMotion motion{{gravity[0] * gravity[3], gravity[1] * gravity[3], gravity[2] * gravity[3]}, drag, 0.f};

    size_t written{};
    for (size_t i = 0; i < count && written < output.size(); ++i) {
        const float elapsed = dynamic[2][0] - velocity[i][3];
        const float lifetime = std::trunc(position[i][3]);
        if (!(elapsed >= 0.f && elapsed < lifetime && lifetime <= 4096.f) || !finite(position[i]) ||
            !finite(velocity[i]) || !finite(size[i]) || !finite(rotation[i]) || !finite(uv[i]) ||
            !std::ranges::all_of(seed[i], [](float value) { return value >= 0.f && value <= 1.f; })) continue;
        const float progress = elapsed / lifetime;
        const auto shape = growth.evaluate(progress);
        const auto pigment = color.evaluate(progress);
        const auto offset = motion.displacement(velocity[i], elapsed + dynamic[2][3]);
        const auto basis = world ? std::array{basis_x[i], basis_y[i], basis_z[i]}
                                 : std::array{dynamic[4], dynamic[5], dynamic[6]};
        ParticlePlacement particle{.mesh = mesh, .effect = static_cast<uint32_t>(effects.size()),
            .rgba = {0.f, 0.f, 0.f, 1.f},
            .billboard_scale = {.5f * shape[0] * size[i][0] * dynamic[3][1],
                                .5f * shape[1] * size[i][1] * dynamic[3][2], 1.f},
            .billboard_rotation = angular->rotation(rotation[i], seed[i], elapsed), .emitter_source = set};
        for (size_t row = 0; row < 3; ++row) {
            particle.rgba[row] = pigment[row] * dynamic[0][row] * brightness;
            auto& center = particle.model[4 * row + 3];
            center = basis[row][3];
            for (size_t axis = 0; axis < 3; ++axis)
                center += basis[row][axis] * std::fma(offset[axis], size[i][3], position[i][axis]);
        }

        const auto flip = [&](uint32_t flag, float random) { return (flags & flag) && random > .5f ? -1.f : 1.f; };
        auto& material = particle.material_motion.emplace();
        const float shape_u = flip(0x200000, seed[i][2]), shape_v = flip(0x400000, seed[i][3]);
        material.primary_uv = {shape_u, shape_v, .5f * (1.f - shape_u) + uv[i][1], .5f * (1.f - shape_v)};
        const float noise_u = flip(0x800000, seed[i][1]) * std::fma(noise_controls[2], elapsed, noise_scale[0]);
        const float noise_v = flip(0x1000000, seed[i][2]) * std::fma(noise_controls[3], elapsed, noise_scale[1]);
        const bool shared = atlas_flags & 1u;
        const float random_u = 2.f * seed[i][shared ? 0 : 2] - 1.f;
        const float random_v = 2.f * seed[i][shared ? 1 : 0] - 1.f;
        material.secondary_uv = {noise_u, noise_v, std::remainder(.5f * (1.f - noise_u) +
            random_u * noise_controls[0] + uv[i][2] * noise_scale[0], 1.f),
            std::remainder(.5f * (1.f - noise_v) - random_v * noise_controls[1], 1.f)};
        const float primary_alpha = alpha.evaluate(progress)[0] * dynamic[0][3];
        material.opacity = {1.f, threshold ? primary_alpha : 0.f,
            threshold ? trailing.evaluate(progress)[0] * dynamic[1][3] : primary_alpha, dynamic[3][0]};
        if (material.opacity[2] > 0.f && material.opacity[3] > 0.f && finite(particle.model) && finite(particle.rgba) &&
            finite(particle.billboard_scale) && finite(*particle.billboard_rotation) && finite(material.secondary_uv))
            output[written++] = particle;
    }
    return written;
}

inline void observe_outdoor_fire(Address set, const native_scene::furnishing_flame::Effect* steady_flame, uint32_t ignition_program) {
    std::array<ParticlePlacement, max_particles> particles;
    size_t count{};
    auto emitter = nx::ld<Address>(set + 0x160);
    const auto frame = nx::g_frame.load(std::memory_order_relaxed);
    for (size_t index = 0; emitter && index < 16 && count < particles.size();
         ++index, emitter = nx::ld<Address>(emitter + 0x80)) {
        const auto resource = nx::ld<Address>(emitter + 0xa0);
        if (!resource) continue;
        const auto program = nx::ld<uint32_t>(resource + 0x954);
        if (matches_fire_smoke(resource, program)) {
            if (const auto mesh = native_furniture_source::reaction_reference(native_scene::fire_smoke::asset, 0))
                count += sample_fire_smoke(emitter, resource, program, *mesh, set, std::span(particles).subspan(count));
        } else if (ignition_program && program == ignition_program) {
            if (const auto mesh = native_furniture_source::reaction_reference(native_scene::fire_ignition::asset, 0))
                count += sample_fire_ignition(set, emitter, resource, *mesh, std::span(particles).subspan(count));
        } else if (steady_flame) {
            if (auto flame = sample_flame(emitter, *steady_flame)) {
                flame->emitter_source = set;
                particles[count++] = *flame;
            }
        }
    }
    publish(frame, std::span(particles).first(count), set);
}

} // namespace native_reaction_particles
