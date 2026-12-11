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
inline constexpr size_t max_particles = 64;

struct ParticlePlacement {
    uint32_t mesh;
    Attribute rgba;
    std::array<float, 12> model;
};

// Qualified against the effect ordinal, mesh and texture in the 3.0.3 Park_Static archive.
inline constexpr uint32_t flower_set = 0x3c8;
inline constexpr uint64_t flower_primitive = 0x5f6dcea5;
inline constexpr uint64_t flower_texture = 0x46d2fa70;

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

inline size_t sample_emitter(Address emitter, uint32_t mesh, std::span<ParticlePlacement> output) {
    const auto resource = nx::ld<Address>(emitter + 0xa0);
    if (!resource || nx::ld<uint64_t>(resource + 0x8c0) != flower_primitive ||
        nx::ld<uint64_t>(resource + 0xa40) != flower_texture) return 0;
    const auto count = std::min<size_t>(nx::ld<uint32_t>(emitter + 0x28), output.size());
    const auto age = nx::ld<float>(emitter + 0x44);
    if (!count || !std::isfinite(age)) return 0;

    // These are the CPU birth streams. Each position carries its lifespan,
    // each velocity carries the birth time, and the last three streams carry the birth transform.
    std::array<Attribute, max_particles> positions, velocities, scales, basis_x, basis_y, basis_z;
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
        const float opacity = std::clamp(4.f * (1.f - progress), 0.f, 1.f);
        const std::array<Attribute, 3> basis{basis_x[i], basis_y[i], basis_z[i]};
        ParticlePlacement item{mesh, {1, 1, 1, opacity}, {}};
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
    if (!native_furniture_source::reaction_particles_enabled() || nx::ld<uint32_t>(set + 0x30) != flower_set) return;
    static const auto reference = native_furniture_source::flower_reference();
    if (!reference) return;
    const auto frame = nx::g_frame.load(std::memory_order_relaxed);
    std::array<ParticlePlacement, max_particles> particles;
    auto emitter = nx::ld<Address>(set + 0x160);
    size_t count{};
    for (size_t i = 0; emitter && i < 2; ++i) {
        count += sample_emitter(emitter, *reference, std::span(particles).subspan(count));
        emitter = nx::ld<Address>(emitter + 0x80);
    }
    if (!count) return;
    std::lock_guard guard(capture_lock);
    if (observed_frame != frame) {
        observed_frame = frame;
        observed_count = 0;
    }
    const auto copied = std::min(count, observed.size() - observed_count);
    std::copy_n(particles.begin(), copied, observed.begin() + observed_count);
    observed_count += copied;
}

template <class Instance>
inline void append(uint64_t frame, std::vector<Instance>& instances, size_t limit) {
    if (!native_furniture_source::reaction_particles_enabled()) return;
    std::lock_guard guard(capture_lock);
    if (frame != observed_frame || !observed_count || instances.size() >= limit) return;
    const auto count = std::min(observed_count, limit - instances.size());
    for (size_t i = 0; i < count; ++i) {
        const auto& particle = observed[i];
        auto& instance = instances.emplace_back();
        instance.mesh = particle.mesh;
        std::ranges::copy(particle.rgba, instance.rgba);
        std::ranges::copy(particle.model, instance.model);
    }
    static const bool trace = std::getenv("NX_REACTION_WITNESS") != nullptr;
    if (trace && (frame & 3) == 0)
        std::fprintf(stderr, "live reaction particles frame=%llu count=%zu first=%.3f/%.3f/%.3f opacity=%.4f\n",
                     static_cast<unsigned long long>(frame), count,
                     observed[0].model[3], observed[0].model[7], observed[0].model[11], observed[0].rgba[3]);
}

}  // namespace native_reaction_particles
