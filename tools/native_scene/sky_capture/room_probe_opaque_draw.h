#pragma once

#include <array>
#include <cstddef>

namespace native_scene {

using RoomProbeOpaqueRow = std::array<float, 4>;

struct alignas(16) RoomProbeOpaqueDraw {
    std::array<RoomProbeOpaqueRow, 4> clip_from_world;
    std::array<float, 12> world_from_model;
    RoomProbeOpaqueRow probe_eye;
};

struct alignas(16) RoomProbeOpaqueLighting {
    RoomProbeOpaqueRow hemi_upper;  // Env[1].rgb, evaluated upper light color times power.
    RoomProbeOpaqueRow hemi_lower;  // Env[2].rgb, evaluated lower light color times power.
    RoomProbeOpaqueRow direct_radiance;  // Env[5].rgb, evaluated direct light color times power.
    RoomProbeOpaqueRow light_travel;  // Env[23].xyz after evaluating the directional light.
    RoomProbeOpaqueRow probe_controls;  // Common[16].w, [18].x, [17].z, [37].x.
    RoomProbeOpaqueRow diffuse_controls;  // Common[39].
    RoomProbeOpaqueRow response_controls;  // Common[65].x and [18].z.
    RoomProbeOpaqueRow atlas_rotation;  // Common[46].xyz.
};

struct alignas(16) RoomProbeOpaqueDrawMaterial {
    RoomProbeOpaqueRow material_response;  // Mat[7].w, [25].z, [23].w, [25].x.
    RoomProbeOpaqueRow fill_color;  // Mat[27].
    RoomProbeOpaqueRow fill_and_alpha;  // Mat[28].x, [29].x.
};

// Gate the reduced static cube profiles on the evaluated neutral passes. The
// producer supplies these conditions from the owning room and cube generation.
struct RoomProbeOpaquePassState {
    bool screen_ao_white, projector_disabled, shadow_comparison_always, local_light_radiance_zero;
    float depth_fog_strength, distance_scatter_strength, diffuse_direct_compensation;
    float horizon_probe_only, rim_strength;
};

inline bool valid_room_probe_opaque_pass(const RoomProbeOpaquePassState& state) {
    return state.screen_ao_white && state.projector_disabled && state.shadow_comparison_always &&
        state.local_light_radiance_zero && state.depth_fog_strength == 0.f && state.distance_scatter_strength == 0.f &&
        state.diffuse_direct_compensation == 0.f && state.horizon_probe_only == 1.f && state.rim_strength == 0.f;
}

static_assert(sizeof(RoomProbeOpaqueDraw) == 128 && offsetof(RoomProbeOpaqueDraw, probe_eye) == 112);
static_assert(sizeof(RoomProbeOpaqueLighting) == 128 && offsetof(RoomProbeOpaqueLighting, atlas_rotation) == 112);
static_assert(sizeof(RoomProbeOpaqueDrawMaterial) == 48 && offsetof(RoomProbeOpaqueDrawMaterial, fill_and_alpha) == 32);

}  // namespace native_scene
