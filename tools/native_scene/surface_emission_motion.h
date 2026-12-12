#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace native_scene {

inline constexpr uint32_t max_surface_emission_motion = 256;

struct SurfaceEmissionMotion {
    uint32_t instance;
    uint32_t shape;
    std::array<float, 4> uv_transform;
    float intensity;

    bool operator==(const SurfaceEmissionMotion&) const = default;
};

inline bool valid_surface_emission_motion(const SurfaceEmissionMotion& motion) {
    return motion.shape <= UINT16_MAX && std::isfinite(motion.intensity) && motion.intensity >= 0.f &&
           std::ranges::all_of(motion.uv_transform, [](float value) { return std::isfinite(value); });
}

}  // namespace native_scene
