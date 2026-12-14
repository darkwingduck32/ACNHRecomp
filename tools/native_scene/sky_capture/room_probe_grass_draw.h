#pragma once

#include "../room_probe_scene.h"
#include "../terrain_material/grass_scene.h"

#include <cstddef>

namespace native_scene {

template<class Reader>
std::optional<RoomProbeGrassControls> read_room_probe_grass_controls(uint64_t scene, const Reader& read) {
    const auto source = native_grass::read_projection(scene, read);
    if (!source) return {};
    RoomProbeGrassControls result{.season = source->season};
    std::copy_n(source->rows.begin(), 4, result.projection[0].begin());
    std::copy_n(source->rows.begin() + 4, 4, result.projection[1].begin());
    if (!read(&result.edge_ratio, scene + 0x39c, sizeof(result.edge_ratio)) ||
        !valid_room_probe_grass_controls(result)) return {};
    return result;
}

struct alignas(16) RoomProbeGrassUniform {
    RoomProbeOpaqueRow eye;
    std::array<RoomProbeOpaqueRow, 2> grass_projection;
    RoomProbeOpaqueRow grass_controls, light_rgb, light_travel, hemisphere_top, hemisphere_bottom;
    RoomProbeOpaqueRow probe_eye_gain, feature_targets, reflection_controls;
    // Retain the ParkGrassRoom block size of the shared shader include.
    std::array<RoomProbeOpaqueRow, 11> disabled_inputs{};
};

inline std::optional<RoomProbeGrassUniform> room_probe_grass_uniform(
    const RoomProbePoint& eye, const RoomProbeGrassControls& controls, const RoomProbeSceneEnvironment& environment) {
    if (!finite_room_probe_values(eye) || !valid_room_probe_grass_controls(controls) ||
        !valid_room_probe_scene_environment(environment) ||
        !valid_room_probe_grass_pass(environment)) return {};
    const auto& light = environment.lighting;
    const auto [x, y, z] = eye;
    return RoomProbeGrassUniform{
        {x, y, z, 1.f}, controls.projection,
        {controls.season, controls.edge_ratio, light.probe_controls[1], light.probe_controls[3]},
        light.direct_radiance, light.light_travel, light.hemi_upper, light.hemi_lower,
        {x, y, z, light.probe_controls[0]}, light.diffuse_controls,
        {environment.direct_compensation, light.response_controls[1], light.response_controls[0], 0.f},
    };
}

static_assert(sizeof(RoomProbeGrassUniform) == 352 && offsetof(RoomProbeGrassUniform, disabled_inputs) == 176);

} // namespace native_scene
