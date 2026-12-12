#pragma once

namespace native_reaction_particles {

inline std::optional<ParticlePlacement> sample_furnishing_flow(Address set, Address emitter, Address resource,
                                                              uint32_t mesh,
                                                              const native_scene::furnishing_flow::Effect& effect,
                                                              bool shutting_off) {
    Attribute position{}, birth{}, scale{};
    std::array<Attribute, 4> columns{};
    if (!resource || nx::ld<uint32_t>(emitter + 0x28) != 1 ||
        nx::ld<uint64_t>(resource + 0x910) != effect.model_id ||
        !read_attributes(emitter, 0x1d0, {&position, 1}) || !read_attributes(emitter, 0x1d8, {&birth, 1}) ||
        !read_attributes(emitter, 0x1e8, {&scale, 1}) || !read(columns.data(), emitter + 0x3d0, sizeof(columns))) return {};
    float tick = nx::ld<float>(emitter + 0x44);
    if (shutting_off) {
        // The stock vertex program uses the published emitter uniform tick for this six-frame phase.
        const auto active = nx::ld<uint32_t>(emitter + 0x30);
        if (active >= 3) return {};
        const auto buffer = nx::ld<Address>(emitter + 0x750 + sizeof(Address) * active);
        if (!buffer || !read(&tick, buffer + 0x20, sizeof(tick))) return {};
    }
    const float age = tick - birth[3];
    const float alpha = nx::ld<float>(resource + 0x9fc);
    const float gain = nx::ld<float>(resource + 0x9f0);
    const float scroll_u = nx::ld<float>(resource + 0x310), scroll_v = nx::ld<float>(resource + 0x314);
    const auto finite = [](float value) { return std::isfinite(value); };
    if (!(age >= 0.f && age < position[3]) || !(alpha > 0.f && alpha <= 1.f) || !(gain >= 0.f && gain <= 8.f) ||
        !finite(scroll_u) || !finite(scroll_v) || !std::ranges::all_of(position, finite) ||
        !std::ranges::all_of(std::span(scale).first<3>(), [](float value) { return value > 0.f && value < 100.f; })) return {};

    ParticlePlacement flow{.mesh = mesh, .effect = static_cast<uint32_t>(effects.size()),
        .rgba = {std::remainder(-age * scroll_u, 1.f), std::remainder(age * scroll_v, 1.f), shutting_off ? age : gain, alpha},
        .emitter_source = set};
    for (size_t row = 0; row < 3; ++row) {
        for (size_t column = 0; column < 3; ++column)
            flow.model[4 * row + column] = columns[column][row] * scale[column];
        flow.model[4 * row + 3] = columns[3][row] + columns[0][row] * position[0] +
                                  columns[1][row] * position[1] + columns[2][row] * position[2];
    }
    if (!std::ranges::all_of(flow.model, finite)) return {};
    return flow;
}

inline Vector cross(Vector a, Vector b);
inline std::array<Vector, 2> rotated_billboard_axes(const Vector& rotation);

inline float pack_furnishing_pigment(const Attribute& color) {
    uint32_t bits = 0;
    for (size_t channel = 0; channel < 3; ++channel)
        bits |= uint32_t(std::lround(255.f * std::clamp(color[channel], 0.f, 1.f))) << (8 * channel);
    return static_cast<float>(bits);
}

inline float pack_furnishing_seeds(const Attribute& seeds) {
    const auto u = uint32_t(std::lround(4095.f * seeds[0]));
    const auto v = uint32_t(std::lround(4095.f * seeds[1]));
    return float(u | (v << 12));
}

inline size_t sample_furnishing_impact(Address set, Address emitter, Address resource, uint32_t mesh, bool is_ring,
                                       std::span<ParticlePlacement> output) {
    const auto count = std::min({output.size(), emitter_limit, size_t(nx::ld<uint32_t>(emitter + 0x28))});
    if (!count) return 0;
    const float tick = nx::ld<float>(emitter + 0x44);
    std::array<Attribute, emitter_limit> positions, births, scales, seeds, rotations;
    std::array<Attribute, 4> columns;
    if (!std::isfinite(tick) || !read_attributes(emitter, 0x1d0, {positions.data(), count}) ||
        !read_attributes(emitter, 0x1d8, {births.data(), count}) || !read_attributes(emitter, 0x1e8, {scales.data(), count}) ||
        !read_attributes(emitter, 0x1f0, {seeds.data(), count}) || !read_attributes(emitter, 0x1f8, {rotations.data(), count}) ||
        !read(columns.data(), emitter + 0x3d0, sizeof(columns))) return 0;

    BillboardCurve size, pigment, secondary, cutoff, opacity;
    if (!read_billboard_curve(resource + 0x600, size, nx::ld<uint32_t>(resource + 0x70)) ||
        !read_billboard_curve(resource + 0x3c0, pigment, nx::ld<uint32_t>(resource + 0x60))) return 0;
    const auto angular = read_billboard_angular_motion(resource, nx::ld<uint32_t>(resource + 0x50));
    if (!angular) return 0;
    const float gain = nx::ld<float>(resource + 0x3b0);
    const float drag = nx::ld<float>(resource + 0xc0), gravity = nx::ld<float>(resource + 0x85c);
    const auto finite = [](float value) { return std::isfinite(value); };
    std::array<float, 4> uv_growth{};
    if (!(gain >= 0.f && gain <= 8.f) || !(drag > 0.f && drag <= 1.f) || !(gravity >= 0.f && gravity < 1.f)) return 0;
    if (is_ring) {
        if (!read(uv_growth.data(), resource + 0x2d8, sizeof(uv_growth)) || !std::ranges::all_of(uv_growth, finite)) return 0;
    } else if (!read_billboard_curve(resource + 0x4c0, secondary, nx::ld<uint32_t>(resource + 0x68)) ||
               !read_billboard_curve(resource + 0x440, cutoff, nx::ld<uint32_t>(resource + 0x64)) ||
               !read_billboard_curve(resource + 0x540, opacity, 3)) {
        return 0;
    }
    const DampedMotion falling{{0.f, -gravity, 0.f}, drag, 0.f};
    size_t accepted = 0;
    for (size_t i = 0; i < count; ++i) {
        const float lifetime = std::trunc(positions[i][3]), age = tick - births[i][3];
        const auto& seed = seeds[i];
        if (!(age >= 0.f && age < lifetime && lifetime <= 512.f) || !std::ranges::all_of(rotations[i], finite) ||
            !std::ranges::all_of(seed, [](float value) { return value >= 0.f && value <= 1.f; }) ||
            !std::ranges::all_of(scales[i], [](float value) { return value > 0.f && value <= 100.f; })) continue;
        const auto progress = age / lifetime;
        const auto scale = size.evaluate(progress);
        const auto color = pigment.evaluate(progress);
        const auto rotation = angular->rotation(rotations[i], seed, age);
        std::array<Vector, 3> basis{};
        ParticlePlacement particle{.mesh = mesh, .effect = static_cast<uint32_t>(effects.size()), .emitter_source = set};
        Vector displacement{};
        if (is_ring) {
            // The stock quad uses the emitter's horizontal plane and the particle's authored yaw.
            const float cosine = std::cos(rotation[1]), sine = std::sin(rotation[1]);
            basis = {{{cosine, 0.f, -sine}, {-sine, 0.f, -cosine}, {0.f, 1.f, 0.f}}};
            particle.rgba = {std::fma(age, uv_growth[0], uv_growth[2]), std::fma(age, uv_growth[1], uv_growth[3]),
                             pack_furnishing_seeds(seed), gain * color[0]};
        } else {
            const auto axes = rotated_billboard_axes(rotation);
            basis = {axes[0], axes[1], cross(axes[0], axes[1])};
            displacement = falling.displacement(births[i], age);
            particle.rgba = {pack_furnishing_pigment(color), pack_furnishing_pigment(secondary.evaluate(progress)),
                             cutoff.evaluate(progress)[0], opacity.evaluate(progress)[0]};
        }
        const auto matrix_component = [&](size_t row, const Vector& axis) {
            return columns[0][row] * axis[0] + columns[1][row] * axis[1] + columns[2][row] * axis[2];
        };
        for (size_t row = 0; row < 3; ++row) {
            for (size_t column = 0; column < 3; ++column) {
                const float quad_scale = is_ring && column < 2 ? .5f : 1.f;
                particle.model[4 * row + column] = matrix_component(row, basis[column]) * scales[i][column] * scale[column] * quad_scale;
            }
            const Vector local{positions[i][0] + displacement[0] * scales[i][3],
                               positions[i][1] + displacement[1] * scales[i][3],
                               positions[i][2] + displacement[2] * scales[i][3]};
            particle.model[4 * row + 3] = columns[3][row] + matrix_component(row, local);
        }
        if (std::ranges::all_of(particle.model, finite)) output[accepted++] = particle;
    }
    return accepted;
}

inline size_t sample_furnishing_steam(Address set, Address emitter, Address resource, uint32_t mesh,
                                      std::span<ParticlePlacement> output) {
    const auto count = std::min({output.size(), emitter_limit, size_t(nx::ld<uint32_t>(emitter + 0x28))});
    const auto active = nx::ld<uint32_t>(emitter + 0x30);
    if (!count || active >= 3) return 0;
    const auto buffer = nx::ld<Address>(emitter + 0x750 + sizeof(Address) * active);
    std::array<Attribute, 4> dynamic, columns;
    std::array<Attribute, emitter_limit> positions, births, scales, seeds;
    BillboardCurve growth;
    if (!read(dynamic.data(), buffer, sizeof dynamic) ||
        !read(columns.data(), emitter + 0x3d0, sizeof columns) ||
        !read_attributes(emitter, 0x1d0, {positions.data(), count}) ||
        !read_attributes(emitter, 0x1d8, {births.data(), count}) ||
        !read_attributes(emitter, 0x1e8, {scales.data(), count}) ||
        !read_attributes(emitter, 0x1f0, {seeds.data(), count}) ||
        !read_billboard_curve(resource + 0x600, growth, nx::ld<uint32_t>(resource + 0x70))) return 0;

    const float time = dynamic[2][0], alpha = dynamic[3][0] * dynamic[1][3];
    const float acceleration = nx::ld<float>(resource + 0xbc);
    const float drag = nx::ld<float>(resource + 0xc0);
    const auto finite = [](float value) { return std::isfinite(value); };
    if (!finite(time) || !(alpha > 0.f && alpha <= 1.f) || !(acceleration >= 0.f && acceleration <= .1f) ||
        !(drag > 0.f && drag < 1.f) || !(dynamic[3][1] > 0.f && dynamic[3][1] <= 10.f) ||
        !(dynamic[3][2] > 0.f && dynamic[3][2] <= 10.f)) return 0;
    const float terminal = acceleration / (1.f - drag);
    const float log_drag = std::log(drag);
    size_t accepted = 0;
    for (size_t i = 0; i < count; ++i) {
        const float lifetime = std::trunc(positions[i][3]), age = time - births[i][3];
        if (!(age >= 0.f && age < lifetime && lifetime <= 512.f) ||
            !std::ranges::all_of(positions[i], finite) || !(births[i][1] >= 0.f && births[i][1] <= 1.f) ||
            !std::ranges::all_of(seeds[i], [](float value) { return value >= 0.f && value <= 1.f; }) ||
            !std::ranges::all_of(scales[i], [](float value) { return value > 0.f && value <= 100.f; })) continue;
        const float progress = age / lifetime;
        const auto size = growth.evaluate(progress);
        // The stock simulation first advances a particle using its current velocity, then updates that velocity.
        const float elapsed = std::max(0.f, age - 1.f);
        const float decay = -std::expm1(elapsed * log_drag) / (1.f - drag);
        const float rise = terminal * elapsed + (births[i][1] - terminal) * decay;
        const float height = positions[i][1] + rise * scales[i][3];
        ParticlePlacement particle{.mesh = mesh, .effect = static_cast<uint32_t>(effects.size()),
            .rgba = {progress, age, pack_furnishing_seeds(seeds[i]), alpha},
            .billboard_scale = {.5f * scales[i][0] * size[0] * dynamic[3][1],
                                .5f * scales[i][1] * size[1] * dynamic[3][2], 1.f},
            .billboard = true, .emitter_source = set};
        for (size_t row = 0; row < 3; ++row)
            particle.model[4 * row + 3] = columns[3][row] + columns[0][row] * positions[i][0] +
                                           columns[1][row] * height + columns[2][row] * positions[i][2];
        if (std::ranges::all_of(particle.model, finite) && std::ranges::all_of(particle.billboard_scale, finite))
            output[accepted++] = particle;
    }
    return accepted;
}

inline void observe_furnishing_flow(Address set, const native_scene::furnishing_flow::Effect& effect, bool shutting_off) {
    namespace flow = native_scene::furnishing_flow;
    static const auto references = [] {
        std::array<std::array<std::optional<uint32_t>, flow::material_count>, flow::effects.size()> result;
        for (size_t i = 0; i < result.size(); ++i)
            for (uint32_t material = 0; material < flow::material_count; ++material)
                if (flow::effects[i].supports(material))
                    result[i][material] = native_furniture_source::reaction_reference(flow::effects[i].name, material);
        return result;
    }();
    const auto& meshes = references[&effect - flow::effects.data()];
    const auto& stream_mesh = meshes[shutting_off ? flow::shutoff : flow::stream];
    const uint32_t stream_program = shutting_off ? flow::shutoff_program : flow::program;
    std::array<ParticlePlacement, max_particles> particles;
    size_t count = 0;
    auto emitter = nx::ld<Address>(set + 0x160);
    for (unsigned index = 0; emitter && index < 8 && count < particles.size(); ++index, emitter = nx::ld<Address>(emitter + 0x80)) {
        const auto resource = nx::ld<Address>(emitter + 0xa0);
        if (!resource) continue;
        const auto program = nx::ld<uint32_t>(resource + 0x954);
        if (program == stream_program && stream_mesh &&
            (!shutting_off || nx::ld<uint64_t>(resource + 0xa80) == flow::shutoff_mask)) {
            if (const auto stream = sample_furnishing_flow(set, emitter, resource, *stream_mesh, effect, shutting_off))
                particles[count++] = *stream;
        } else if (program == flow::ring_program && meshes[flow::ring] &&
                   nx::ld<uint64_t>(resource + 0xa40) == flow::ring_noise && nx::ld<uint64_t>(resource + 0xa60) == flow::ring_mask) {
            count += sample_furnishing_impact(set, emitter, resource, *meshes[flow::ring], true, std::span(particles).subspan(count));
        } else if (program == effect.splash_program && meshes[flow::splash] &&
                   nx::ld<uint64_t>(resource + 0xa40) == flow::splash_mask && nx::ld<uint64_t>(resource + 0x910) == flow::splash_model_id) {
            count += sample_furnishing_impact(set, emitter, resource, *meshes[flow::splash], false, std::span(particles).subspan(count));
        } else if (program == flow::steam_program && meshes[flow::steam] &&
                   nx::ld<uint64_t>(resource + 0xa40) == flow::steam_noise && nx::ld<uint64_t>(resource + 0xa60) == flow::steam_mask) {
            count += sample_furnishing_steam(set, emitter, resource, *meshes[flow::steam], std::span(particles).subspan(count));
        }
    }
    publish(nx::g_frame.load(std::memory_order_relaxed), std::span(particles).first(count), set);
}

}  // namespace native_reaction_particles
