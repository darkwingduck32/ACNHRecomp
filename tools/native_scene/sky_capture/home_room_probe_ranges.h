#pragma once

#include "../home_room_probe_scene.h"

namespace native_scene {

struct HomeRoomProbeIndexRange {
    uint32_t handle, first_index, index_count;
    std::array<float, 12> world_from_model;
};

struct HomeRoomProbeRange {
    HomeRoomProbeIndexRange geometry;
    HomeRoomProbeRow base_uv, ao_uv, uv_translation;
    std::vector<std::array<float, 12>> skin_palette;
    HomeRoomProbeRow environment_controls{};
};

}  // namespace native_scene
