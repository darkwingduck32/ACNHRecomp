#pragma once

#include "../sky_parameters.h"

#include <array>
#include <cmath>

namespace native_scene {

// Packed in vec4 units for the renderer's uniform buffer. The scene stream
// writes these exact authored channels and never contains a GPU texture.
struct ParkSkyAtmosphere {
    SkyScatterParameters scatter;
    std::array<float, 4> tint;
    std::array<float, 4> lookup;          // Lookup tilt, sun-horizon offset, environment-probe weight.
    std::array<float, 4> light;
    std::array<float, 4> light_direction;
    std::array<float, 4> lobes;
    std::array<float, 4> exposure;       // Mie lobe, direct visibility, optical scale.
    std::array<float, 4> transition;     // Night material weight, probe sun lobes.

    bool operator==(const ParkSkyAtmosphere&) const = default;
};
static_assert(sizeof(ParkSkyAtmosphere) == 144);

inline bool valid_park_sky_atmosphere(const ParkSkyAtmosphere& sky) {
    const auto finite = [](const auto& values) {
        for (float value : values)
            if (!std::isfinite(value)) return false;
        return true;
    };
    const auto& [x, y, z, _] = sky.light_direction;
    const auto direction_squared = x * x + y * y + z * z;
    // The lookup tilt is a rotation angle in radians. The shader uses its sine and cosine.
    return valid_sky_scatter(sky.scatter) && finite(sky.tint) && finite(sky.lookup) &&
        finite(sky.light) && finite(sky.light_direction) && finite(sky.lobes) &&
        finite(sky.exposure) && finite(sky.transition) && direction_squared >= .95f && direction_squared <= 1.05f &&
        std::abs(sky.lookup[1]) <= 4000.f &&
        sky.lookup[2] >= 0.f && sky.lookup[2] <= 1.f &&
        sky.exposure[2] > 0.f && sky.transition[0] >= 0.f && sky.transition[0] <= 1.f;
}

} // namespace native_scene
