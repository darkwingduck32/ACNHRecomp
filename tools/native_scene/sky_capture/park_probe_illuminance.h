#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <span>
#include <vector>

namespace native_scene {

inline constexpr uint32_t max_park_probe_lobes = 3;

struct ParkProbeLobe {
    std::array<float, 3> light_travel;
    float roughness;
    std::array<float, 3> color;

    bool operator==(const ParkProbeLobe&) const = default;
};

// Stock can add illuminance before the pyramid and again to its diffuse mip.
struct ParkProbeIlluminance {
    std::vector<ParkProbeLobe> base, diffuse;

    bool empty() const { return base.empty() && diffuse.empty(); }
    bool operator==(const ParkProbeIlluminance&) const = default;
};

inline bool valid_park_probe_lobes(std::span<const ParkProbeLobe> lobes) {
    const auto finite = [](float value) { return std::isfinite(value); };
    return lobes.size() <= max_park_probe_lobes && std::ranges::all_of(lobes, [&](const auto& lobe) {
        // Evaluated light lobes can be broader than unit material roughness.
        return lobe.roughness > 0.f && finite(lobe.roughness) &&
               std::ranges::all_of(lobe.light_travel, finite) && std::ranges::all_of(lobe.color, finite);
    });
}

inline bool valid_park_probe_illuminance(const ParkProbeIlluminance& illuminance) {
    return valid_park_probe_lobes(illuminance.base) && valid_park_probe_lobes(illuminance.diffuse);
}

}  // namespace native_scene
