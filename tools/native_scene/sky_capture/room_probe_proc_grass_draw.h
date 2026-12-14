#pragma once

#include "../room_probe_scene.h"

#include <cstddef>

namespace native_scene {

struct alignas(16) RoomProbeProcGrassUniform {
    std::array<RoomProbeOpaqueRow, 2> projection;
    RoomProbeOpaqueRow season_edge;
    RoomProbeOpaqueLighting lighting;
    RoomProbeProcGrassWind wind;
};

inline std::optional<RoomProbeProcGrassUniform> room_probe_proc_grass_uniform(const RoomProbeSceneEnvironment& environment) {
    if (!valid_room_probe_scene_environment(environment) || !valid_room_probe_proc_grass_pass(environment)) return {};
    const auto& grass = *environment.grass_controls;
    return RoomProbeProcGrassUniform{grass.projection, {grass.season, grass.edge_ratio, 0.f, 0.f},
                                    environment.lighting, *environment.proc_grass_wind};
}

static_assert(sizeof(RoomProbeProcGrassUniform) == 224 && offsetof(RoomProbeProcGrassUniform, wind) == 176);

} // namespace native_scene
