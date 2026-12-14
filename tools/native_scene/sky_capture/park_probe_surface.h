#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>

namespace native_scene {

struct ParkProbeLightGrid {
    std::array<float, 3> minimum, maximum, anchor, cell_size;
    std::array<uint32_t, 3> cell_count;

    bool operator==(const ParkProbeLightGrid&) const = default;
};

struct ParkProbeSurfaceState {
    using Row = std::array<float, 4>;

    ParkProbeLightGrid light_grid;
    std::array<Row, 2> ground_projection;
    float radiance_gain;
    float directional_shadow_weight;
    float atlas_color_weight;
    float ambient_occlusion_weight;
    float grass_edge_blend;
    float material_response;
    Row material_response_controls;
    float environment_override;

    bool operator==(const ParkProbeSurfaceState&) const = default;
};
static_assert(sizeof(ParkProbeSurfaceState) == 136);

// Authored outdoor directional shadow region in world XZ.
struct ParkShadowZone {
    std::array<float, 2> center_xz;
    float radius, fade;

    bool operator==(const ParkShadowZone&) const = default;
};
static_assert(sizeof(ParkShadowZone) == 16);

inline bool valid_park_shadow_zone(const ParkShadowZone& zone) {
    return std::isfinite(zone.center_xz[0]) && std::isfinite(zone.center_xz[1]) &&
           std::isfinite(zone.radius) && zone.radius >= 0.f && std::isfinite(zone.fade) && zone.fade >= 0.f;
}

struct ParkGroundLight {
    std::array<float, 3> color;

    bool operator==(const ParkGroundLight&) const = default;
};
static_assert(sizeof(ParkGroundLight) == 12);

inline bool valid_park_ground_light(const ParkGroundLight& state) {
    return std::ranges::all_of(state.color, [](float value) { return std::isfinite(value) && value >= 0.f; });
}

struct ParkFacadeControls {
    float direct_compensation;
    float feature_albedo;
    ParkProbeSurfaceState::Row edge_color;
    std::array<float, 3> edge_direction;
    std::array<float, 3> edge_view_axis;
    ParkProbeSurfaceState::Row edge_curve;
    float edge_grazing;

    bool operator==(const ParkFacadeControls&) const = default;
};
static_assert(sizeof(ParkFacadeControls) == 68);

inline bool valid_park_facade_controls(const ParkFacadeControls& state) {
    const auto finite = [](const auto& values) {
        return std::ranges::all_of(values, [](float value) { return std::isfinite(value); });
    };
    return finite(std::array{state.direct_compensation, state.feature_albedo, state.edge_grazing}) &&
           finite(state.edge_color) && finite(state.edge_direction) && finite(state.edge_view_axis) &&
           finite(state.edge_curve);
}

inline bool valid_park_probe_surface(const ParkProbeSurfaceState& state) {
    const auto finite = [](const auto& values) {
        return std::ranges::all_of(values, [](float value) { return std::isfinite(value); });
    };
    const auto& grid = state.light_grid;
    if (!finite(grid.minimum) || !finite(grid.maximum) || !finite(grid.anchor) || !finite(grid.cell_size) ||
        !finite(state.ground_projection[0]) || !finite(state.ground_projection[1]) ||
        !finite(state.material_response_controls) ||
        !finite(std::array{state.radiance_gain, state.directional_shadow_weight, state.atlas_color_weight,
                           state.ambient_occlusion_weight, state.material_response}) ||
        !(state.grass_edge_blend >= 0.f && state.grass_edge_blend <= 1.f) ||
        !(state.environment_override >= 0.f && state.environment_override <= 1.f))
        return false;
    for (std::size_t axis = 0; axis < grid.minimum.size(); ++axis) {
        if (grid.minimum[axis] > grid.maximum[axis] || grid.cell_size[axis] <= 0.f ||
            !grid.cell_count[axis] || grid.cell_count[axis] > 0xffff)
            return false;
    }
    return true;
}

// Merge the evaluated fields into Park_UBER Common while preserving the lanes
// provided by the sky, terrain deformation and other scene owners.
inline bool write_park_probe_surface_common(const ParkProbeSurfaceState& state,
                                            std::span<ParkProbeSurfaceState::Row> common) {
    if (common.size() < 58 || !valid_park_probe_surface(state))
        return false;
    const auto& grid = state.light_grid;
    std::ranges::copy(grid.minimum, common[11].begin());
    std::ranges::copy(grid.maximum, common[12].begin());
    std::ranges::copy(grid.anchor, common[13].begin());
    std::ranges::copy(grid.cell_size, common[14].begin());
    common[15] = {std::bit_cast<float>(grid.cell_count[0]), std::bit_cast<float>(grid.cell_count[1]),
                  std::bit_cast<float>(grid.cell_count[2]), std::bit_cast<float>(grid.cell_count[2])};
    common[17][2] = state.radiance_gain;
    common[17][3] = state.directional_shadow_weight;
    common[18][0] = state.atlas_color_weight;
    common[18][2] = state.ambient_occlusion_weight;
    common[20][0] = state.grass_edge_blend;
    common[37][0] = state.material_response;
    common[39] = state.material_response_controls;
    common[55][0] = state.environment_override;
    common[56] = state.ground_projection[0];
    common[57] = state.ground_projection[1];
    return true;
}

}  // namespace native_scene
