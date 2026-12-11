#pragma once

#include "model_capture/furniture_source.h"

#include <nx/runtime.h>

#include <algorithm>
#include <cmath>
#include <span>
#include <vector>

namespace native_reaction_particles {

using Address = uint64_t;
using Attribute = std::array<float, 4>;
using Vector = std::array<float, 3>;
using native_scene::reaction_particles::Emitter;
using native_scene::reaction_particles::effects;
using native_scene::reaction_particles::no_binding;
using native_scene::reaction_particles::reaction_ordinal;
using native_scene::reaction_particles::sprite_model;
inline constexpr size_t max_particles = 128, emitter_limit = 64;

struct ParticlePlacement {
    uint32_t mesh, effect, material;
    Attribute rgba;
    std::array<float, 12> model;
    Vector billboard_scale;
    float roll;
    bool billboard;
};

inline std::mutex capture_lock;
inline uint64_t observed_frame = UINT64_MAX;
inline std::array<ParticlePlacement, max_particles> observed;
inline size_t observed_count{};

inline bool read(void* destination, Address source, size_t bytes) {
    SIZE_T copied{};
    return source && ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(source),
                                       destination, bytes, &copied) && copied == bytes;
}

inline bool read_attributes(Address emitter, size_t slot, std::span<Attribute> values) {
    return read(values.data(), nx::ld<Address>(emitter + slot), values.size_bytes());
}

inline uint64_t sprite_texture(Address emitter) {
    const auto resource = nx::ld<Address>(emitter + 0xa0);
    if (!resource || nx::ld<uint64_t>(resource + 0x8c0) != no_binding ||
        nx::ld<uint64_t>(resource + 0xa60) != no_binding || nx::ld<uint64_t>(resource + 0xa80) != no_binding) return 0;
    const auto sampling = nx::ld<uint32_t>(resource + 0xa48);
    if ((sampling != 0 && sampling != 0x0101 && sampling != 0x0202) ||
        nx::ld<uint64_t>(resource + 0xa50) || nx::ld<uint64_t>(resource + 0xa58)) return 0;
    // The standard one-map shader uses a zeroed custom material block.
    std::array<uint8_t, 0x24> material_flags{};
    if (!read(material_flags.data(), resource + 0xaa0, material_flags.size()) ||
        std::ranges::any_of(material_flags, [](uint8_t flag) { return flag != 0; })) return 0;
    const auto texture = nx::ld<uint64_t>(resource + 0xa40);
    return texture == no_binding ? 0 : texture;
}

inline size_t sample_emitter(Address emitter, const Emitter& binding, uint32_t effect,
                             std::span<const std::optional<uint32_t>> references,
                             std::span<ParticlePlacement> output, bool sprite = false) {
    const auto resource = nx::ld<Address>(emitter + 0xa0);
    if (!resource || nx::ld<uint64_t>(resource + 0x8c0) != binding.primitive ||
        nx::ld<uint64_t>(resource + 0xa40) != binding.primary ||
        nx::ld<uint64_t>(resource + 0xa60) != binding.secondary ||
        nx::ld<uint64_t>(resource + 0xa80) != binding.tertiary) return 0;
    const auto count = std::min({size_t(nx::ld<uint32_t>(emitter + 0x28)), output.size(), emitter_limit});
    const auto age = nx::ld<float>(emitter + 0x44);
    if (!count || !std::isfinite(age)) return 0;

    const bool billboard = binding.primitive == no_binding;
    const bool layered = billboard && binding.tertiary != no_binding;
    const bool ripple = billboard && binding.secondary != no_binding && !layered;
    Attribute tint{1, 1, 1, 1};
    if (billboard) {
        if (!read(tint.data(), resource + 0x9f0, sizeof(tint))) return 0;
        if (binding.secondary != no_binding) tint[3] *= nx::ld<float>(resource + 0xa0c);
        if (!std::ranges::all_of(tint, [](float v) { return std::isfinite(v) && v >= 0 && v <= 1; })) return 0;
        if (layered) std::fill_n(tint.begin(), 3, 1.f); // The layered texture already contains the authored colors.
    }

    // Each birth position carries its lifespan and each velocity carries the birth time.
    std::array<Attribute, emitter_limit> positions, velocities, scales, basis_x, basis_y, basis_z;
    if (!read_attributes(emitter, 0xc8, {positions.data(), count}) ||
        !read_attributes(emitter, 0xd0, {velocities.data(), count}) ||
        !read_attributes(emitter, 0xe0, {scales.data(), count})) return 0;
    const bool has_roll = layered || (sprite && nx::ld<Address>(emitter + 0xf0));
    std::array<Attribute, emitter_limit> rotations;
    if (has_roll && !read_attributes(emitter, 0xf0, {rotations.data(), count})) return 0;
    // World-space births have three row streams. Local billboards stay attached to the current emitter transform.
    const auto x = nx::ld<Address>(emitter + 0x108);
    const auto y = nx::ld<Address>(emitter + 0x110);
    const auto z = nx::ld<Address>(emitter + 0x118);
    const auto basis_bytes = count * sizeof(Attribute);
    const bool local = !x && !y && !z;
    std::array<Attribute, 3> emitter_basis{};
    if (local) {
        std::array<Attribute, 4> columns{};
        if (!billboard || !read(columns.data(), emitter + 0x3d0, sizeof(columns))) return 0;
        for (size_t row = 0; row < emitter_basis.size(); ++row)
            for (size_t column = 0; column < columns.size(); ++column)
                emitter_basis[row][column] = columns[column][row];
    } else if (!read(basis_x.data(), x, basis_bytes) || !read(basis_y.data(), y, basis_bytes) ||
               !read(basis_z.data(), z, basis_bytes)) {
        return 0;
    }

    size_t accepted{};
    for (size_t i = 0; i < count; ++i) {
        const auto elapsed = age - velocities[i][3];
        const auto lifetime = positions[i][3];
        if (!std::isfinite(lifetime) || !(elapsed >= 0 && elapsed < lifetime)) continue;
        const auto progress = elapsed / lifetime;
        const auto atlas_time = std::max(0.f, elapsed - float(binding.atlas_delay));
        const auto cell = binding.atlas_frames == 1 ? 0u :
            uint32_t(std::min(atlas_time / float(binding.ticks_per_cell), float(binding.atlas_frames - 1)));
        const auto material = binding.material + cell;
        if (material >= references.size() || !references[material]) continue;
        const float roll = has_roll ? rotations[i][2] : 0.f;
        if (!std::isfinite(roll)) continue;
        const float fade = ripple ? 1.f - progress : std::min(4.f * (1.f - progress), 1.f);
        const float expansion = ripple ? 1.f + progress : 1.f;
        const auto basis = local ? emitter_basis : std::array{basis_x[i], basis_y[i], basis_z[i]};
        ParticlePlacement item{*references[material], effect, sprite ? UINT32_MAX : material, tint, {},
                               {scales[i][0] * expansion, scales[i][1] * expansion, scales[i][2]}, roll, billboard};
        item.rgba[3] *= fade;
        for (size_t row = 0; row < 3; ++row) {
            auto position = basis[row][3];
            for (size_t axis = 0; axis < 3; ++axis) {
                position += basis[row][axis] * (positions[i][axis] + velocities[i][axis] * elapsed);
                item.model[4 * row + axis] = basis[row][axis] * scales[i][axis];
            }
            item.model[4 * row + 3] = position;
        }
        if (std::ranges::all_of(item.model, [](float v) { return std::isfinite(v) && std::abs(v) < 100000.f; }))
            output[accepted++] = item;
    }
    return accepted;
}

inline void observe(Address set) {
    if (!native_furniture_source::reaction_particles_enabled()) return;
    const auto ordinal = nx::ld<uint32_t>(set + 0x30);
    if (!reaction_ordinal(ordinal)) return;
    const auto member = std::ranges::find(effects, ordinal, &native_scene::reaction_particles::Effect::ordinal);
    static const auto references = [] {
        std::array<std::array<std::optional<uint32_t>, 6>, effects.size()> result{};
        for (size_t i = 0; i < effects.size(); ++i)
            for (uint32_t material = 0; material < effects[i].material_count; ++material)
                result[i][material] = native_furniture_source::reaction_reference(effects[i].name, material);
        return result;
    }();
    const auto effect = static_cast<uint32_t>(member - effects.begin());
    const auto frame = nx::g_frame.load(std::memory_order_relaxed);
    std::array<ParticlePlacement, max_particles> particles;
    auto emitter = nx::ld<Address>(set + 0x160);
    size_t count{};
    for (size_t i = 0; emitter && i < 16 && count < particles.size(); ++i) {
        auto remaining = std::span(particles).subspan(count);
        if (member != effects.end() && i < member->emitter_count) {
            const auto& binding = member->emitters[i];
            count += sample_emitter(emitter, binding, effect, references[effect], remaining);
        } else if (nx::ld<uint32_t>(emitter + 0x28)) {
            if (const auto texture = sprite_texture(emitter)) {
                const std::array mesh{native_furniture_source::reaction_reference(sprite_model, ordinal, texture)};
                count += sample_emitter(emitter, {0, no_binding, texture, no_binding}, effect, mesh, remaining, true);
            }
        }
        emitter = nx::ld<Address>(emitter + 0x80);
    }
    if (!count) return;
    std::lock_guard guard(capture_lock);
    if (observed_frame != UINT64_MAX && frame < observed_frame) return;
    if (observed_frame != frame) {
        observed_frame = frame;
        observed_count = 0;
    }
    const auto copied = std::min(count, observed.size() - observed_count);
    std::copy_n(particles.begin(), copied, observed.begin() + observed_count);
    observed_count += copied;
}

inline Vector unit_axis(Vector axis) {
    const float length = std::sqrt(axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2]);
    if (!(length > 0) || !std::isfinite(length)) return {};
    for (auto& value : axis) value /= length;
    return axis;
}

template <class Instance>
inline void append(uint64_t frame, std::span<const float, 16> camera, std::vector<Instance>& instances, size_t limit) {
    if (!native_furniture_source::reaction_particles_enabled()) return;
    std::lock_guard guard(capture_lock);
    if (frame != observed_frame || !observed_count || instances.size() >= limit) return;
    const auto count = std::min(observed_count, limit - instances.size());
    const auto right = unit_axis({camera[0], camera[1], camera[2]});
    // The Vulkan projection flips the view's vertical axis.
    const auto up = unit_axis({-camera[4], -camera[5], -camera[6]});
    const Vector facing{right[1] * up[2] - right[2] * up[1], right[2] * up[0] - right[0] * up[2],
                        right[0] * up[1] - right[1] * up[0]};
    static const bool trace = std::getenv("NX_REACTION_WITNESS") != nullptr;
    size_t flower_count{};
    size_t sprite_count{};
    std::array<size_t, 3> ripple_counts{};
    std::array<uint32_t, effects.size()> material_masks{};
    const ParticlePlacement* first_flower{};
    for (size_t i = 0; i < count; ++i) {
        const auto& particle = observed[i];
        auto& instance = instances.emplace_back();
        instance.mesh = particle.mesh;
        std::ranges::copy(particle.rgba, instance.rgba);
        std::ranges::copy(particle.model, instance.model);
        if (particle.billboard) {
            const float cosine = particle.roll ? std::cos(particle.roll) : 1.f;
            const float sine = particle.roll ? std::sin(particle.roll) : 0.f;
            for (size_t row = 0; row < 3; ++row) {
                instance.model[4 * row] = (right[row] * cosine + up[row] * sine) * particle.billboard_scale[0];
                instance.model[4 * row + 1] = (up[row] * cosine - right[row] * sine) * particle.billboard_scale[1];
                instance.model[4 * row + 2] = facing[row] * particle.billboard_scale[2];
            }
        }
        if (trace && particle.effect == 0) {
            ++flower_count;
            if (!first_flower) first_flower = &particle;
        } else if (trace && particle.effect == 1 && particle.material != UINT32_MAX) {
            ++ripple_counts[particle.material];
        }
        if (trace && particle.material == UINT32_MAX) {
            ++sprite_count;
            if (particle.effect == 1) ++ripple_counts[2];
        } else if (trace && particle.effect < effects.size()) {
            material_masks[particle.effect] |= 1u << particle.material;
        }
    }
    if (first_flower && (frame & 3) == 0)
        std::fprintf(stderr, "live reaction particles frame=%llu count=%zu first=%.3f/%.3f/%.3f opacity=%.4f\n",
                     static_cast<unsigned long long>(frame), flower_count, first_flower->model[3],
                     first_flower->model[7], first_flower->model[11], first_flower->rgba[3]);
    if (trace && (frame & 3) == 0 && (ripple_counts[0] || ripple_counts[1] || ripple_counts[2]))
        std::fprintf(stderr, "live reaction ripple frame=%llu glow=%zu ring=%zu sparkles=%zu\n",
                     static_cast<unsigned long long>(frame), ripple_counts[0], ripple_counts[1], ripple_counts[2]);
    if (sprite_count && (frame & 3) == 0)
        std::fprintf(stderr, "live reaction sprites frame=%llu count=%zu\n", static_cast<unsigned long long>(frame), sprite_count);
    if (trace)
        for (size_t i = 2; i < effects.size(); ++i)
            if (material_masks[i])
                std::fprintf(stderr, "live reaction effect %.*s frame=%llu materials=%x\n", int(effects[i].name.size()),
                             effects[i].name.data(), static_cast<unsigned long long>(frame), material_masks[i]);
}

}  // namespace native_reaction_particles
