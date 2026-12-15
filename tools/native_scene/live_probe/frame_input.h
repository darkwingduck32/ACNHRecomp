#pragma once

#include "live_render.h"
#include "../house_capture/entrance_environment.h"
#include "../indoor_lighting.h"
#include "../indoor_surface_environment.h"
#include "../outdoor_lighting.h"
#include "../room_probe.h"
#include "../room_probe_scene.h"
#include "../home_room_probe_scene.h"
#include "../room_shade_projection.h"
#include "../indoor_local_lights.h"
#include "../ocean_waves.h"
#include "../terrain_material/field_grass_wind.h"
#include "../room_shadow_camera.h"
#include "../scene_tone.h"
#include "../sky_capture/park_sky_atmosphere.h"
#include "../sky_capture/park_clouds.h"
#include "../sky_capture/park_probe_sky.h"
#include "../sky_capture/park_probe_surface.h"
#include "../sky_capture/vr_moon.h"
#include "../snapshot.h"
#include "../surface_emission_motion.h"
#include "../particle_material_motion.h"

#include <algorithm>
#include <cmath>

namespace native_scene {

struct RenderMenuPreview {
    std::array<float, 16> camera{};
    std::vector<Instance> instances;
    std::vector<BoneMatrix> palette;
};

struct RenderFrameInput {
    uint64_t id{};
    std::array<float, 16> camera;
    std::vector<Instance> instances;
    std::optional<DrumParameters> deformation;
    std::vector<BoneMatrix> bone_palette;
    std::optional<GrassParameters> grass;
    std::vector<Sprite> sprites;
    std::optional<GrassEdgeParameters> grass_edge;
    std::optional<OutdoorLighting> lighting;
    std::vector<SurfaceEmissionMotion> surface_emission_motion;
    std::optional<HouseEntranceEnvironment> entrance;
    std::optional<ParkSkyAtmosphere> park_sky;
    std::optional<ParkCloudState> park_clouds;
    std::optional<SceneTone> scene_tone{};
    std::optional<VrMoonState> moon{};
    std::optional<ParkProbeSkyState> park_probe_sky{};
    std::optional<ParkProbeSurfaceState> park_probe_surface{};
    std::optional<ParkFacadeControls> park_facade_controls{};
    std::vector<ParticleMaterialMotion> particle_material_motion;
    std::optional<IndoorLighting> indoor_lighting{};
    std::optional<IndoorSurfaceEnvironment> indoor_surface{};
    std::optional<RoomProbeFrame> room_probe{};
    std::optional<RoomShadeProjection> room_shade{};
    std::optional<RoomShadowCamera> room_shadow_camera{};
    std::optional<HomeRoomProbeScene> home_room_probe{};
    std::optional<ParkGroundLight> park_ground_light{};
    std::optional<ParkShadowZone> park_shadow_zone{};
    std::optional<RoomProbeScene> greenhouse_probe{};
    std::optional<std::array<float, 4>> waterfall_flow{};
    std::optional<IndoorLocalLights> indoor_local_lights{};
    std::optional<OceanWaves> ocean_waves{};
    std::optional<PlantWindFrame> plant_wind{};
    std::optional<FieldGrassWind> field_grass_wind{};
    std::optional<CameraFilter> camera_filter{};
    // The presentation ID can advance while the last world state is retained.
    uint64_t world_id{};
    std::optional<RenderMenuPreview> menu_preview;
};

template<size_t N>
bool finite_frame_values(const std::array<float, N>& values) {
    return std::ranges::all_of(values, [](float value) { return std::isfinite(value); });
}

struct MeshUse {
    uint32_t joints;
    bool grass;
    bool foliage;
    uint32_t surface_emission_shape = UINT32_MAX;
    float aquarium_back_reflectance{};
    bool particle_material_motion{};
    uint32_t animated_texture_shape = UINT32_MAX;
    bool animated_texture_unbound{};
    FurnishingUvMotion furnishing_uv{FurnishingUvMotion::none};
    uint32_t furnishing_shape = UINT32_MAX;
    bool park_tint{};  // Reads the instance color as its live TEV tint (field_material_tint.h).
};

inline std::vector<MeshUse> mesh_uses(std::span<const Mesh> meshes) {
    std::vector<MeshUse> result;
    result.reserve(meshes.size());
    for (const auto& mesh : meshes)
        result.push_back({mesh.joint_count, mesh.grass.has_value(), mesh.foliage.has_value(),
                          surface_emission_shape(mesh), mesh.aquarium_back_reflectance,
                          mesh.underwater_particle_ceiling.has_value() || mesh.underwater_ring.has_value() ||
                              (mesh.soft_depth && mesh.soft_depth->particle_surface.has_value()),
                          mesh.animated_texture_shape, mesh.animated_texture_unbound, mesh.furnishing_uv,
                          mesh.furnishing_shape, mesh.park_surface && mesh.park_surface->tint.has_value()});
    return result;
}

inline bool copy_frame_data(RenderFrameInput& frame, const float* camera, const NativeSceneLiveInstance* inputs,
                            uint32_t count, std::span<const MeshUse> meshes, const NativeSceneLiveFrameInput* parameters,
                            const float* foliage_v = nullptr) {
    static_assert(static_cast<float>(NATIVE_SCENE_LIVE_NO_FOLIAGE) == no_foliage);
    const auto* deformation = parameters ? parameters->drum : nullptr;
    const auto* pose = parameters ? parameters->pose : nullptr;
    const auto* grass = parameters ? parameters->grass : nullptr;
    std::copy_n(camera, frame.camera.size(), frame.camera.begin());
    if (!finite_frame_values(frame.camera))
        return false;
    frame.deformation.reset();
    if (deformation) {
        auto& [wave, drum] = frame.deformation.emplace();
        std::copy_n(deformation->wave, wave.size(), wave.begin());
        std::copy_n(deformation->drum, drum.size(), drum.begin());
        if (!finite_frame_values(wave) || !finite_frame_values(drum) || drum[3] <= 0 || (drum[2] != 0 && drum[0] == 0))
            return false;
    }
    frame.bone_palette.clear();
    if (pose) {
        if ((count && !pose->palette_offsets) || (pose->bone_count && !pose->bones) ||
            pose->bone_count > max_bone_matrices ||
            (pose->bone_count && !std::ranges::any_of(meshes, [](const MeshUse& mesh) { return mesh.joints != 0; })))
            return false;
        frame.bone_palette.reserve(pose->bone_count);
        for (uint32_t i = 0; i < pose->bone_count; ++i) {
            BoneMatrix& matrix = frame.bone_palette.emplace_back();
            std::copy_n(pose->bones[i].model, matrix.size(), matrix.begin());
            if (!finite_frame_values(matrix)) return false;
        }
    }
    frame.grass.reset();
    if (grass) {
        if (!std::ranges::any_of(meshes, [](const MeshUse& mesh) { return mesh.grass; })) return false;
        auto& data = frame.grass.emplace();
        std::ranges::copy(grass->project_u, data.project_u.begin());
        std::ranges::copy(grass->project_v, data.project_v.begin());
        std::ranges::copy(grass->uv0, data.uv0.begin());
        std::ranges::copy(grass->uv1, data.uv1.begin());
        data.season = grass->season;
        if (!finite_frame_values(data.project_u) || !finite_frame_values(data.project_v) || !finite_frame_values(data.uv0) || !finite_frame_values(data.uv1) ||
            !(data.season >= 0 && data.season <= 1)) return false;
    }
    frame.instances.clear();
    frame.instances.reserve(count);
    for (uint32_t i = 0; i < count; ++i) {
        const auto& input = inputs[i];
        Instance instance;
        instance.mesh = input.mesh;
        std::copy_n(input.rgba, instance.rgba.size(), instance.rgba.begin());
        std::copy_n(input.model, instance.model.size(), instance.model.begin());
        if (pose) instance.palette_offset = pose->palette_offsets[i];
        if (foliage_v) instance.foliage_v = foliage_v[i];
        if (instance.mesh >= meshes.size() || !finite_frame_values(instance.rgba) || !finite_frame_values(instance.model) ||
            !valid_palette_offset(instance.palette_offset, meshes[instance.mesh].joints, frame.bone_palette.size()) ||
            !valid_foliage_ordinate(instance.foliage_v, meshes[instance.mesh].foliage) ||
            (meshes[instance.mesh].grass && !frame.grass))
            return false;
        frame.instances.push_back(instance);
    }
    return true;
}

inline bool copy_sprites(std::vector<Sprite>& overlay, const NativeSceneLiveSprite* sprites,
                         uint32_t sprite_count, std::size_t texture_count) {
    overlay.clear();
    overlay.reserve(sprite_count);
    for (uint32_t i = 0; i < sprite_count; ++i) {
        const auto& src = sprites[i];
        Sprite sprite{src.texture};
        std::ranges::copy(src.rect, sprite.rect.begin());
        std::ranges::copy(src.uv, sprite.uv.begin());
        std::ranges::copy(src.rgba, sprite.rgba.begin());
        if (!valid_sprite(sprite, texture_count)) return false;
        overlay.push_back(sprite);
    }
    return true;
}

}  // namespace native_scene
