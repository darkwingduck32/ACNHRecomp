#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace native_scene {

struct HouseEntranceEnvironment {
    std::array<float, 4> dark_fog_color;
    std::array<float, 4> dark_fog_plane;
    std::array<float, 2> fog_controls;  // Inverse fog range and entrance ramp selector.
    float window_emission{};
    uint32_t has_window_emission{};
    std::array<float, 4> sun_direction;
    std::array<float, 4> sun_color;
    std::array<float, 4> scatter_range;  // Range, start distance, reserved.
    std::array<float, 4> scatter_color;
    std::array<float, 4> scatter_controls;  // Color lobe, sun lobe, strength, reserved.
};
static_assert(sizeof(HouseEntranceEnvironment) == 128);

inline bool valid_house_entrance_environment(const HouseEntranceEnvironment& value) {
    const auto finite = [](const auto& row) {
        return std::ranges::all_of(row, [](float x) { return std::isfinite(x); });
    };
    const auto& fog = value.dark_fog_plane;
    const auto& sun = value.sun_direction;
    const float sun_squared = sun[0] * sun[0] + sun[1] * sun[1] + sun[2] * sun[2];
    return finite(value.dark_fog_color) && finite(fog) && finite(value.fog_controls) &&
           finite(sun) && finite(value.sun_color) && finite(value.scatter_range) &&
           finite(value.scatter_color) && finite(value.scatter_controls) &&
           fog[0] == 0.f && fog[1] == 0.f && fog[2] < 0.f &&
           value.fog_controls[0] >= 0.f && value.fog_controls[1] >= 0.f && value.fog_controls[1] <= 1.f &&
           value.scatter_range[0] > 0.f && sun_squared >= .95f && sun_squared <= 1.05f &&
           value.has_window_emission <= 1 && std::isfinite(value.window_emission) && value.window_emission >= 0.f;
}

}  // namespace native_scene
