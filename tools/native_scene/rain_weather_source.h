#pragma once

#include "rain_weather.h"

namespace native_reaction_particles {

inline constexpr size_t max_rain_births = 768;

struct RainStreak {
    Vector center;
    Vector velocity;
    float half_width, half_height;
    Attribute pigment;
};

inline std::array<RainStreak, max_rain_births> rain_streaks;
inline size_t rain_streak_count{};
inline uint64_t rain_frame = UINT64_MAX;
inline uint32_t rain_mesh{};
inline float rain_stretch{};

inline void observe_rain_weather(Address set, uint64_t frame) {
    const auto emitter = nx::ld<Address>(set + 0x160);
    if (!emitter) return;
    const auto mesh = native_furniture_source::reaction_reference(native_scene::rain_weather::name, 0);
    const auto resource = nx::ld<Address>(emitter + 0xa0);
    const auto count = nx::ld<uint32_t>(emitter + 0x28);
    const auto active = nx::ld<uint32_t>(emitter + 0x30);
    if (!mesh || !resource || !count || count > max_rain_births || active >= 3 ||
        nx::ld<uint32_t>(resource + 0x954) != native_scene::rain_weather::program ||
        nx::ld<uint64_t>(resource + 0xa40) != native_scene::rain_weather::mask ||
        nx::ld<uint32_t>(resource + 0x60) != 3 || nx::ld<uint32_t>(resource + 0x64) != 3 ||
        nx::ld<uint32_t>(resource + 0x70) != 1 || nx::ld<float>(resource + 0x90) != 0.f ||
        nx::ld<float>(resource + 0xbc) != 0.f || nx::ld<float>(resource + 0xc0) != 1.f) return;

    const auto buffer = nx::ld<Address>(emitter + 0x750 + active * sizeof(Address));
    std::array<Attribute, 7> uniform{};
    std::array<Attribute, 3> palette{};
    std::array<Attribute, max_rain_births> position, birth, scale, seed;
    BillboardCurve opacity, growth;
    if (!read(uniform.data(), buffer, sizeof uniform) ||
        !read(palette.data(), resource + 0x3c0, sizeof palette) ||
        !read_billboard_curve(resource + 0x440, opacity, 3) ||
        !read_billboard_curve(resource + 0x600, growth, 1) ||
        !read_attributes(emitter, 0x1d0, std::span(position).first(count)) ||
        !read_attributes(emitter, 0x1d8, std::span(birth).first(count)) ||
        !read_attributes(emitter, 0x1e8, std::span(scale).first(count)) ||
        !read_attributes(emitter, 0x1f0, std::span(seed).first(count))) return;

    const auto stretch = nx::ld<float>(resource + 0x5f0);
    const auto brightness = nx::ld<float>(resource + 0x3b0);
    const auto finite = [](float value) { return std::isfinite(value) && std::abs(value) < 100000.f; };
    if (!(stretch >= 0.f && stretch < 10.f && brightness >= 0.f && brightness < 10.f)) return;
    std::lock_guard guard(capture_lock);
    if (rain_frame != UINT64_MAX && frame < rain_frame) return;
    rain_frame = frame;
    rain_mesh = *mesh;
    rain_stretch = stretch;
    rain_streak_count = 0;
    for (size_t index = 0; index < count; ++index) {
        const float life = std::trunc(position[index][3]);
        const float age = uniform[2][0] - birth[index][3];
        if (!(age >= 0.f && age < life && life <= 60.f && seed[index][0] >= 0.f && seed[index][0] <= 1.f)) continue;
        const auto& color = palette[std::min(size_t(seed[index][0] * palette.size()), palette.size() - 1)];
        const auto local = Vector{
            std::fma(birth[index][0], age * scale[index][3], position[index][0]),
            std::fma(birth[index][1], age * scale[index][3], position[index][1]),
            std::fma(birth[index][2], age * scale[index][3], position[index][2]),
        };
        RainStreak streak{};
        for (size_t axis = 0; axis < 3; ++axis) {
            const auto& row = uniform[4 + axis];
            streak.center[axis] = row[3];
            for (size_t term = 0; term < 3; ++term) {
                streak.center[axis] += row[term] * local[term];
                streak.velocity[axis] += row[term] * birth[index][term];
            }
            streak.pigment[axis] = color[axis] * uniform[0][axis] * brightness;
        }
        const auto size = growth.evaluate(age / life);
        streak.half_width = .5f * size[0] * scale[index][0] * uniform[3][1];
        streak.half_height = .5f * size[1] * scale[index][1] * uniform[3][2];
        streak.pigment[3] = opacity.evaluate(age / life)[0] * uniform[0][3] * uniform[3][0];
        if (streak.half_width > 0.f && streak.half_width < 20.f && streak.half_height > 0.f &&
            streak.half_height < 20.f && streak.pigment[3] > 0.f &&
            std::ranges::all_of(streak.center, finite) && std::ranges::all_of(streak.velocity, finite) &&
            std::ranges::all_of(streak.pigment, finite))
            rain_streaks[rain_streak_count++] = streak;
    }
}

template <class Instance>
inline void append_rain_weather(uint64_t frame, const Vector& right, const Vector& up,
                                std::vector<Instance>& instances, size_t limit) {
    if (frame != rain_frame || instances.size() >= limit) return;
    const auto count = std::min(rain_streak_count, limit - instances.size());
    for (const auto& streak : std::span(rain_streaks).first(count)) {
        auto& instance = instances.emplace_back();
        instance.mesh = rain_mesh;
        std::ranges::copy(streak.pigment, instance.rgba);
        // The stock camera-facing quad adds a velocity-proportional displacement to each corner.
        const auto direction = unit_axis(streak.velocity);
        const auto radius = std::hypot(streak.half_width, streak.half_height);
        const auto stretch_x = rain_stretch * dot(right, direction) * streak.half_width / radius;
        const auto stretch_y = rain_stretch * dot(up, direction) * streak.half_height / radius;
        for (size_t axis = 0; axis < 3; ++axis) {
            instance.model[4 * axis] = right[axis] * streak.half_width + streak.velocity[axis] * stretch_x;
            instance.model[4 * axis + 1] = up[axis] * streak.half_height + streak.velocity[axis] * stretch_y;
            instance.model[4 * axis + 3] = streak.center[axis];
        }
    }
}

}
