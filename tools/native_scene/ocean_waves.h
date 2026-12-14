#pragma once

#include <algorithm>
#include <array>
#include <cmath>

namespace native_scene {

struct OceanWaveLayer {
    std::array<float, 2> origin;
    std::array<float, 2> inverse_extent;
    std::array<float, 2> rotation;
    float strength, reserved{};

    bool operator==(const OceanWaveLayer&) const = default;
};
using OceanWaves = std::array<OceanWaveLayer, 2>;
static_assert(sizeof(OceanWaves) == 64);

inline bool valid_ocean_waves(const OceanWaves& waves) {
    return std::ranges::all_of(waves, [](const auto& layer) {
        const auto [cosine, sine] = layer.rotation;
        const float length = cosine * cosine + sine * sine;
        return std::ranges::all_of(layer.origin, [](float value) { return std::isfinite(value); }) &&
               std::ranges::all_of(layer.inverse_extent, [](float value) { return value > 0.f && value <= 1.f; }) &&
               length > .98f && length < 1.02f && layer.strength >= 0.f && layer.strength <= 16.f &&
               layer.reserved == 0.f;
    });
}

} // namespace native_scene
