#pragma once

#include "park_probe_surface.h"

#include <cstdint>
#include <optional>

namespace native_sky_source {

// ACNH 3.0.3 builds the Common layout at main+0x152a2ec. Its case-D packer
// (main+0x152d700) copies these values from the evaluated outdoor scene.
template<class Reader>
inline std::optional<native_scene::ParkProbeSurfaceState> read_park_probe_surface(uint64_t scene, const Reader& read) {
    struct LightingFields {
        float radiance_gain, directional_shadow_weight, atlas_color_weight;
        float other_common_control;
        float ambient_occlusion_weight;
    };
    static_assert(sizeof(LightingFields) == 20);
    static_assert(sizeof(native_scene::ParkProbeLightGrid) == 60);

    native_scene::ParkProbeSurfaceState state{};
    LightingFields lighting{};
    if (!scene || !read(&state.light_grid, scene + 0x324, sizeof(state.light_grid)) ||
        !read(&lighting, scene + 0x378, sizeof(lighting)) ||
        !read(&state.grass_edge_blend, scene + 0x39c, sizeof(state.grass_edge_blend)) ||
        !read(&state.material_response, scene + 0x49c, sizeof(state.material_response)) ||
        !read(state.material_response_controls.data(), scene + 0x4b0, sizeof(state.material_response_controls)) ||
        !read(&state.environment_override, scene + 0x594, sizeof(state.environment_override)) ||
        !read(state.ground_projection.data(), scene + 0x59c, sizeof(state.ground_projection)))
        return std::nullopt;

    state.radiance_gain = lighting.radiance_gain;
    state.directional_shadow_weight = lighting.directional_shadow_weight;
    state.atlas_color_weight = lighting.atlas_color_weight;
    state.ambient_occlusion_weight = lighting.ambient_occlusion_weight;
    return native_scene::valid_park_probe_surface(state) ? std::optional{state} : std::nullopt;
}

// The case-D Common packer copies the ground color at main+0x1531624 into Common[73].
// Wearable vertex variants consume RGB, leaving the fourth source lane out of the wire payload.
template<class Reader>
inline std::optional<native_scene::ParkGroundLight> read_park_ground_light(uint64_t scene, const Reader& read) {
    native_scene::ParkGroundLight state{};
    if (!scene || !read(state.color.data(), scene + 0x6a4, sizeof(state.color)) ||
        !native_scene::valid_park_ground_light(state))
        return std::nullopt;
    return state;
}

// The case-D packer copies these evaluated fields to Common[87].xz and Common[66].yz.
template<class Reader>
inline std::optional<native_scene::ParkShadowZone> read_park_shadow_zone(uint64_t scene, const Reader& read) {
    native_scene::ParkShadowZone zone{};
    if (!scene || !read(&zone.center_xz[0], scene + 0x754, sizeof(float)) ||
        !read(&zone.center_xz[1], scene + 0x75c, sizeof(float)) ||
        !read(&zone.radius, scene + 0x640, sizeof(float)) || !read(&zone.fade, scene + 0x644, sizeof(float)) ||
        !native_scene::valid_park_shadow_zone(zone))
        return std::nullopt;
    return zone;
}

// The same Common packer supplies the facade inputs at rows 10, 17, 65, 72, 75, 76 and 77.
template<class Reader>
inline std::optional<native_scene::ParkFacadeControls> read_park_facade_controls(uint64_t scene, const Reader& read) {
    native_scene::ParkFacadeControls state{};
    if (!scene || !read(&state.direct_compensation, scene + 0x370, sizeof(state.direct_compensation)) ||
        !read(&state.feature_albedo, scene + 0x62c, sizeof(state.feature_albedo)) ||
        !read(state.edge_color.data(), scene + 0x694, sizeof(state.edge_color)) ||
        !read(state.edge_direction.data(), scene + 0x318, sizeof(state.edge_direction)) ||
        !read(state.edge_view_axis.data(), scene + 0x6bc, sizeof(state.edge_view_axis)) ||
        !read(state.edge_curve.data(), scene + 0x6c8, sizeof(state.edge_curve)) ||
        !read(&state.edge_grazing, scene + 0x6d8, sizeof(state.edge_grazing)))
        return std::nullopt;

    return native_scene::valid_park_facade_controls(state) ? std::optional{state} : std::nullopt;
}

}  // namespace native_sky_source
