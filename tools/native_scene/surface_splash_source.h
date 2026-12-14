#pragma once

#include "shore_contact_reference.h"

namespace native_reaction_particles {

enum class SplashContact { rain, watering, river_sprite, river_ring };

struct SurfaceSplashProfile {
    std::string_view name;
    uint32_t layer, program, size_keys;
    SplashContact contact = SplashContact::rain;
    uint64_t mask = 0x2fee8951;
};

inline constexpr uint32_t rain_splash_ordinal = 0x2a;
inline constexpr SurfaceSplashProfile rain_splash{"Env_RainSplash", 0, 0x43, 4};
inline constexpr SurfaceSplashProfile watering_splash{
    native_scene::watering_particles::damp_name, 1, 0x44, 4, SplashContact::watering};
inline constexpr SurfaceSplashProfile special_watering_splash{
    native_scene::watering_particles::special_damp_name, 1, 0x42, 5, SplashContact::watering};
inline constexpr SurfaceSplashProfile river_watering_sprite{
    native_scene::watering_particles::water_splash_name, 0,
    native_scene::watering_particles::water_splash_program, 4, SplashContact::river_sprite};
inline constexpr SurfaceSplashProfile river_watering_ring{
    native_scene::watering_particles::water_splash_name, 1, native_scene::watering_particles::water_ring_program,
    4, SplashContact::river_ring, native_scene::watering_particles::water_ring_mask};
inline constexpr size_t splash_emitter_capacity = 96;

struct SurfaceSplash {
    float x, z;
    std::array<float, 2> half_size;
    std::array<Vector, 2> axes;
    Attribute pigment;
    float origin_y;
    Address emitter_source;
    uint32_t mesh;
    SplashContact contact;
};

inline std::array<SurfaceSplash, 256> surface_splashes;
inline size_t surface_splash_count{};
inline uint64_t surface_splash_frame = UINT64_MAX;

inline void publish_surface_splashes(uint64_t frame, Address emitter, std::span<const SurfaceSplash> splashes) {
    std::lock_guard guard(capture_lock);
    if (surface_splash_frame != UINT64_MAX && frame < surface_splash_frame) return;
    if (surface_splash_frame != frame) {
        surface_splash_frame = frame;
        surface_splash_count = 0;
    }
    const auto current = std::span(surface_splashes).first(surface_splash_count);
    const auto kept = std::ranges::remove(current, emitter, &SurfaceSplash::emitter_source);
    surface_splash_count = static_cast<size_t>(kept.begin() - current.begin());
    const auto copied = std::min(splashes.size(), surface_splashes.size() - surface_splash_count);
    std::copy_n(splashes.begin(), copied, surface_splashes.begin() + surface_splash_count);
    surface_splash_count += copied;
}

inline void observe_surface_splash(Address set, uint64_t frame, const SurfaceSplashProfile& profile) {
    auto emitter = nx::ld<Address>(set + 0x160);
    if (profile.layer && emitter) emitter = nx::ld<Address>(emitter + 0x80);
    if (!emitter) return;
    const auto resource = nx::ld<Address>(emitter + 0xa0);
    const auto count = nx::ld<uint32_t>(emitter + 0x28);
    const auto active = nx::ld<uint32_t>(emitter + 0x30);
    if (!count) {
        publish_surface_splashes(frame, emitter, {});
        return;
    }
    const bool ring = profile.contact == SplashContact::river_ring;
    const auto alpha_keys = ring ? 3u : 2u;
    if (!resource || count > splash_emitter_capacity || active >= 3 ||
        nx::ld<uint32_t>(resource + 0x954) != profile.program || nx::ld<uint32_t>(resource + 0x958) != 0x1e ||
        nx::ld<uint64_t>(resource + 0xa40) != profile.mask || nx::ld<uint32_t>(resource + 0x60) != (ring ? 0u : 3u) ||
        nx::ld<uint32_t>(resource + 0x64) != alpha_keys || nx::ld<uint32_t>(resource + 0x70) != profile.size_keys ||
        nx::ld<float>(resource + 0x90) != 0.f || nx::ld<float>(resource + 0xd0) != 0.f ||
        nx::ld<float>(resource + 0xd8) != 0.f) return;
    const auto mesh = native_furniture_source::reaction_reference(profile.name, profile.layer);
    if (!mesh) return;

    const auto buffer = nx::ld<Address>(emitter + 0x750 + active * sizeof(Address));
    std::array<Attribute, 4> uniform{};
    std::array<Attribute, 3> palette{};
    std::array<Attribute, splash_emitter_capacity> position, birth, scale, seed, rotation, row_x, row_z;
    BillboardCurve opacity, growth;
    const auto angular = read_billboard_angular_motion(resource, nx::ld<uint32_t>(resource + 0x50));
    if (!angular || !read(uniform.data(), buffer, sizeof uniform) ||
        !read(palette.data(), resource + 0x3c0, sizeof palette) ||
        !read_billboard_curve(resource + 0x440, opacity, alpha_keys) ||
        !read_billboard_curve(resource + 0x600, growth, profile.size_keys) ||
        !read_attributes(emitter, 0x1d0, std::span(position).first(count)) ||
        !read_attributes(emitter, 0x1d8, std::span(birth).first(count)) ||
        !read_attributes(emitter, 0x1e8, std::span(scale).first(count)) ||
        !read_attributes(emitter, 0x1f0, std::span(seed).first(count)) ||
        (!ring && !read_attributes(emitter, 0xf0, std::span(rotation).first(count))) ||
        !read_attributes(emitter, 0x108, std::span(row_x).first(count)) ||
        !read_attributes(emitter, 0x118, std::span(row_z).first(count))) return;

    const auto brightness = nx::ld<float>(resource + 0x3b0);
    const auto origin_y = nx::ld<float>(resource + 0xd4);
    if (!(brightness >= 0.f && brightness < 10.f && origin_y >= 0.f && origin_y <= 2.f)) return;
    const auto finite = [](float value) { return std::isfinite(value) && std::abs(value) < 100000.f; };
    std::array<SurfaceSplash, splash_emitter_capacity> evaluated;
    size_t used{};
    for (size_t index = 0; index < count; ++index) {
        const float life = std::trunc(position[index][3]);
        const float age = uniform[2][0] - birth[index][3];
        if (!(age >= 0.f && age < life && life <= 60.f && birth[index][0] == 0.f && birth[index][2] == 0.f &&
              position[index][1] == 0.f && std::ranges::all_of(seed[index], [](float v) { return v >= 0.f && v <= 1.f; })))
            continue;
        const auto& color = ring ? palette.front() : palette[std::min(size_t(seed[index][0] * palette.size()), palette.size() - 1)];
        const auto size = growth.evaluate(age / life);
        const auto& x = row_x[index];
        const auto& z = row_z[index];
        const auto& point = position[index];
        SurfaceSplash splash{
            .x = std::fma(x[0], point[0], std::fma(x[2], point[2], x[3])),
            .z = std::fma(z[0], point[0], std::fma(z[2], point[2], z[3])),
            .half_size = {.5f * size[0] * scale[index][0] * uniform[3][1],
                          .5f * size[1] * scale[index][1] * uniform[3][2]},
            // The ring spans the emitter's horizontal X and negative Z axes.
            .axes = ring ? std::array{unit_axis({x[0], 0.f, z[0]}), unit_axis({-x[2], 0.f, -z[2]})}
                         : rotated_billboard_axes(angular->rotation(rotation[index], seed[index], age)),
            .pigment = {color[0] * uniform[0][0] * brightness, color[1] * uniform[0][1] * brightness,
                        color[2] * uniform[0][2] * brightness, opacity.evaluate(age / life)[0] * uniform[0][3] * uniform[3][0]},
            .origin_y = origin_y,
            .emitter_source = emitter,
            .mesh = *mesh,
            .contact = profile.contact,
        };
        if (finite(splash.x) && finite(splash.z) && splash.pigment[3] > 0.f &&
            std::ranges::all_of(splash.half_size, [](float value) { return value > 0.f && value < 20.f; }) &&
            std::ranges::all_of(splash.axes[0], finite) && std::ranges::all_of(splash.axes[1], finite) &&
            std::ranges::all_of(splash.pigment, finite))
            evaluated[used++] = splash;
    }
    publish_surface_splashes(frame, emitter, std::span(evaluated).first(used));
}

template <class Instance, class Receiver>
inline void append_surface_splashes(uint64_t frame, std::span<const float, 16> camera, std::vector<Instance>& instances,
                                    size_t limit, Receiver&& receiver, bool live_shoreline) {
    std::lock_guard guard(capture_lock);
    if (frame != surface_splash_frame || !surface_splash_count || instances.size() >= limit) return;
    const auto right = unit_axis({camera[0], camera[1], camera[2]});
    const auto up = unit_axis({-camera[4], -camera[5], -camera[6]});
    const auto facing = cross(right, up);
    for (const auto& splash : std::span(surface_splashes).first(surface_splash_count)) {
        const auto height = receiver(splash.x, splash.z, splash.contact);
        if (!height && !live_shoreline) continue;
        const bool ring = splash.contact == SplashContact::river_ring;
        const bool water_only = ring || splash.contact == SplashContact::river_sprite;
        auto& instance = instances.emplace_back();
        instance.mesh = splash.mesh;
        std::ranges::copy(splash.pigment, instance.rgba);
        const Vector anchor{splash.x, height.value_or(0.f), splash.z};
        for (size_t axis = 0; axis < 3; ++axis) {
            const Vector view{right[axis], up[axis], facing[axis]};
            instance.model[4 * axis] = (ring ? splash.axes[0][axis] : dot(splash.axes[0], view)) * splash.half_size[0];
            instance.model[4 * axis + 1] = (ring ? splash.axes[1][axis] : dot(splash.axes[1], view)) * splash.half_size[1];
            instance.model[4 * axis + 3] = anchor[axis] + instance.model[4 * axis + 1] * splash.origin_y;
        }
        if (!height) native_scene::shore_contact::defer(instance, splash.x, splash.z, water_only);
        if (instances.size() == limit) break;
    }
}

}  // namespace native_reaction_particles
