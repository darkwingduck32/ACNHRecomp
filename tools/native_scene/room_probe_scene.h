#pragma once

#include "room_probe.h"
#include "room_probe_visibility.h"
#include "sky_capture/room_probe_opaque_draw.h"
#include "sky_capture/room_probe_proc_grass_wind.h"
#include "sky_capture/room_probe_window_draw.h"

#include <span>

namespace native_scene {

inline constexpr uint32_t room_probe_face_count = 6;
inline constexpr uint32_t max_room_probe_models = 512;
inline constexpr uint32_t max_room_probe_ranges_per_face = 4096;

struct RoomProbeSceneModel {
    std::array<char, 64> archive{}, model{};

    static std::string_view name(const std::array<char, 64>& field) {
        return {field.data(), static_cast<size_t>(std::ranges::find(field, '\0') - field.begin())};
    }

    bool operator==(const RoomProbeSceneModel&) const = default;
};

inline bool valid_room_probe_name(const std::array<char, 64>& field) {
    const auto name = RoomProbeSceneModel::name(field);
    return !name.empty() && name.size() < field.size() &&
        std::ranges::all_of(name, [](char c) {
            return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
        }) && std::ranges::all_of(std::span(field).subspan(name.size()), [](char c) { return c == '\0'; });
}

struct RoomProbeSceneRange {
    uint32_t model;
    uint16_t shape, lod, first_submesh, submesh_count;
    std::array<float, 12> world_from_model;
    enum class Selection : uint32_t { authored, volume } selection{};

    // A zero count addresses the whole authored LOD.
    bool operator==(const RoomProbeSceneRange&) const = default;
};

enum RoomProbePassFlags : uint32_t {
    room_probe_white_ao = 1u << 0,
    room_probe_projector_disabled = 1u << 1,
    room_probe_depth_always = 1u << 2,
    room_probe_local_lights_dark = 1u << 3,
    room_probe_black_ground = 1u << 4,
    room_probe_complete_face = 1u << 5,
    // A proved opaque black background behind all depth-writing geometry on this face.
    room_probe_opaque_black_background = 1u << 8,
    // The active actor and material match the original greenhouse black shell.
    room_probe_evaluated_black_background = 1u << 10,
};
inline constexpr uint32_t room_probe_neutral_pass = room_probe_white_ao | room_probe_projector_disabled |
    room_probe_depth_always | room_probe_local_lights_dark;
inline constexpr uint32_t room_probe_known_pass_flags = room_probe_neutral_pass |
    room_probe_black_ground | room_probe_complete_face | room_probe_opaque_black_background |
    room_probe_evaluated_black_background;

struct RoomProbeGrassControls {
    std::array<RoomProbeOpaqueRow, 2> projection;
    float season, edge_ratio;

    bool operator==(const RoomProbeGrassControls&) const = default;
};

inline bool valid_room_probe_grass_controls(const RoomProbeGrassControls& controls) {
    return finite_room_probe_values(controls.projection[0]) && finite_room_probe_values(controls.projection[1]) &&
        controls.season >= 0.f && controls.season <= 1.f && controls.edge_ratio >= 0.f && controls.edge_ratio <= 1.f;
}

struct RoomProbeSceneEnvironment {
    RoomProbeOpaqueLighting lighting{};
    float depth_fog{}, distance_scatter{}, direct_compensation{}, horizon_probe_only{}, rim_strength{};
    uint32_t flags{};
    std::optional<RoomProbeWindowControls> window_lighting;
    std::optional<RoomProbeGrassControls> grass_controls;
    std::optional<RoomProbeProcGrassWind> proc_grass_wind;
};

inline bool valid_room_probe_scene_windows(const RoomProbeSceneEnvironment& environment) {
    return environment.window_lighting && valid_room_probe_window_controls(*environment.window_lighting) &&
        environment.depth_fog == 0.f && environment.distance_scatter == 0.f;
}

inline RoomProbeOpaquePassState room_probe_opaque_pass(const RoomProbeSceneEnvironment& environment) {
    return {bool(environment.flags & room_probe_white_ao), bool(environment.flags & room_probe_projector_disabled),
        bool(environment.flags & room_probe_depth_always), bool(environment.flags & room_probe_local_lights_dark),
        environment.depth_fog, environment.distance_scatter, environment.direct_compensation,
        environment.horizon_probe_only, environment.rim_strength};
}

inline bool valid_room_probe_grass_pass(const RoomProbeSceneEnvironment& environment) {
    // The grass cube shader specializes neutral ground and shadows, atlas rotation and output exposure.
    return (environment.flags & room_probe_black_ground) != 0 &&
        valid_room_probe_opaque_pass(room_probe_opaque_pass(environment)) &&
        environment.lighting.atlas_rotation[2] == 0.f && environment.lighting.probe_controls[2] == 1.f;
}

inline bool valid_room_probe_proc_grass_pass(const RoomProbeSceneEnvironment& environment) {
    return environment.grass_controls && environment.proc_grass_wind &&
        valid_room_probe_proc_grass_wind(*environment.proc_grass_wind) && valid_room_probe_grass_pass(environment);
}

struct RoomProbeSceneFace {
    std::array<RoomProbeOpaqueRow, 4> clip_from_world{};
    RoomProbeSceneEnvironment environment{};
    std::vector<RoomProbeSceneRange> ranges;
    std::optional<RoomProbeVolume> culling;
};

// Each snapshot owns all six evaluated faces for one scene revision. Ranges
// address original resource submeshes, with the geometry loaded by the renderer.
struct RoomProbeScene {
    uint64_t room_identity{}, revision{};
    std::array<float, 3> eye{};
    std::vector<RoomProbeSceneModel> models;
    std::array<RoomProbeSceneFace, room_probe_face_count> faces{};
    ParkProbeIlluminance illuminance{};
};

// Set the coverage bit only after enumerating every cube-visible writer family for the face.
// A complete list of draws within one supported subset is insufficient.
inline bool room_probe_scene_complete(const RoomProbeScene& scene) {
    return std::ranges::all_of(scene.faces, [](const auto& face) {
        return (face.environment.flags & room_probe_complete_face) != 0;
    });
}

inline bool valid_room_probe_scene_environment(const RoomProbeSceneEnvironment& environment) {
    const auto& light = environment.lighting;
    return !(environment.flags & ~room_probe_known_pass_flags) &&
        (!environment.window_lighting || valid_room_probe_scene_windows(environment)) &&
        (!environment.grass_controls || valid_room_probe_grass_controls(*environment.grass_controls)) &&
        (!environment.proc_grass_wind ||
            (environment.grass_controls && valid_room_probe_proc_grass_wind(*environment.proc_grass_wind))) &&
        finite_room_probe_values(light.hemi_upper) && finite_room_probe_values(light.hemi_lower) &&
        finite_room_probe_values(light.direct_radiance) && finite_room_probe_values(light.light_travel) &&
        finite_room_probe_values(light.probe_controls) && finite_room_probe_values(light.diffuse_controls) &&
        finite_room_probe_values(light.response_controls) && finite_room_probe_values(light.atlas_rotation) &&
        finite_room_probe_values(std::array{environment.depth_fog, environment.distance_scatter,
            environment.direct_compensation, environment.horizon_probe_only, environment.rim_strength});
}

inline bool valid_room_probe_scene(const RoomProbeScene& scene) {
    if (!scene.room_identity || !scene.revision || !finite_room_probe_values(scene.eye) || scene.models.empty() ||
        scene.models.size() > max_room_probe_models || !valid_park_probe_illuminance(scene.illuminance) ||
        std::ranges::all_of(scene.faces, [](const auto& face) { return face.ranges.empty(); })) return false;
    for (const auto& model : scene.models)
        if (!valid_room_probe_name(model.archive) || !valid_room_probe_name(model.model)) return false;
    for (const auto& face : scene.faces) {
        if (face.ranges.size() > max_room_probe_ranges_per_face || !valid_room_probe_scene_environment(face.environment) ||
            (face.culling && !valid_probe_volume(*face.culling)) ||
            !std::ranges::all_of(face.clip_from_world, [](const auto& row) { return finite_room_probe_values(row); }))
            return false;
        for (const auto& range : face.ranges) {
            using Selection = RoomProbeSceneRange::Selection;
            if (range.model >= scene.models.size() || (!range.submesh_count && range.first_submesh) ||
                uint32_t(range.first_submesh) + range.submesh_count > UINT16_MAX + 1u ||
                (range.selection != Selection::authored && range.selection != Selection::volume) ||
                (range.selection == Selection::volume && (!face.culling || range.first_submesh || range.submesh_count)) ||
                !finite_room_probe_values(range.world_from_model)) return false;
        }
    }
    return true;
}

static_assert(sizeof(RoomProbeSceneModel) == 128);
static_assert(sizeof(RoomProbeSceneRange) == 64);
static_assert(sizeof(RoomProbeGrassControls) == 40);

} // namespace native_scene
