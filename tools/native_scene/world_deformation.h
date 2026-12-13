#pragma once

#include <array>
#include <cmath>
#include <numbers>
#include <span>

namespace native_scene {

// CPU point transform matching the order and parameters in drum.glsl.
inline std::array<double, 3> deform_world_point(std::array<double, 3> point,
                                                std::span<const float, 4> wave,
                                                std::span<const float, 4> drum) {
    const auto wave_height = [](double t) {
        const double fundamental = std::cos(t);
        return fundamental * fundamental * std::cos(3 * t) * std::cos(5 * t);
    };
    const double x = point[0], z = point[2];
    if (wave[1] != 0) point[0] += 0.5 * wave[1] * wave_height(z * wave[2]);
    if (wave[3] != 0) point[2] += 0.5 * wave[3] * wave_height(x * wave[0]);
    if (drum[2] != 0 && drum[0] != 0) {
        const double angle = (point[2] + drum[1]) * drum[0] * (std::numbers::pi / (180.0 * 160.0));
        const double radius = double(drum[3]) / drum[0];
        const double height = point[1] + radius;
        point[1] += drum[2] * (height * std::cos(angle) - radius - point[1]);
        point[2] += drum[2] * (height * std::sin(angle) - point[2]);
    }
    return point;
}

}  // namespace native_scene
