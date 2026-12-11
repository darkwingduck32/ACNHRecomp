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
inline constexpr size_t max_particles = 128, emitter_limit = 64;

struct ParticlePlacement {
    uint32_t mesh, effect, material;
    Attribute rgba;
    std::array<float, 12> model;
    Vector billboard_scale;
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

inline size_t sample_emitter(Address emitter, const Emitter& binding, uint32_t effect, uint32_t mesh,
                             std::span<ParticlePlacement> output) {
    const auto resource = nx::ld<Address>(emitter + 0xa0);
    if (!resource || nx::ld<uint64_t>(resource + 0x8c0) != binding.primitive ||
        nx::ld<uint64_t>(resource + 0xa40) != binding.primary ||
        nx::ld<uint64_t>(resource + 0xa60) != binding.secondary) return 0;
    const auto count = std::min({size_t(nx::ld<uint32_t>(emitter + 0x28)), output.size(), emitter_limit});
    const auto age = nx::ld<float>(emitter + 0x44);
    if (!count || !std::isfinite(age)) return 0;

    const bool billboard = binding.primitive == no_binding;
    const bool secondary_mask = billboard && binding.secondary != no_binding;
    Attribute tint{1, 1, 1, 1};
    if (billboard) {
        if (!read(tint.data(), resource + 0x9f0, sizeof(tint))) return 0;
        if (secondary_mask) tint[3] *= nx::ld<float>(resource + 0xa0c);
        if (!std::ranges::all_of(tint, [](float v) { return std::isfinite(v) && v >= 0 && v <= 1; })) return 0;
    }

    // These are the CPU birth streams. Each position carries its lifespan,
    // each velocity carries the birth time, and the last three streams carry the birth transform.
    std::array<Attribute, emitter_limit> positions, velocities, scales, basis_x, basis_y, basis_z;
    if (!read_attributes(emitter, 0xc8, {positions.data(), count}) ||
        !read_attributes(emitter, 0xd0, {velocities.data(), count}) ||
        !read_attributes(emitter, 0xe0, {scales.data(), count}) ||
        !read_attributes(emitter, 0x108, {basis_x.data(), count}) ||
        !read_attributes(emitter, 0x110, {basis_y.data(), count}) ||
        !read_attributes(emitter, 0x118, {basis_z.data(), count})) return 0;

    size_t accepted{};
    for (size_t i = 0; i < count; ++i) {
        const auto elapsed = age - velocities[i][3];
        const auto lifetime = positions[i][3];
        if (!std::isfinite(lifetime) || !(elapsed >= 0 && elapsed < lifetime)) continue;
        const auto progress = elapsed / lifetime;
        const float fade = secondary_mask ? 1.f - progress : std::min(4.f * (1.f - progress), 1.f);
        const float expansion = secondary_mask ? 1.f + progress : 1.f;
        const std::array<Attribute, 3> basis{basis_x[i], basis_y[i], basis_z[i]};
        ParticlePlacement item{mesh, effect, binding.material, tint, {},
                               {scales[i][0] * expansion, scales[i][1] * expansion, scales[i][2]}, billboard};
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
    const auto member = std::ranges::find(effects, nx::ld<uint32_t>(set + 0x30), &native_scene::reaction_particles::Effect::ordinal);
    if (member == effects.end()) return;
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
    for (size_t i = 0; emitter && i < member->emitter_count && count < particles.size(); ++i) {
        const auto& binding = member->emitters[i];
        if (const auto mesh = references[effect][binding.material])
            count += sample_emitter(emitter, binding, effect, *mesh, std::span(particles).subspan(count));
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
    std::array<size_t, 3> ripple_counts{};
    const ParticlePlacement* first_flower{};
    for (size_t i = 0; i < count; ++i) {
        const auto& particle = observed[i];
        auto& instance = instances.emplace_back();
        instance.mesh = particle.mesh;
        std::ranges::copy(particle.rgba, instance.rgba);
        std::ranges::copy(particle.model, instance.model);
        if (particle.billboard) {
            for (size_t row = 0; row < 3; ++row) {
                instance.model[4 * row] = right[row] * particle.billboard_scale[0];
                instance.model[4 * row + 1] = up[row] * particle.billboard_scale[1];
                instance.model[4 * row + 2] = facing[row] * particle.billboard_scale[2];
            }
        }
        if (trace && particle.effect == 0) {
            ++flower_count;
            if (!first_flower) first_flower = &particle;
        } else if (trace && particle.effect == 1) {
            ++ripple_counts[particle.material];
        }
    }
    if (first_flower && (frame & 3) == 0)
        std::fprintf(stderr, "live reaction particles frame=%llu count=%zu first=%.3f/%.3f/%.3f opacity=%.4f\n",
                     static_cast<unsigned long long>(frame), flower_count, first_flower->model[3],
                     first_flower->model[7], first_flower->model[11], first_flower->rgba[3]);
    if (trace && (frame & 3) == 0 && (ripple_counts[0] || ripple_counts[1] || ripple_counts[2]))
        std::fprintf(stderr, "live reaction ripple frame=%llu glow=%zu ring=%zu sparkles=%zu\n",
                     static_cast<unsigned long long>(frame), ripple_counts[0], ripple_counts[1], ripple_counts[2]);
}

}  // namespace native_reaction_particles
