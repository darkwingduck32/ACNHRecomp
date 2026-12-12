#pragma once

#include <algorithm>
#include <array>
#include <cmath>

namespace native_scene {

struct SkyScatterParameters {
    std::array<float, 4> atmosphere;  // Altitude, Rayleigh and Mie strengths, ground transmission.
    std::array<float, 4> sun_direction;

    bool operator==(const SkyScatterParameters&) const = default;
};

inline bool valid_sky_scatter(const SkyScatterParameters& sky) {
    const auto finite = [](float value) { return std::isfinite(value); };
    const auto& [altitude, rayleigh, mie, ground] = sky.atmosphere;
    const auto& [x, y, z, padding] = sky.sun_direction;
    const float length_squared = x * x + y * y + z * z;
    return std::ranges::all_of(sky.atmosphere, finite) && std::isfinite(padding) &&
           altitude > -6360.f && altitude <= 158.f && rayleigh >= 0.f && mie >= 0.f && ground >= 0.f &&
           length_squared >= .95f && length_squared <= 1.05f;
}

}  // namespace native_scene
