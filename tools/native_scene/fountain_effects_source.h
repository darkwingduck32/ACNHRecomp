#pragma once

namespace native_reaction_particles {

inline bool matches_fountain_emitter(Address resource, const native_scene::fountain_effects::Material& material) {
    if (nx::ld<uint32_t>(resource + 0x954) != material.program ||
        (material.index_count && nx::ld<uint64_t>(resource + 0x910) != material.model_id)) return false;
    for (size_t slot = 0; slot < material.texture_ids.size(); ++slot)
        if (nx::ld<uint64_t>(resource + 0xa40 + 0x20 * slot) != material.texture_ids[slot]) return false;
    return true;
}

inline size_t sample_fountain_emitter(Address set, Address emitter, Address resource,
                                      const native_scene::fountain_effects::Material& material, uint32_t mesh,
                                      std::span<ParticlePlacement> output) {
    const bool jet = material.index_count != 0;
    const bool column = material.layer == native_scene::fountain_effects::Layer::column;
    // A fountain ring buffer includes expired birth slots, including the plaza's 100-slot spray.
    constexpr size_t sample_limit = 128;
    const auto count = std::min(sample_limit, size_t(nx::ld<uint32_t>(emitter + 0x28)));
    const auto active = nx::ld<uint32_t>(emitter + 0x30);
    if (!count || active >= 3) return 0;
    const auto buffer = nx::ld<Address>(emitter + 0x750 + sizeof(Address) * active);
    std::array<Attribute, 7> dynamic;
    std::array<Attribute, sample_limit> positions, births, scales, seeds;
    if (!read(dynamic.data(), buffer, sizeof(dynamic)) ||
        !read_attributes(emitter, 0x1d0, {positions.data(), count}) ||
        !read_attributes(emitter, 0x1d8, {births.data(), count}) ||
        !read_attributes(emitter, 0x1e8, {scales.data(), count})) return 0;
    if (!jet && !read_attributes(emitter, 0x1f0, {seeds.data(), count})) return 0;
    BillboardCurve size, opacity;
    if (!read_billboard_curve(resource + 0x600, size, nx::ld<uint32_t>(resource + 0x70)) ||
        !read_billboard_curve(resource + 0x440, opacity, nx::ld<uint32_t>(resource + 0x64))) return 0;

    const auto finite = [](float x) { return std::isfinite(x); };
    const float tick = dynamic[2][0], strength = dynamic[3][0], drag = nx::ld<float>(resource + 0xc0);
    const float pattern_scroll = nx::ld<float>(resource + 0x2c4);
    const float lateral_scroll = nx::ld<float>(resource + 0x310);
    const float detail_scroll = nx::ld<float>(resource + 0x314);
    if (!finite(tick) || !(strength >= 0.f && strength <= 8.f) || !(drag > 0.f && drag <= 1.f) ||
        !finite(pattern_scroll) || !finite(lateral_scroll) || !finite(detail_scroll) ||
        !finite(dynamic[0][3]) || !finite(dynamic[1][3])) return 0;
    const DampedMotion motion{{}, drag, 0.f};

    size_t added = 0;
    for (size_t i = 0; i < count && added < output.size(); ++i) {
        const float age = tick - births[i][3];
        const float life = std::trunc(positions[i][3]);
        if (!(age >= 0.f && age < life) || !std::ranges::all_of(positions[i], finite) ||
            !std::ranges::all_of(births[i], finite) || !std::ranges::all_of(scales[i], finite)) continue;
        const float progress = age / life;
        const auto growth = size.evaluate(progress);
        const auto alpha = opacity.evaluate(progress);
        ParticlePlacement particle{.mesh = mesh, .effect = static_cast<uint32_t>(effects.size()), .emitter_source = set};
        std::array<Vector, 3> basis{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};
        if (column) {
            particle.rgba = {std::remainder(-age * lateral_scroll, 1.f), std::remainder(age * detail_scroll, 1.f),
                             std::fmod(age, 1000.f), alpha[0] * dynamic[0][3] * strength};
        } else if (jet) {
            particle.rgba = {std::remainder(-age * pattern_scroll, 1.f), std::remainder(age * detail_scroll, 1.f),
                             dynamic[0][3] * alpha[0], dynamic[1][3] * strength};
        } else {
            if (!std::ranges::all_of(seeds[i], [](float x) { return x >= 0.f && x <= 1.f; })) continue;
            basis = {{{1.f, 0.f, 0.f}, {0.f, 0.f, -1.f}, {0.f, 1.f, 0.f}}};
            particle.rgba = {seeds[i][0], seeds[i][1], age, alpha[0] * dynamic[0][3] * strength};
        }

        const auto offset = motion.displacement(births[i], age);
        for (size_t row = 0; row < 3; ++row) {
            const auto& emitter_row = dynamic[4 + row];
            for (size_t column = 0; column < 3; ++column) {
                const auto& direction = basis[column];
                const float radius = scales[i][column] * growth[column] * dynamic[3][column + 1] * (jet ? 1.f : .5f);
                particle.model[4 * row + column] = radius * (emitter_row[0] * direction[0] +
                    emitter_row[1] * direction[1] + emitter_row[2] * direction[2]);
            }
            particle.model[4 * row + 3] = emitter_row[3];
            for (size_t axis = 0; axis < 3; ++axis)
                particle.model[4 * row + 3] += emitter_row[axis] * (positions[i][axis] + offset[axis] * scales[i][3]);
        }
        if (std::ranges::all_of(particle.model, finite) && std::ranges::all_of(particle.rgba, finite))
            output[added++] = particle;
    }
    return added;
}

inline void observe_fountain(Address set, const native_scene::fountain_effects::Effect& effect) {
    std::array<ParticlePlacement, max_particles> particles;
    size_t count = 0;
    auto emitter = nx::ld<Address>(set + 0x160);
    for (size_t index = 0; emitter && index < 8 && count < particles.size(); ++index, emitter = nx::ld<Address>(emitter + 0x80)) {
        const auto resource = nx::ld<Address>(emitter + 0xa0);
        if (!resource) continue;
        for (uint32_t layer = 0; layer < effect.layers.size(); ++layer) {
            const auto* material = effect.layers[layer];
            if (!material || !matches_fountain_emitter(resource, *material)) continue;
            if (const auto mesh = native_furniture_source::reaction_reference(effect.name, layer))
                count += sample_fountain_emitter(set, emitter, resource, *material, *mesh, std::span(particles).subspan(count));
            break;
        }
    }
    publish(nx::g_frame.load(std::memory_order_relaxed), std::span(particles).first(count), set);
}

}  // namespace native_reaction_particles
