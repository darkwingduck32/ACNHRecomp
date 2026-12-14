#pragma once

#include "room_probe_opaque_asset.h"
#include "room_probe_opaque_draw.h"

namespace native_scene {

struct alignas(16) RoomProbeWallFoliageMaterial {
    RoomProbeOpaqueDrawMaterial opaque;
    RoomProbeOpaqueRow cutout;  // Mat[12].z, Mat[12].w, Mat[8].x, Mat[11].y.
};

inline RoomProbeWallFoliageMaterial room_probe_wall_foliage_material(const RoomProbeOpaqueMaterial& material) {
    return {{
        {material.fresnel_offset, material.ibl_albedo_brightness, material.environment_intensity,
         material.inside_ao_multiply_intensity},
        material.game_fill_color,
        {material.game_fill_ratio, material.zprepass_alpha[0], 0.f, 0.f},
    }, {material.force_alpha, material.alpha_cutoff, material.metalness, material.skin_up}};
}

struct RoomProbeWallFoliagePassState {
    RoomProbeOpaquePassState opaque;
    bool vertex_ground_black;
};

inline bool valid_room_probe_wall_foliage_pass(const RoomProbeWallFoliagePassState& state) {
    return state.vertex_ground_black && valid_room_probe_opaque_pass(state.opaque);
}

static_assert(sizeof(RoomProbeWallFoliageMaterial) == 64 && offsetof(RoomProbeWallFoliageMaterial, cutout) == 48);

}  // namespace native_scene
