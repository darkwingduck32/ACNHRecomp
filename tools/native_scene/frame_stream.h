#pragma once

#include "house_capture/entrance_environment.h"
#include "indoor_lighting.h"
#include "indoor_surface_environment.h"
#include "live_render.h"
#include "outdoor_lighting.h"
#include "room_probe.h"
#include "room_probe_scene.h"
#include "home_room_probe_scene.h"
#include "room_shade_projection.h"
#include "indoor_local_lights.h"
#include "ocean_waves.h"
#include "room_shadow_camera.h"
#include "scene_tone.h"
#include "sky_capture/park_clouds.h"
#include "sky_capture/park_probe_sky.h"
#include "sky_capture/park_probe_surface.h"
#include "sky_capture/vr_moon.h"
#include "sky_capture/park_sky_atmosphere.h"
#include "sky_parameters.h"
#include "surface_emission_motion.h"
#include "particle_material_motion.h"
#include "plant_wind.h"
#include "terrain_material/field_grass_wind.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <istream>
#include <optional>
#include <ostream>
#include <span>
#include <stdexcept>
#include <string_view>
#include <type_traits>
#include <vector>

namespace native_scene {

struct MenuModelPreview {
    std::array<float, 16> camera{};
    std::vector<NativeSceneLiveInstance> instances;
    std::vector<uint32_t> palette_offsets;
    std::vector<NativeSceneLiveBone> bone_palette;
};

// Host-owned scene inputs. This carries no graphics commands or device objects.
struct TypedSceneFrame {
    uint64_t id;
    uint32_t width, height;
    std::array<float, 16> camera;
    std::vector<NativeSceneLiveInstance> instances;
    std::optional<NativeSceneLiveDrum> deformation;
    std::vector<uint32_t> palette_offsets;
    std::vector<NativeSceneLiveBone> bone_palette;
    std::optional<NativeSceneLiveGrass> grass;
    uint64_t published_ns{};
    std::vector<NativeSceneLiveSprite> sprites;
    std::vector<float> foliage_v;
    std::optional<NativeSceneLiveGrassEdge> grass_edge;
    std::optional<OutdoorLighting> lighting;
    std::optional<SkyScatterParameters> sky;
    std::vector<SurfaceEmissionMotion> surface_emission_motion;
    std::optional<HouseEntranceEnvironment> entrance;
    std::optional<ParkSkyAtmosphere> park_sky;
    std::optional<ParkCloudState> park_clouds;
    std::optional<SceneTone> scene_tone{};
    std::optional<VrMoonState> moon{};
    std::optional<ParkProbeSkyState> park_probe_sky{};
    std::optional<ParkProbeSurfaceState> park_probe_surface{};
    std::optional<ParkFacadeControls> park_facade_controls{};
    std::vector<ParticleMaterialMotion> particle_material_motion{};
    std::optional<IndoorLighting> indoor_lighting{};
    std::optional<IndoorSurfaceEnvironment> indoor_surface{};
    std::optional<RoomProbeFrame> room_probe{};
    std::optional<RoomShadeProjection> room_shade{};
    std::optional<RoomShadowCamera> room_shadow_camera{};
    std::optional<HomeRoomProbeScene> home_room_probe{};
    std::optional<ParkGroundLight> park_ground_light{};
    std::optional<ParkShadowZone> park_shadow_zone{};
    std::optional<RoomProbeScene> room_probe_scene{};
    std::optional<std::array<float, 4>> waterfall_flow{};
    std::optional<IndoorLocalLights> indoor_local_lights{};
    std::optional<OceanWaves> ocean_waves{};
    std::optional<PlantWindFrame> plant_wind{};
    std::optional<FieldGrassWind> field_grass_wind{};
    bool hud_only{};
    std::optional<MenuModelPreview> menu_preview{};
};

struct FrameStreamInfo {
    uint32_t width{}, height{};
    uint64_t first{};
    uint32_t count{};
};

namespace frame_stream {

inline bool valid_room_shadow(const TypedSceneFrame& frame) {
    return !frame.room_shadow_camera || (frame.indoor_lighting &&
        valid_room_shadow_camera(*frame.room_shadow_camera, frame.id) &&
        room_shadow_matches_direction(*frame.room_shadow_camera, frame.indoor_lighting->lights.direction));
}

static_assert(std::endian::native == std::endian::little && sizeof(float) == 4);
static_assert(sizeof(NativeSceneLiveInstance) == 68 && sizeof(NativeSceneLiveDrum) == 32 &&
              sizeof(NativeSceneLiveBone) == 48 && sizeof(NativeSceneLiveGrass) == 68 &&
              sizeof(NativeSceneLiveSprite) == 52 && sizeof(NativeSceneLiveGrassEdge) == 20 &&
              sizeof(OutdoorLighting) == 68 && sizeof(SkyScatterParameters) == 32 && sizeof(SurfaceEmissionMotion) == 28);
static_assert(sizeof(HouseEntranceEnvironment) == 128 && sizeof(ParkSkyAtmosphere) == 144 && sizeof(SceneTone) == 8);
static_assert(sizeof(IndoorLighting) == 68);
static_assert(sizeof(IndoorSurfaceEnvironment) == 112);
static_assert(sizeof(RoomProbePlacement) == 52);
static_assert(sizeof(ParkProbeLobe) == 28);
static_assert(sizeof(RoomShadeProjection) == 52);

inline constexpr std::array<char, 4> magic{'N', 'X', 'F', '1'};
inline constexpr uint32_t has_drum = 1, has_grass = 2, has_palette_offsets = 4, has_foliage = 8, has_grass_edge = 16;
inline constexpr uint32_t has_lighting = 32, has_sky = 64, has_surface_emission_motion = 128;
inline constexpr uint32_t has_house_entrance = 256, has_park_sky = 512, has_park_clouds = 1024;
inline constexpr uint32_t has_scene_tone = 2048;
inline constexpr uint32_t has_vr_moon = 4096;
inline constexpr uint32_t has_park_probe_sky = 8192;
inline constexpr uint32_t has_park_probe_surface = 16384;
inline constexpr uint32_t has_park_facade_controls = 32768;
inline constexpr uint32_t has_particle_material_motion = 65536;
inline constexpr uint32_t has_indoor_lighting = 131072;
inline constexpr uint32_t has_indoor_surface = 262144;
inline constexpr uint32_t has_room_probe = 524288;
inline constexpr uint32_t has_room_shade = 1048576;
inline constexpr uint32_t has_room_probe_scene = 1u << 21;
inline constexpr uint32_t has_ocean_waves = 1u << 22;
inline constexpr uint32_t has_room_shadow_camera = 1u << 23;
inline constexpr uint32_t has_room_probe_illuminance = 1u << 24;
inline constexpr uint32_t has_home_room_probe = 1u << 25;
inline constexpr uint32_t has_extended_home_room_probe = 1u << 26;
inline constexpr uint32_t has_home_room_probe_material_state = 1u << 27;
inline constexpr uint32_t has_park_ground_light = 1u << 28;
inline constexpr uint32_t has_park_shadow_zone = 1u << 29;
inline constexpr uint32_t has_waterfall_flow = 1u << 30;
inline constexpr uint32_t has_indoor_local_lights = 1u << 31;
inline constexpr uint32_t instance_count_has_plant_wind = 1u << 31;
inline constexpr uint32_t instance_count_has_field_grass_wind = 1u << 30;
inline constexpr uint32_t max_frames = 10000, max_bones = 65536, max_overlays = 4096;
inline constexpr uint32_t hud_only_bit = 1u << 31;
inline constexpr uint32_t menu_preview_bit = 1u << 30;
inline constexpr uint32_t max_preview_instances = 128, max_preview_bones = 4096;

inline bool valid_menu_preview(const MenuModelPreview& preview) {
    const auto finite = [](float value) { return std::isfinite(value); };
    return !preview.instances.empty() && preview.instances.size() <= max_preview_instances &&
           preview.bone_palette.size() <= max_preview_bones &&
           preview.palette_offsets.size() == preview.instances.size() &&
           std::ranges::all_of(preview.camera, finite) &&
           std::ranges::any_of(preview.camera, [](float value) { return value != 0.f; }) &&
           std::ranges::all_of(preview.instances, [&](const auto& instance) {
               return std::ranges::all_of(instance.model, finite) && std::ranges::all_of(instance.rgba, finite);
           }) &&
           std::ranges::all_of(preview.palette_offsets, [&](uint32_t offset) {
               return offset == UINT32_MAX || offset < preview.bone_palette.size();
           }) &&
           std::ranges::all_of(preview.bone_palette, [&](const auto& bone) {
               return std::ranges::all_of(bone.model, finite);
           });
}

inline bool valid_info(FrameStreamInfo info) {
    return info.width && info.height && info.width <= 4096 && info.height <= 4096 && info.first &&
           info.count && info.count <= max_frames && info.first <= UINT64_MAX - info.count;
}

inline bool valid_digest(std::string_view digest) {
    return digest.size() == 64 && std::ranges::all_of(digest, [](char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
    });
}

inline bool valid_waterfall_flow(const std::array<float, 4>& flow) {
    return std::ranges::all_of(flow, [](float value) { return std::isfinite(value); });
}

inline bool valid_surface_emission_records(std::span<const SurfaceEmissionMotion> records, size_t instances) {
    if (records.size() > max_surface_emission_motion) return false;
    for (size_t i = 0; i < records.size(); ++i) {
        const auto& record = records[i];
        if (record.instance >= instances || !valid_surface_emission_motion(record)) return false;
        if (i) {
            const auto& previous = records[i - 1];
            if (previous.instance > record.instance ||
                (previous.instance == record.instance && previous.shape >= record.shape)) return false;
        }
    }
    return true;
}

template<class T> void put(std::ostream& sink, const T& value) {
    static_assert(std::is_trivially_copyable_v<T>);
    if (!sink.write(reinterpret_cast<const char*>(&value), sizeof(T)))
        throw std::runtime_error("could not write typed scene stream");
}

template<class T> void put_many(std::ostream& sink, std::span<const T> values) {
    static_assert(std::is_trivially_copyable_v<T>);
    if (!values.empty() && !sink.write(reinterpret_cast<const char*>(values.data()), values.size_bytes()))
        throw std::runtime_error("could not write typed scene stream array");
}

template<class T> T take(std::istream& source) {
    static_assert(std::is_trivially_copyable_v<T>);
    T value{};
    if (!source.read(reinterpret_cast<char*>(&value), sizeof(T)))
        throw std::runtime_error("truncated typed scene stream");
    return value;
}

template<class T> void take_many(std::istream& source, std::vector<T>& values, uint32_t count) {
    static_assert(std::is_trivially_copyable_v<T>);
    values.resize(count);
    if (count && !source.read(reinterpret_cast<char*>(values.data()), size_t(count) * sizeof(T)))
        throw std::runtime_error("truncated typed scene stream array");
}

inline constexpr uint32_t room_probe_wire_window_lighting = 1u << 6;
inline constexpr uint32_t room_probe_wire_grass_controls = 1u << 7;
inline constexpr uint32_t room_probe_wire_proc_grass_wind = 1u << 9;
inline constexpr uint32_t room_probe_wire_face_extensions = room_probe_wire_window_lighting |
    room_probe_wire_grass_controls | room_probe_wire_proc_grass_wind;
static_assert((room_probe_wire_face_extensions & room_probe_known_pass_flags) == 0);

inline void put_room_probe_scene(std::ostream& sink, const RoomProbeScene& scene) {
    put(sink, scene.room_identity);
    put(sink, scene.revision);
    put(sink, scene.eye);
    put(sink, static_cast<uint32_t>(scene.models.size()));
    put_many(sink, std::span(scene.models));
    for (const auto& face : scene.faces) {
        const auto& env = face.environment;
        put(sink, face.clip_from_world);
        put(sink, env.lighting);
        put(sink, std::array{env.depth_fog, env.distance_scatter, env.direct_compensation, env.horizon_probe_only, env.rim_strength});
        put(sink, env.flags | (env.window_lighting ? room_probe_wire_window_lighting : 0u) |
            (env.grass_controls ? room_probe_wire_grass_controls : 0u) |
            (env.proc_grass_wind ? room_probe_wire_proc_grass_wind : 0u));
        if (const auto& window = env.window_lighting)
            put(sink, std::array{window->gradient_u, window->gradient_blend, window->exposure});
        if (const auto& grass = env.grass_controls) {
            put(sink, grass->projection);
            put(sink, std::array{grass->season, grass->edge_ratio});
        }
        if (const auto& wind = env.proc_grass_wind) put(sink, *wind);
        put(sink, static_cast<uint32_t>(face.culling.has_value()));
        if (const auto& volume = face.culling) {
            put(sink, volume->plane_count);
            put_many(sink, std::span(volume->planes).first(volume->plane_count));
            put(sink, static_cast<uint32_t>(volume->bounds.has_value()));
            if (volume->bounds) put(sink, *volume->bounds);
        }
        put(sink, static_cast<uint32_t>(face.ranges.size()));
        put_many(sink, std::span(face.ranges));
    }
}

inline RoomProbeScene take_room_probe_scene(std::istream& source) {
    RoomProbeScene scene;
    scene.room_identity = take<uint64_t>(source);
    scene.revision = take<uint64_t>(source);
    scene.eye = take<decltype(scene.eye)>(source);
    const auto models = take<uint32_t>(source);
    if (!models || models > max_room_probe_models)
        throw std::invalid_argument("invalid room probe scene model count");
    take_many(source, scene.models, models);
    for (auto& face : scene.faces) {
        face.clip_from_world = take<decltype(face.clip_from_world)>(source);
        auto& env = face.environment;
        env.lighting = take<RoomProbeOpaqueLighting>(source);
        const auto controls = take<std::array<float, 5>>(source);
        env.depth_fog = controls[0];
        env.distance_scatter = controls[1];
        env.direct_compensation = controls[2];
        env.horizon_probe_only = controls[3];
        env.rim_strength = controls[4];
        const auto flags = take<uint32_t>(source);
        env.flags = flags & ~room_probe_wire_face_extensions;
        if (flags & room_probe_wire_window_lighting) {
            const auto window = take<std::array<float, 3>>(source);
            env.window_lighting = RoomProbeWindowControls{window[0], window[1], window[2]};
        }
        if (flags & room_probe_wire_grass_controls) {
            const auto projection = take<std::array<RoomProbeOpaqueRow, 2>>(source);
            const auto grass = take<std::array<float, 2>>(source);
            env.grass_controls = RoomProbeGrassControls{projection, grass[0], grass[1]};
        }
        if (flags & room_probe_wire_proc_grass_wind)
            env.proc_grass_wind = take<RoomProbeProcGrassWind>(source);
        const auto has_volume = take<uint32_t>(source);
        if (has_volume > 1) throw std::invalid_argument("invalid room probe visibility volume indicator");
        if (has_volume) {
            auto& volume = face.culling.emplace();
            volume.plane_count = take<uint32_t>(source);
            if (volume.plane_count > volume.planes.size()) throw std::invalid_argument("invalid room probe culling plane count");
            for (auto& plane : std::span(volume.planes).first(volume.plane_count)) plane = take<RoomProbeOpaqueRow>(source);
            const auto has_bounds = take<uint32_t>(source);
            if (has_bounds > 1) throw std::invalid_argument("invalid room probe culling bounds indicator");
            if (has_bounds) volume.bounds = take<RoomProbeBounds>(source);
        }
        const auto ranges = take<uint32_t>(source);
        if (ranges > max_room_probe_ranges_per_face)
            throw std::invalid_argument("invalid room probe scene range count");
        take_many(source, face.ranges, ranges);
    }
    if (!valid_room_probe_scene(scene)) throw std::invalid_argument("invalid room probe scene");
    return scene;
}

inline const ParkProbeIlluminance* room_probe_illuminance(const TypedSceneFrame& frame) {
    return frame.room_probe_scene ? &frame.room_probe_scene->illuminance : frame.room_probe ? &frame.room_probe->illuminance : nullptr;
}

inline void put_probe_illuminance(std::ostream& sink, const ParkProbeIlluminance& value) {
    put(sink, static_cast<uint32_t>(value.base.size()));
    put(sink, static_cast<uint32_t>(value.diffuse.size()));
    put_many(sink, std::span(value.base));
    put_many(sink, std::span(value.diffuse));
}

inline ParkProbeIlluminance take_probe_illuminance(std::istream& source, bool allow_empty = false) {
    const auto base = take<uint32_t>(source);
    const auto diffuse = take<uint32_t>(source);
    if ((!allow_empty && !(base || diffuse)) || base > max_park_probe_lobes || diffuse > max_park_probe_lobes)
        throw std::invalid_argument("invalid room probe light count");
    ParkProbeIlluminance result;
    take_many(source, result.base, base);
    take_many(source, result.diffuse, diffuse);
    if (!valid_park_probe_illuminance(result)) throw std::invalid_argument("invalid room probe illuminance");
    return result;
}

struct HomeRoomProbeAssetV1 {
    HomeRoomProbeName model, finish;
    uint32_t shape;
};

struct HomeRoomProbePlacementV1 {
    uint32_t asset;
    HomeRoomProbeMatrix world_from_model;
    HomeRoomProbeRow base_uv, ao_uv, uv_translation;
};

struct HomeRoomProbeAssetV2 {
    HomeRoomProbeAssetV1 base;
    HomeRoomProbeName auxiliary_finish;
};

struct HomeRoomProbePlacementV2 {
    HomeRoomProbePlacementV1 base;
    uint32_t palette_offset;
};

static_assert(sizeof(HomeRoomProbeAssetV1) == 132 && sizeof(HomeRoomProbePlacementV1) == 100);
static_assert(sizeof(HomeRoomProbeAssetV2) == 196 && sizeof(HomeRoomProbePlacementV2) == 104);

inline void put_home_room_probe(std::ostream& sink, const HomeRoomProbeScene& scene, bool extended, bool material_state) {
    put(sink, scene.room_identity);
    put(sink, scene.revision);
    put(sink, scene.eye);
    put(sink, scene.room_size);
    put(sink, scene.faces);
    put(sink, scene.lighting);
    put(sink, scene.environment);
    put_probe_illuminance(sink, scene.illuminance);
    put(sink, static_cast<uint32_t>(scene.assets.size()));
    put(sink, static_cast<uint32_t>(scene.placements.size()));
    if (extended) put(sink, static_cast<uint32_t>(scene.bone_palette.size()));
    for (const auto& asset : scene.assets) {
        const HomeRoomProbeAssetV1 base{asset.model, asset.finish, asset.shape};
        if (extended) put(sink, HomeRoomProbeAssetV2{base, asset.auxiliary_finish});
        else put(sink, base);
    }
    for (const auto& placement : scene.placements) {
        const HomeRoomProbePlacementV1 base{placement.asset, placement.world_from_model, placement.base_uv,
                                          placement.ao_uv, placement.uv_translation};
        if (extended) put(sink, HomeRoomProbePlacementV2{base, placement.palette_offset});
        else put(sink, base);
    }
    if (extended) put_many(sink, std::span(scene.bone_palette));
    if (material_state) {
        for (const auto& asset : scene.assets) {
            put(sink, asset.floor_ao);
            if (home_room_probe_name(asset.model) == room_environment::archive) put(sink, asset.environment_binding);
        }
        for (const auto& placement : scene.placements)
            if (home_room_probe_name(scene.assets[placement.asset].model) == room_environment::archive)
                put(sink, placement.environment_controls);
    }
}

inline HomeRoomProbeScene take_home_room_probe(std::istream& source, bool extended, bool material_state) {
    HomeRoomProbeScene scene{};
    scene.room_identity = take<uint64_t>(source);
    scene.revision = take<uint64_t>(source);
    scene.eye = take<decltype(scene.eye)>(source);
    scene.room_size = take<decltype(scene.room_size)>(source);
    scene.faces = take<decltype(scene.faces)>(source);
    scene.lighting = take<IndoorLighting>(source);
    scene.environment = take<IndoorSurfaceEnvironment>(source);
    scene.illuminance = take_probe_illuminance(source, true);
    const auto assets = take<uint32_t>(source);
    const auto placements = take<uint32_t>(source);
    if (!assets || assets > max_home_room_probe_assets || !placements || placements > max_home_room_probe_placements)
        throw std::invalid_argument("invalid home probe asset or placement count");
    const auto bones = extended ? take<uint32_t>(source) : 0;
    if (bones > max_home_room_probe_bones) throw std::invalid_argument("invalid home probe bone count");
    scene.assets.reserve(assets);
    for (uint32_t i = 0; i < assets; ++i) {
        const auto record = extended ? take<HomeRoomProbeAssetV2>(source) : HomeRoomProbeAssetV2{take<HomeRoomProbeAssetV1>(source), {}};
        const auto& asset = record.base;
        scene.assets.push_back({asset.model, asset.finish, asset.shape, record.auxiliary_finish});
    }
    scene.placements.reserve(placements);
    for (uint32_t i = 0; i < placements; ++i) {
        const auto record = extended ? take<HomeRoomProbePlacementV2>(source) :
            HomeRoomProbePlacementV2{take<HomeRoomProbePlacementV1>(source), UINT32_MAX};
        const auto& placement = record.base;
        if (placement.asset >= assets) throw std::invalid_argument("invalid home probe placement asset");
        scene.placements.push_back({placement.asset, placement.world_from_model, placement.base_uv, placement.ao_uv,
                                    placement.uv_translation, record.palette_offset});
    }
    take_many(source, scene.bone_palette, bones);
    if (material_state) {
        for (auto& asset : scene.assets) {
            asset.floor_ao = take<HomeRoomProbeFloorAo>(source);
            if (home_room_probe_name(asset.model) == room_environment::archive)
                asset.environment_binding = take<uint32_t>(source);
        }
        for (auto& placement : scene.placements)
            if (home_room_probe_name(scene.assets[placement.asset].model) == room_environment::archive)
                placement.environment_controls = take<HomeRoomProbeRow>(source);
    }
    if (!material_state && home_room_probe_material_state(scene))
        throw std::invalid_argument("missing home probe material state");
    if (!valid_home_room_probe_scene(scene)) throw std::invalid_argument("invalid home probe scene");
    return scene;
}

inline bool compatible_home_room_probe(const TypedSceneFrame& frame) {
    return frame.indoor_surface && !frame.room_probe && !frame.room_probe_scene &&
           frame.home_room_probe->revision <= frame.id;
}

inline bool compatible_room_probe_scene(const TypedSceneFrame& frame) {
    const auto& scene = *frame.room_probe_scene;
    return frame.indoor_surface && scene.room_identity <= scene.revision && scene.revision <= frame.id;
}

}  // namespace frame_stream

class FrameStreamWriter {
public:
    FrameStreamWriter(std::ostream& sink, FrameStreamInfo info, std::string_view digest)
        : sink_(sink), info_(info) {
        using namespace frame_stream;
        if (!valid_info(info) || !valid_digest(digest)) throw std::invalid_argument("invalid typed scene stream header");
        put(sink_, magic);
        put(sink_, info.width);
        put(sink_, info.height);
        put(sink_, info.first);
        put(sink_, info.count);
        put_many(sink_, std::span(digest));
    }

    void append(const TypedSceneFrame& frame) {
        using namespace frame_stream;
        const auto instances = frame.instances.size();
        const auto bones = frame.bone_palette.size();
        const auto overlays = frame.sprites.size();
        if (!valid_particle_material_motion(frame.particle_material_motion, instances))
            throw std::invalid_argument("invalid particle material motion in typed frame");
        if (!valid_surface_emission_records(frame.surface_emission_motion, instances))
            throw std::invalid_argument("invalid surface emission motion in typed frame");
        if (position_ >= info_.count || frame.id != info_.first + position_ ||
            frame.width != info_.width || frame.height != info_.height ||
            instances > NATIVE_SCENE_LIVE_MAX_INSTANCES || bones > max_bones || overlays > max_overlays ||
            (bones && frame.palette_offsets.empty()) ||
            (!frame.palette_offsets.empty() && frame.palette_offsets.size() != instances) ||
            (!frame.foliage_v.empty() && frame.foliage_v.size() != instances) || (frame.grass_edge && !frame.grass) ||
            (frame.lighting && !valid_outdoor_lighting(*frame.lighting)) ||
            (frame.indoor_lighting && (frame.lighting || !valid_indoor_lighting(*frame.indoor_lighting))) ||
            (frame.indoor_surface && (!frame.indoor_lighting || !valid_indoor_surface_environment(*frame.indoor_surface))) ||
            (frame.room_probe && (!frame.indoor_surface || !valid_room_probe_frame(*frame.room_probe))) ||
            (frame.room_probe_scene && (frame.room_probe || !compatible_room_probe_scene(frame) ||
                !valid_room_probe_scene(*frame.room_probe_scene))) ||
            (frame.home_room_probe && (!compatible_home_room_probe(frame) ||
                !valid_home_room_probe_scene(*frame.home_room_probe))) ||
            (frame.room_shade && (!frame.indoor_surface || !valid_room_shade_projection(*frame.room_shade))) ||
            (frame.indoor_local_lights && (!frame.indoor_surface ||
                !valid_indoor_local_lights(*frame.indoor_local_lights))) ||
            (frame.ocean_waves && (frame.indoor_lighting || !valid_ocean_waves(*frame.ocean_waves))) ||
            (frame.plant_wind && (frame.indoor_lighting || !instances || !valid_plant_wind(*frame.plant_wind))) ||
            (frame.field_grass_wind && (frame.indoor_lighting || !instances || !valid_field_grass_wind(*frame.field_grass_wind))) ||
            !valid_room_shadow(frame) ||
            (frame.sky && !valid_sky_scatter(*frame.sky)) ||
            (frame.entrance && !valid_house_entrance_environment(*frame.entrance)) ||
            (frame.park_sky && !valid_park_sky_atmosphere(*frame.park_sky)) ||
            (frame.park_clouds && (!frame.park_sky || !valid_park_clouds(*frame.park_clouds))) ||
            (frame.scene_tone && (!frame.park_sky || !valid_scene_tone(*frame.scene_tone))) ||
            (frame.moon && (!frame.park_sky || !valid_vr_moon(*frame.moon))) ||
            (frame.park_probe_sky && (!frame.park_sky || !valid_park_probe_sky(*frame.park_probe_sky))) ||
            (frame.park_probe_surface && (!frame.park_probe_sky || !valid_park_probe_surface(*frame.park_probe_surface))) ||
            (frame.park_ground_light && (!frame.lighting || !frame.park_probe_surface ||
                                         !valid_park_ground_light(*frame.park_ground_light))) ||
            (frame.park_shadow_zone && (!frame.lighting || !frame.park_probe_surface ||
                                        !valid_park_shadow_zone(*frame.park_shadow_zone))) ||
            (frame.waterfall_flow && !valid_waterfall_flow(*frame.waterfall_flow)) ||
            (frame.park_facade_controls && (!frame.park_probe_sky || !valid_park_facade_controls(*frame.park_facade_controls))))
            throw std::invalid_argument("typed frame differs from the stream extent, order or array contract");
        const auto* illuminance = room_probe_illuminance(frame);
        const bool extended_home_probe = frame.home_room_probe && extended_home_room_probe(*frame.home_room_probe);
        const bool home_material_state = frame.home_room_probe && home_room_probe_material_state(*frame.home_room_probe);
        const bool has_illuminance = illuminance && !illuminance->empty();
        const uint32_t flags = (frame.deformation ? has_drum : 0) | (frame.grass ? has_grass : 0) |
                               (frame.palette_offsets.empty() ? 0 : has_palette_offsets) |
                               (frame.foliage_v.empty() ? 0 : has_foliage) | (frame.grass_edge ? has_grass_edge : 0) |
                               (frame.lighting ? has_lighting : 0) | (frame.sky ? has_sky : 0) |
                               (frame.surface_emission_motion.empty() ? 0 : has_surface_emission_motion) |
                               (frame.entrance ? has_house_entrance : 0) |
                               (frame.park_sky ? has_park_sky : 0) |
                               (frame.park_clouds ? has_park_clouds : 0) |
                               (frame.scene_tone ? has_scene_tone : 0) |
                               (frame.moon ? has_vr_moon : 0) |
                               (frame.park_probe_sky ? has_park_probe_sky : 0) |
                               (frame.park_probe_surface ? has_park_probe_surface : 0) |
                               (frame.park_facade_controls ? has_park_facade_controls : 0) |
                               (frame.particle_material_motion.empty() ? 0 : has_particle_material_motion) |
                               (frame.indoor_lighting ? has_indoor_lighting : 0) |
                               (frame.indoor_surface ? has_indoor_surface : 0) |
                               (frame.room_probe ? has_room_probe : 0) |
                               (frame.room_shade ? has_room_shade : 0) |
                               (frame.room_probe_scene ? has_room_probe_scene : 0) |
                               (frame.ocean_waves ? has_ocean_waves : 0) |
                               (frame.room_shadow_camera ? has_room_shadow_camera : 0) |
                               (has_illuminance ? has_room_probe_illuminance : 0) |
                               (home_material_state ? has_home_room_probe_material_state : 0) |
                               (frame.park_ground_light ? has_park_ground_light : 0) |
                               (frame.park_shadow_zone ? has_park_shadow_zone : 0) |
                               (frame.waterfall_flow ? has_waterfall_flow : 0) |
                               (frame.indoor_local_lights ? has_indoor_local_lights : 0) |
                               (frame.home_room_probe ? (extended_home_probe ? has_extended_home_room_probe : has_home_room_probe) : 0);
        if (frame.hud_only && (flags || instances || bones || frame.plant_wind || frame.field_grass_wind || !overlays ||
                              frame.camera != std::array<float, 16>{}))
            throw std::invalid_argument("HUD-only frame contains world inputs or has no sprites");
        if (frame.menu_preview && (!overlays || !valid_menu_preview(*frame.menu_preview)))
            throw std::invalid_argument("invalid menu model preview in typed frame");
        put(sink_, frame.id);
        put(sink_, flags);
        put(sink_, uint32_t(instances) | (frame.plant_wind ? instance_count_has_plant_wind : 0) |
                  (frame.field_grass_wind ? instance_count_has_field_grass_wind : 0));
        put(sink_, uint32_t(bones));
        put(sink_, uint32_t(overlays) | (frame.hud_only ? hud_only_bit : 0) |
                   (frame.menu_preview ? menu_preview_bit : 0));
        put(sink_, frame.camera);
        if (frame.deformation) put(sink_, *frame.deformation);
        if (frame.grass) put(sink_, *frame.grass);
        if (frame.grass_edge) put(sink_, *frame.grass_edge);
        if (frame.lighting) put(sink_, *frame.lighting);
        if (frame.sky) put(sink_, *frame.sky);
        if (frame.entrance) put(sink_, *frame.entrance);
        if (frame.park_sky) put(sink_, *frame.park_sky);
        if (frame.park_clouds) put(sink_, *frame.park_clouds);
        if (frame.scene_tone) put(sink_, *frame.scene_tone);
        if (frame.moon) put(sink_, *frame.moon);
        if (frame.park_probe_sky) put(sink_, *frame.park_probe_sky);
        if (frame.park_probe_surface) put(sink_, *frame.park_probe_surface);
        if (frame.park_ground_light) put(sink_, *frame.park_ground_light);
        if (frame.park_shadow_zone) put(sink_, *frame.park_shadow_zone);
        if (frame.waterfall_flow) put(sink_, *frame.waterfall_flow);
        if (frame.ocean_waves) put(sink_, *frame.ocean_waves);
        if (frame.park_facade_controls) put(sink_, *frame.park_facade_controls);
        if (frame.indoor_lighting) put(sink_, *frame.indoor_lighting);
        if (frame.indoor_surface) put(sink_, *frame.indoor_surface);
        if (const auto& local = frame.indoor_local_lights) {
            put(sink_, local->grid);
            put(sink_, local->dimensions);
            put(sink_, local->cells);
            put(sink_, static_cast<uint32_t>(local->lights.size()));
            put_many(sink_, std::span(local->lights));
        }
        if (frame.room_probe) {
            put(sink_, frame.room_probe->room_identity);
            put(sink_, frame.room_probe->eye);
            put(sink_, static_cast<uint32_t>(frame.room_probe->placements.size()));
            put_many(sink_, std::span(frame.room_probe->placements));
        }
        if (frame.room_shade) put(sink_, *frame.room_shade);
        // Full room scenes retain the earlier schema with illuminance before the camera.
        if (frame.room_probe_scene) {
            put_room_probe_scene(sink_, *frame.room_probe_scene);
            if (has_illuminance) put_probe_illuminance(sink_, *illuminance);
        }
        if (frame.room_shadow_camera) put(sink_, *frame.room_shadow_camera);
        if (has_illuminance && !frame.room_probe_scene) put_probe_illuminance(sink_, *illuminance);
        if (frame.home_room_probe) put_home_room_probe(sink_, *frame.home_room_probe, extended_home_probe, home_material_state);
        if (!frame.surface_emission_motion.empty()) {
            put(sink_, static_cast<uint32_t>(frame.surface_emission_motion.size()));
            put_many(sink_, std::span(frame.surface_emission_motion));
        }
        if (!frame.particle_material_motion.empty()) {
            put(sink_, static_cast<uint32_t>(frame.particle_material_motion.size()));
            put_many(sink_, std::span(frame.particle_material_motion));
        }
        put_many(sink_, std::span(frame.instances));
        put_many(sink_, std::span(frame.palette_offsets));
        put_many(sink_, std::span(frame.bone_palette));
        put_many(sink_, std::span(frame.sprites));
        put_many(sink_, std::span(frame.foliage_v));
        if (frame.plant_wind) {
            const auto& wind = *frame.plant_wind;
            put(sink_, wind.environment);
            put(sink_, static_cast<uint32_t>(wind.placements.size()));
            put_many(sink_, std::span(wind.placements));
        }
        if (frame.field_grass_wind) {
            put(sink_, frame.field_grass_wind->wind);
            put(sink_, frame.field_grass_wind->height_limits);
        }
        if (frame.menu_preview) {
            const auto& preview = *frame.menu_preview;
            put(sink_, preview.camera);
            put(sink_, static_cast<uint32_t>(preview.instances.size()));
            put(sink_, static_cast<uint32_t>(preview.bone_palette.size()));
            put_many(sink_, std::span(preview.instances));
            put_many(sink_, std::span(preview.palette_offsets));
            put_many(sink_, std::span(preview.bone_palette));
        }
        ++position_;
    }

    void finish() {
        if (position_ != info_.count || !sink_.flush()) throw std::runtime_error("incomplete typed scene stream");
    }

private:
    std::ostream& sink_;
    FrameStreamInfo info_;
    uint32_t position_{};
};

class FrameStreamReader {
public:
    FrameStreamReader(std::istream& source, std::string_view catalog_digest) : source_(source) {
        using namespace frame_stream;
        if (take<std::array<char, 4>>(source_) != magic)
            throw std::invalid_argument("unknown typed scene stream format");
        info_.width = take<uint32_t>(source_);
        info_.height = take<uint32_t>(source_);
        info_.first = take<uint64_t>(source_);
        info_.count = take<uint32_t>(source_);
        const auto digest = take<std::array<char, 64>>(source_);
        if (!valid_info(info_) || !valid_digest(catalog_digest) ||
            std::string_view(digest.data(), digest.size()) != catalog_digest)
            throw std::invalid_argument("invalid stream extent, frame range or asset catalog digest");
    }

    const FrameStreamInfo& info() const noexcept { return info_; }

    // Reuse the caller's array storage. Only a successful read exposes a new complete frame.
    bool next(TypedSceneFrame& frame) {
        using namespace frame_stream;
        if (position_ == info_.count) return false;
        frame.width = info_.width;
        frame.height = info_.height;
        frame.id = take<uint64_t>(source_);
        const auto flags = take<uint32_t>(source_);
        const auto instance_word = take<uint32_t>(source_);
        const bool has_plant_wind = instance_word & instance_count_has_plant_wind;
        const bool has_field_grass_wind = instance_word & instance_count_has_field_grass_wind;
        const auto instances = instance_word & ~(instance_count_has_plant_wind | instance_count_has_field_grass_wind);
        const auto bones = take<uint32_t>(source_);
        const auto overlay_header = take<uint32_t>(source_);
        const auto overlays = overlay_header & ~(hud_only_bit | menu_preview_bit);
        const bool has_menu_preview = (overlay_header & menu_preview_bit) != 0;
        frame.hud_only = (overlay_header & hud_only_bit) != 0;
        if (frame.id != info_.first + position_ ||
            (flags & ~(has_drum | has_grass | has_palette_offsets | has_foliage | has_grass_edge | has_lighting | has_sky |
                       has_surface_emission_motion | has_house_entrance | has_park_sky | has_park_clouds |
                       has_scene_tone | has_vr_moon | has_park_probe_sky | has_park_probe_surface |
                       has_park_facade_controls | has_particle_material_motion | has_indoor_lighting | has_indoor_surface |
                       has_room_probe | has_room_shade | has_room_probe_scene | has_ocean_waves | has_room_shadow_camera |
                       has_room_probe_illuminance |
                       has_home_room_probe | has_extended_home_room_probe | has_home_room_probe_material_state |
                       has_park_ground_light | has_park_shadow_zone | has_waterfall_flow | has_indoor_local_lights)) ||
            ((flags & (has_home_room_probe | has_extended_home_room_probe)) == (has_home_room_probe | has_extended_home_room_probe)) ||
            ((flags & has_home_room_probe_material_state) && !(flags & has_extended_home_room_probe)) ||
            ((flags & has_room_probe_scene) &&
                (!(flags & has_indoor_surface) || (flags & (has_room_probe | has_home_room_probe | has_extended_home_room_probe)))) ||
            ((flags & has_park_ground_light) && (!(flags & has_lighting) || !(flags & has_park_probe_surface))) ||
            ((flags & has_park_shadow_zone) && (!(flags & has_lighting) || !(flags & has_park_probe_surface))) ||
            instances > NATIVE_SCENE_LIVE_MAX_INSTANCES || bones > max_bones || overlays > max_overlays ||
            (bones && !(flags & has_palette_offsets)) || ((flags & has_grass_edge) && !(flags & has_grass)) ||
            (!instances && (flags & (has_palette_offsets | has_foliage))))
            throw std::invalid_argument("invalid typed frame key or array count");
        frame.camera = take<decltype(frame.camera)>(source_);
        if (frame.hud_only && (flags || instances || bones || has_plant_wind || has_field_grass_wind || !overlays ||
                              frame.camera != std::array<float, 16>{}))
            throw std::invalid_argument("HUD-only frame contains world inputs or has no sprites");
        frame.published_ns = 0;
        frame.deformation = flags & has_drum ? std::optional{take<NativeSceneLiveDrum>(source_)} : std::nullopt;
        frame.grass = flags & has_grass ? std::optional{take<NativeSceneLiveGrass>(source_)} : std::nullopt;
        frame.grass_edge = flags & has_grass_edge ? std::optional{take<NativeSceneLiveGrassEdge>(source_)} : std::nullopt;
        frame.lighting = flags & has_lighting ? std::optional{take<OutdoorLighting>(source_)} : std::nullopt;
        if (frame.lighting && !valid_outdoor_lighting(*frame.lighting))
            throw std::invalid_argument("invalid outdoor lighting in typed frame");
        frame.sky = flags & has_sky ? std::optional{take<SkyScatterParameters>(source_)} : std::nullopt;
        if (frame.sky && !valid_sky_scatter(*frame.sky))
            throw std::invalid_argument("invalid sky scattering in typed frame");
        frame.entrance = flags & has_house_entrance ? std::optional{take<HouseEntranceEnvironment>(source_)} : std::nullopt;
        if (frame.entrance && !valid_house_entrance_environment(*frame.entrance))
            throw std::invalid_argument("invalid house entrance environment in typed frame");
        frame.park_sky = flags & has_park_sky ? std::optional{take<ParkSkyAtmosphere>(source_)} : std::nullopt;
        if (frame.park_sky && !valid_park_sky_atmosphere(*frame.park_sky))
            throw std::invalid_argument("invalid ParkVR atmosphere in typed frame");
        frame.park_clouds = flags & has_park_clouds ? std::optional{take<ParkCloudState>(source_)} : std::nullopt;
        if (frame.park_clouds && (!frame.park_sky || !valid_park_clouds(*frame.park_clouds)))
            throw std::invalid_argument("invalid outdoor clouds in typed frame");
        frame.scene_tone = flags & has_scene_tone ? std::optional{take<SceneTone>(source_)} : std::nullopt;
        if (frame.scene_tone && (!frame.park_sky || !valid_scene_tone(*frame.scene_tone)))
            throw std::invalid_argument("invalid outdoor tone controls in typed frame");
        frame.moon = flags & has_vr_moon ? std::optional{take<VrMoonState>(source_)} : std::nullopt;
        if (frame.moon && (!frame.park_sky || !valid_vr_moon(*frame.moon)))
            throw std::invalid_argument("invalid outdoor moon in typed frame");
        frame.park_probe_sky = flags & has_park_probe_sky ? std::optional{take<ParkProbeSkyState>(source_)} : std::nullopt;
        if (frame.park_probe_sky && (!frame.park_sky || !valid_park_probe_sky(*frame.park_probe_sky)))
            throw std::invalid_argument("invalid outdoor probe sky controls in typed frame");
        frame.park_probe_surface = flags & has_park_probe_surface ? std::optional{take<ParkProbeSurfaceState>(source_)}
                                                                 : std::nullopt;
        if (frame.park_probe_surface && (!frame.park_probe_sky || !valid_park_probe_surface(*frame.park_probe_surface)))
            throw std::invalid_argument("invalid outdoor probe surface controls in typed frame");
        frame.park_ground_light = flags & has_park_ground_light ? std::optional{take<ParkGroundLight>(source_)} : std::nullopt;
        if (frame.park_ground_light && !valid_park_ground_light(*frame.park_ground_light))
            throw std::invalid_argument("invalid outdoor Park ground light in typed frame");
        frame.park_shadow_zone = flags & has_park_shadow_zone ? std::optional{take<ParkShadowZone>(source_)} : std::nullopt;
        if (frame.park_shadow_zone && !valid_park_shadow_zone(*frame.park_shadow_zone))
            throw std::invalid_argument("invalid outdoor Park shadow zone in typed frame");
        frame.waterfall_flow = flags & has_waterfall_flow ? std::optional{take<std::array<float, 4>>(source_)}
                                                           : std::nullopt;
        if (frame.waterfall_flow && !valid_waterfall_flow(*frame.waterfall_flow))
            throw std::invalid_argument("invalid outdoor waterfall flow in typed frame");
        frame.ocean_waves = flags & has_ocean_waves ? std::optional{take<OceanWaves>(source_)} : std::nullopt;
        if (frame.ocean_waves && !valid_ocean_waves(*frame.ocean_waves))
            throw std::invalid_argument("invalid ocean waves in typed frame");
        frame.park_facade_controls = flags & has_park_facade_controls ? std::optional{take<ParkFacadeControls>(source_)}
                                                                     : std::nullopt;
        if (frame.park_facade_controls && (!frame.park_probe_sky || !valid_park_facade_controls(*frame.park_facade_controls)))
            throw std::invalid_argument("invalid outdoor Park facade controls in typed frame");
        frame.indoor_lighting = flags & has_indoor_lighting ? std::optional{take<IndoorLighting>(source_)} : std::nullopt;
        if (frame.indoor_lighting && (frame.lighting || !valid_indoor_lighting(*frame.indoor_lighting)))
            throw std::invalid_argument("invalid indoor lighting in typed frame");
        if (frame.indoor_lighting && frame.ocean_waves)
            throw std::invalid_argument("ocean waves in an indoor frame");
        frame.indoor_surface = flags & has_indoor_surface ? std::optional{take<IndoorSurfaceEnvironment>(source_)} : std::nullopt;
        if (frame.indoor_surface && (!frame.indoor_lighting || !valid_indoor_surface_environment(*frame.indoor_surface)))
            throw std::invalid_argument("invalid indoor surface environment in typed frame");
        frame.indoor_local_lights.reset();
        if (flags & has_indoor_local_lights) {
            if (!frame.indoor_surface) throw std::invalid_argument("local lights without an indoor surface");
            auto& local = frame.indoor_local_lights.emplace();
            local.grid = take<decltype(local.grid)>(source_);
            local.dimensions = take<decltype(local.dimensions)>(source_);
            local.cells = take<decltype(local.cells)>(source_);
            const auto count = take<uint32_t>(source_);
            if (!count || count > max_indoor_local_lights)
                throw std::invalid_argument("invalid indoor local light count");
            take_many(source_, local.lights, count);
            if (!valid_indoor_local_lights(local)) throw std::invalid_argument("invalid indoor local lights");
        }
        frame.room_probe.reset();
        if (flags & has_room_probe) {
            auto& probe = frame.room_probe.emplace();
            probe.room_identity = take<uint64_t>(source_);
            probe.eye = take<decltype(probe.eye)>(source_);
            const auto count = take<uint32_t>(source_);
            if (!frame.indoor_surface || !count || count > max_room_probe_placements)
                throw std::invalid_argument("invalid room probe placement count");
            take_many(source_, probe.placements, count);
            if (!valid_room_probe_frame(probe)) throw std::invalid_argument("invalid room probe in typed frame");
        }
        frame.room_shade = flags & has_room_shade ? std::optional{take<RoomShadeProjection>(source_)} : std::nullopt;
        if (frame.room_shade && (!frame.indoor_surface || !valid_room_shade_projection(*frame.room_shade)))
            throw std::invalid_argument("invalid room shade projection in typed frame");
        frame.room_probe_scene.reset();
        if (flags & has_room_probe_scene) {
            frame.room_probe_scene = take_room_probe_scene(source_);
            if (!compatible_room_probe_scene(frame))
                throw std::invalid_argument("room probe scene must belong to the active indoor frame");
            if (flags & has_room_probe_illuminance)
                frame.room_probe_scene->illuminance = take_probe_illuminance(source_);
        }
        frame.room_shadow_camera = flags & has_room_shadow_camera ? std::optional{take<RoomShadowCamera>(source_)}
                                                                  : std::nullopt;
        if (!valid_room_shadow(frame)) throw std::invalid_argument("invalid room shadow camera in typed frame");
        if ((flags & has_room_probe_illuminance) && !frame.room_probe_scene) {
            if (!frame.room_probe) throw std::invalid_argument("room probe illuminance lacks a probe");
            frame.room_probe->illuminance = take_probe_illuminance(source_);
        }
        frame.home_room_probe = flags & (has_home_room_probe | has_extended_home_room_probe) ?
            std::optional{take_home_room_probe(source_, (flags & has_extended_home_room_probe) != 0,
                                              (flags & has_home_room_probe_material_state) != 0)} : std::nullopt;
        if (frame.home_room_probe && !compatible_home_room_probe(frame))
            throw std::invalid_argument("home probe must belong to the active indoor frame");
        frame.surface_emission_motion.clear();
        if (flags & has_surface_emission_motion) {
            const auto count = take<uint32_t>(source_);
            if (!count || count > max_surface_emission_motion)
                throw std::invalid_argument("invalid surface emission motion count");
            take_many(source_, frame.surface_emission_motion, count);
            if (!valid_surface_emission_records(frame.surface_emission_motion, instances))
                throw std::invalid_argument("invalid surface emission motion in typed frame");
        }
        frame.particle_material_motion.clear();
        if (flags & has_particle_material_motion) {
            const auto count = take<uint32_t>(source_);
            if (!count || count > max_particle_material_motion)
                throw std::invalid_argument("invalid particle material motion count");
            take_many(source_, frame.particle_material_motion, count);
            if (!valid_particle_material_motion(frame.particle_material_motion, instances))
                throw std::invalid_argument("invalid particle material motion in typed frame");
        }
        take_many(source_, frame.instances, instances);
        take_many(source_, frame.palette_offsets, flags & has_palette_offsets ? instances : 0);
        take_many(source_, frame.bone_palette, bones);
        take_many(source_, frame.sprites, overlays);
        take_many(source_, frame.foliage_v, flags & has_foliage ? instances : 0);
        frame.plant_wind.reset();
        if (has_plant_wind) {
            if (!instances || frame.indoor_lighting) throw std::invalid_argument("plant wind needs an outdoor world frame");
            auto& wind = frame.plant_wind.emplace();
            wind.environment = take<PlantWindEnvironment>(source_);
            const auto count = take<uint32_t>(source_);
            if (!count || count > max_plant_wind_placements) throw std::invalid_argument("invalid plant wind placement count");
            take_many(source_, wind.placements, count);
            if (!valid_plant_wind(wind)) throw std::invalid_argument("invalid plant wind input in typed frame");
        }
        frame.field_grass_wind.reset();
        if (has_field_grass_wind) {
            if (!instances || frame.indoor_lighting)
                throw std::invalid_argument("field grass wind needs an outdoor world frame");
            frame.field_grass_wind = FieldGrassWind{take<RoomProbeProcGrassWind>(source_), take<std::array<float, 2>>(source_)};
            if (!valid_field_grass_wind(*frame.field_grass_wind))
                throw std::invalid_argument("invalid field grass wind input in typed frame");
        }
        frame.menu_preview.reset();
        if (has_menu_preview) {
            auto& preview = frame.menu_preview.emplace();
            preview.camera = take<decltype(preview.camera)>(source_);
            const auto count = take<uint32_t>(source_);
            const auto bones = take<uint32_t>(source_);
            if (!overlays || !count || count > max_preview_instances || bones > max_preview_bones)
                throw std::invalid_argument("invalid menu model preview counts");
            take_many(source_, preview.instances, count);
            take_many(source_, preview.palette_offsets, count);
            take_many(source_, preview.bone_palette, bones);
            if (!valid_menu_preview(preview)) throw std::invalid_argument("invalid menu model preview");
        }
        if (++position_ == info_.count && source_.peek() != std::char_traits<char>::eof())
            throw std::invalid_argument("trailing data after typed scene stream");
        return true;
    }

private:
    std::istream& source_;
    FrameStreamInfo info_{};
    uint32_t position_{};
};

}  // namespace native_scene
