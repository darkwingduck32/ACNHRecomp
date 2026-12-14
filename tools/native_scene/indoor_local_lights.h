#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace native_scene {

inline constexpr uint32_t indoor_light_cell_count = 256;
inline constexpr uint32_t max_indoor_local_lights = 512;
using IndoorLightCell = std::array<int32_t, 8>;

struct IndoorLocalLight {
    std::array<float, 4> radiance_and_cone_weight;
    std::array<float, 4> position_and_inverse_falloff;
    std::array<float, 4> direction_and_cone_angle;
    std::array<float, 4> full_radius;

    bool operator==(const IndoorLocalLight&) const = default;
};
static_assert(sizeof(IndoorLocalLight) == 64);

struct IndoorLocalLights {
    std::array<float, 4> grid; // Origin X/Z and cell size X/Z.
    std::array<uint32_t, 2> dimensions;
    std::array<IndoorLightCell, indoor_light_cell_count> cells;
    std::vector<IndoorLocalLight> lights;

    bool operator==(const IndoorLocalLights&) const = default;
};

inline bool valid_indoor_local_lights(const IndoorLocalLights& lights) {
    const auto finite = [](const auto& row) {
        return std::ranges::all_of(row, [](float value) { return std::isfinite(value); });
    };
    const auto [width, depth] = lights.dimensions;
    if (!width || width > indoor_light_cell_count || !depth || depth > indoor_light_cell_count ||
        width * depth > indoor_light_cell_count || !finite(lights.grid) ||
        lights.grid[2] <= 0.f || lights.grid[3] <= 0.f ||
        lights.lights.empty() || lights.lights.size() > max_indoor_local_lights)
        return false;
    for (const auto& cell : lights.cells) {
        if (cell[0] < 0 || cell[0] > 7) return false;
        for (int32_t i = 1; i <= cell[0]; ++i)
            if (cell[i] < 0 || static_cast<std::size_t>(cell[i]) >= lights.lights.size()) return false;
    }
    return std::ranges::all_of(lights.lights, [&](const auto& light) {
        const auto& rgb = light.radiance_and_cone_weight;
        return finite(rgb) && finite(light.position_and_inverse_falloff) &&
               finite(light.direction_and_cone_angle) && std::isfinite(light.full_radius[0]) &&
               rgb[0] >= 0.f && rgb[1] >= 0.f && rgb[2] >= 0.f && rgb[3] >= 0.f && rgb[3] <= 1.f &&
               light.position_and_inverse_falloff[3] >= 0.f && light.full_radius[0] >= 0.f &&
               (rgb[3] == 0.f || light.direction_and_cone_angle[3] > 0.f);
    });
}

} // namespace native_scene
