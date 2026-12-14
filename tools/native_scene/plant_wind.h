#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <ranges>
#include <string_view>
#include <vector>

namespace native_scene {

inline bool field_plant(std::string_view model) {
    return model.starts_with("PltFlw") || model.starts_with("PltWeed");
}

struct PlantWindEnvironment {
    float weather, time, weight;
    std::array<float, 2> phase_xz;
};

struct PlantWindPlacement {
    std::array<float, 12> affine;
    float weight;
};

inline constexpr uint32_t max_plant_wind_placements = 1000;

struct PlantWindFrame {
    PlantWindEnvironment environment;
    std::vector<PlantWindPlacement> placements;

    float weight_for(const std::array<float, 12>& affine) const {
        const auto item = std::ranges::lower_bound(placements, affine, {}, &PlantWindPlacement::affine);
        return item != placements.end() && item->affine == affine ? item->weight : 0.f;
    }
};

inline bool valid_plant_wind_environment(const PlantWindEnvironment& wind) {
    return std::isfinite(wind.weather) && std::isfinite(wind.time) && std::isfinite(wind.weight) &&
           std::isfinite(wind.phase_xz[0]) && std::isfinite(wind.phase_xz[1]);
}

inline bool valid_plant_wind_placement(const PlantWindPlacement& placement) {
    return std::isfinite(placement.weight) && std::ranges::all_of(placement.affine,
        [](float component) { return std::isfinite(component); });
}

inline bool valid_plant_wind(const PlantWindFrame& wind) {
    return valid_plant_wind_environment(wind.environment) && !wind.placements.empty() &&
           wind.placements.size() <= max_plant_wind_placements &&
           std::ranges::all_of(wind.placements, valid_plant_wind_placement) &&
           std::ranges::adjacent_find(wind.placements,
               [](const auto& left, const auto& right) { return !(left.affine < right.affine); }) == wind.placements.end();
}

struct PlantWindMaterial {
    float speed, distance, rotate_x, rotate_z;
};

struct PlantWindMesh {
    PlantWindMaterial material;
    std::vector<std::array<float, 4>> pivot_weight;
};

}  // namespace native_scene
