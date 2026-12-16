#pragma once

#include "native_capture.h"
#include "native_models.h"
#include "room_probe_source.h"
#include "greenhouse_room_probe_scene_source.h"
#include "native_room_probe_visibility.h"
#include "live_render.h"
#include "live_window.h"
#include "surface_emission_motion.h"
#include "animated_texture_source.h"
#include "../furnishing_texture_motion.h"
#include "../furnishing_visibility.h"
#include "../field_material_tint.h"
#include "texture_srt.h"
#if __has_include("park_clouds.h")
#include "park_clouds.h"
#else
#include "../sky_capture/park_clouds.h"
#endif
#if __has_include("vr_moon.h")
#include "vr_moon.h"
#else
#include "../sky_capture/vr_moon.h"
#endif

#include "greenhouse_probe_retention.h"
#include <nx/runtime.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <mutex>
#include <span>
#include <string>
#include <vector>

namespace native_room_live {
using native_capture::U;
using Affine = std::array<float, 12>;
using WorldColumns = std::array<float, 16>;
inline constexpr Affine identity{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};

struct Publisher {
    U component{}, assembly{};
};
inline thread_local Publisher publisher;

struct PublisherScope {
    Publisher previous;

    PublisherScope(U component, U assembly) : previous(publisher) { publisher = {component, assembly}; }
    ~PublisherScope() { publisher = previous; }
};

struct SkinBind { uint32_t bone; Affine inverse; };

struct MaterialFrame { uint32_t texture_info, mesh; };
struct MaterialAnimation {
    uint32_t section, material, archive_offset;
    std::string_view name;
    std::span<const MaterialFrame> frames;
};

struct SectionVisibility { uint16_t shape; bool authored; };

struct RoomModel {
    std::string_view name;
    uint32_t mesh, count, bones;
    bool wall;
    uint32_t wall_start = UINT32_MAX;  // Mixed entrances place removable wall sections last.
    std::span<const SkinBind> bindings;
    std::span<const uint8_t> skin_meshes;
    std::span<const MaterialAnimation> expressions{};
    std::span<const SectionVisibility> visibility{};
    uint16_t resource_shapes = 0;
};
struct FacilityCatalog {
    std::string_view shell;
    std::span<const RoomModel> models;
};
#include "live_room_catalog.h"
#ifndef NX_LIVE_FIELD_MODEL_CATALOG
inline constexpr std::array<RoomModel, 0> field_models{};
#endif
#ifndef NX_LIVE_FACILITY_CATALOGS
#ifdef NX_LIVE_FACILITY_MODEL_CATALOG
inline constexpr FacilityCatalog facility_catalogs[] = {{facility_shell, facility_models}};
#else
inline constexpr std::array<FacilityCatalog, 0> facility_catalogs{};
#endif
#endif
inline constexpr size_t no_facility = std::size(facility_catalogs);

struct Pose {
    const RoomModel* model;
    U resource;
    Affine transform;
    std::vector<NativeSceneLiveBone> palette;
};
#ifdef NX_LIVE_FURNITURE
struct PoweredTelevision {
    std::string model;
    std::array<uint64_t, 2> remakes;
    uint32_t bones, shape;
    float intensity;
};
struct MuseumExhibitPose {
    std::string model;
    uint32_t bones, visible_shapes;
};
struct AssetPose {
    uint32_t mesh;
    Affine transform;
    std::vector<NativeSceneLiveBone> palette;
    U scene_heap{};
    U scene_parent{};
    std::array<float, 4> instance_parameters{1, 1, 1, 1};
    std::optional<float> foliage_v;
    bool seasonal_foliage{};
    std::vector<native_scene::SurfaceEmissionMotion> surface_emission;
    bool night_emission{};
    std::optional<PoweredTelevision> television;
    std::optional<MuseumExhibitPose> museum_exhibit;
    std::optional<native_scene::RoomProbeProxyId> probe_proxy;
};
struct RoomShellPose {
    struct Surface { uint32_t mesh; bool wall; uint16_t shape; };
    Affine transform;
    std::vector<NativeSceneLiveBone> palette;
    std::vector<Surface> surfaces;
};
struct VillagerPose {
    std::vector<uint32_t> sections;
    Affine transform;
    std::vector<NativeSceneLiveBone> palette;
    U scene_heap{};
    std::array<char, 3> species{};
    bool special_outfit{};
};
struct GreenhouseProbePose {
    U scene_heap{}, scene_parent{};
    native_scene::EvaluatedGreenhouseProbeModel evaluated;
};
#endif
struct Frame {
    U id = UINT64_MAX;
    bool floor = false;
    size_t facility = no_facility;
    std::string_view facility_name;
    U facility_heap = 0;
    U facility_parent = 0;
    bool conflicting_facilities = false;
    std::map<U, Pose> poses;
    std::map<U, Pose> field_poses;
#ifdef NX_LIVE_FURNITURE
    std::map<U, AssetPose> furniture, field_assets, facility_assets, field_designs, placed_designs;
    std::multimap<U, AssetPose> countdown, facility_water;
    std::map<U, RoomShellPose> room_shells, field_signs;
    std::map<U, Affine> home_probe_extras;
    std::map<U, VillagerPose> villagers;
    std::map<U, GreenhouseProbePose> greenhouse_probe;
    U island_heap{};
    bool conflicting_island_heaps{};
#endif
    std::array<std::map<U, Pose>, no_facility> facility_poses;

    void set_facility(std::string_view name, U heap) {
        conflicting_facilities |= !facility_name.empty() && facility_name != name;
        facility_name = name;
        if (heap) {
            conflicting_facilities |= facility_heap && facility_heap != heap;
            facility_heap = heap;
        }
    }

    bool interior() const { return floor || !facility_name.empty(); }
    bool conflicting_interiors() const {
        return conflicting_facilities || (floor && !facility_name.empty());
    }
};

inline std::mutex lock;
inline std::array<Frame, 3> frames;
#ifdef NX_LIVE_FURNITURE
inline std::array<std::map<U, AssetPose>, frames.size()> construction_snow_frames;
inline native_scene::GreenhouseNameboardHistory greenhouse_nameboard_history;
inline native_scene::GreenhouseBlackVrHistory greenhouse_black_vr_history;
inline thread_local native_scene::GreenhouseProbeRetention greenhouse_retained;
inline U greenhouse_heap{}, greenhouse_epoch{};

inline bool greenhouse_probe_enabled() {
    static const bool enabled = [] {
        const auto* value = std::getenv("NX_NATIVE_SCENE_GREENHOUSE_PROBE");
        return value && std::string_view(value) == "1";
    }();
    return enabled;
}

inline void leave_greenhouse_probe() {
    if (!greenhouse_probe_enabled()) return;
    greenhouse_retained.clear();
    std::lock_guard guard(lock);
    greenhouse_heap = 0;
}
#endif

inline bool enabled() {
    static const bool requested = [] {
        const auto* input = std::getenv("NX_NATIVE_SCENE_LIVE_ROOM");
        return input && std::string_view(input) == "1";
    }();
    return requested;
}

inline bool field_enabled() {
    static const bool requested = [] {
#ifdef NX_LIVE_FURNITURE
        if (native_furniture_source::stream_field()) return true;
#endif
        const auto* input = std::getenv("NX_NATIVE_SCENE_LIVE_FIELD_MODELS");
        return input && std::string_view(input) == "1";
    }();
    return requested;
}

inline bool world_affine(const WorldColumns& columns, Affine& matrix) {
    if (!std::ranges::all_of(columns, [](float value) { return std::isfinite(value); }) ||
        columns[3] != 0 || columns[7] != 0 || columns[11] != 0 || (columns[15] != 0 && columns[15] != 1)) return false;
    for (size_t row = 0; row < 3; ++row)
        for (size_t col = 0; col < 4; ++col)
            matrix[row * 4 + col] = columns[col * 4 + row];
    return true;
}

template<class T> inline bool read(T& value, U address) {
    return native_capture::read_metadata(&value, address, sizeof(value));
}

#ifdef NX_LIVE_FURNITURE
inline U scene_heap_parent(U heap) {
    U parent{}, owner{};
    if (!heap || !native_capture::read_metadata(&parent, heap + 8, sizeof(parent)) ||
        !native_capture::read_metadata(&owner, heap + 0x40, sizeof(owner)) || parent != owner) return 0;
    return parent;
}

inline bool read_asset_world(const native_models::EvaluatedModel& evaluated, Affine& transform,
                             std::vector<NativeSceneLiveBone>& palette, bool skinned) {
    WorldColumns root{};
    if (!skinned)
        return native_capture::read_metadata(root.data(), evaluated.root, sizeof(root)) && world_affine(root, transform);
    std::vector<WorldColumns> source(evaluated.bone_count);
    if (!native_capture::read_metadata(source.data(), evaluated.root, source.size() * sizeof(WorldColumns))) return false;
    palette.resize(source.size());
    for (size_t i = 0; i < source.size(); ++i) {
        Affine world{};
        if (!world_affine(source[i], world)) return false;
        std::ranges::copy(world, palette[i].model);
        if (i == 0) transform = world;
    }
    return true;
}

inline std::optional<GreenhouseProbePose> find_greenhouse_probe_pose(
    const native_models::EvaluatedModel& evaluated, const native_scene::GreenhouseProbeModel& original,
    U wrapper, U scene_heap) {
    const uint32_t candidates = original.opaque_shapes | original.black_ground_shapes | original.window_shapes |
        native_scene::room_probe_grass_shape_mask(original.archive, original.model);
    uint16_t count{};
    if (!scene_heap || !read(count, evaluated.resource + 106) || !count ||
        count < std::bit_width(candidates))
        return {};
    const auto visibility = native_models::read_visibility(wrapper, evaluated.resource, count);
    Affine transform{};
    std::vector<NativeSceneLiveBone> unused;
    // The profiled ROMFS sections use the rigid first-bone transform.
    if (!visibility || !read_asset_world(evaluated, transform, unused, false)) return {};
    return GreenhouseProbePose{scene_heap, scene_heap_parent(scene_heap), {&original, visibility->shapes.front(), transform, count}};
}

inline const std::optional<native_scene::GreenhouseNameboardRoster>& original_greenhouse_nameboards() {
    static const auto roster = [] {
        auto result = native_scene::decode_greenhouse_nameboard_roster(nx::read_game_file("Bcsv/MuseumNameboardInfo.bcsv"));
        return result;
    }();
    return roster;
}

inline std::optional<native_scene::GreenhouseNameboardPose> find_greenhouse_nameboard_pose(
    const native_models::EvaluatedModel& evaluated, size_t model, U wrapper, U scene_heap) {
    const auto sphere = native_scene::read_room_probe_nameboard_sphere(evaluated.resource, native_capture::read_metadata);
    const auto visibility = native_models::read_visibility(wrapper, evaluated.resource, 1);
    Affine transform{};
    std::vector<NativeSceneLiveBone> unused;
    const bool world = read_asset_world(evaluated, transform, unused, false);
    if (!scene_heap || !sphere || !visibility || !world) return {};
    return native_scene::GreenhouseNameboardPose{scene_heap, scene_heap_parent(scene_heap),
                                  {model, visibility->visible(0), transform, *sphere}};
}

inline std::optional<AssetPose> find_museum_exhibit_pose(const native_models::EvaluatedModel& model, U wrapper, U heap) {
    uint16_t shapes{};
    if (!heap || model.bone_count > 256 || !read(shapes, model.resource + 106) || !shapes || shapes > 32) return {};
    const auto visible = native_models::read_visibility(wrapper, model.resource, shapes);
    if (!visible || !visible->shapes.front()) return {};
    AssetPose pose{};
    if (!read_asset_world(model, pose.transform, pose.palette, model.bone_count > 1)) return {};
    pose.scene_heap = heap;
    pose.scene_parent = scene_heap_parent(heap);
    pose.museum_exhibit = MuseumExhibitPose{std::string(model.name()), model.bone_count, visible->shapes.front()};
    return pose;
}

inline void aquarium_reflection(AssetPose& pose, U base) {
    // The room hemisphere in scene environment bank zero supplies the stock pane's lower light.
    const auto pointer = [](U address) { U value{}; return address && read(value, address) ? value : 0; };
    const U services = pointer(pointer(base + 0x4ab2200));
    const U environment = services ? pointer(services + 0x58) : 0;
    const U bank = environment ? pointer(environment + 0xe88) : 0;
    if (!bank) return;
    uint32_t count{};
    const U entries = pointer(bank + 0x4f28), objects = pointer(bank + 0x4f38);
    constexpr uint64_t hemisphere_id = 2;
    std::array<uint16_t, 2> entry{};
    if (!entries || !objects || !read(count, bank + 0x4f20) || count <= hemisphere_id || count > 4096 ||
        !read(entry, entries + 4 * hemisphere_id) || !entry[1] || entry[0] >= 4096) return;
    const U light = pointer(objects + 8 * entry[0]);
    std::array<float, 4> lower{};
    float power{};
    if (!light || !read(lower, light + 0x150) || !read(power, light + 0x178) || !(power >= 0.f && power <= 16.f) ||
        !std::ranges::all_of(lower, [](float value) { return value >= 0.f && value <= 16.f; })) return;
    for (size_t channel = 0; channel < 3; ++channel)
        pose.instance_parameters[channel] = lower[channel] * power;
}

inline bool material_name(U label, std::string_view expected) {
    uint16_t length{};
    std::array<char, 32> name{};
    return label && read(length, label) && length == expected.size() && length <= name.size() &&
           native_capture::read_metadata(name.data(), label + 2, length) && std::string_view(name.data(), length) == expected;
}

template<class T>
inline bool read_material_parameter(T& value, U param, U values, std::string_view expected, uint8_t kind,
                                    std::optional<uint16_t> expected_offset = std::nullopt) {
    U label{};
    uint16_t offset{};
    uint8_t type{}, size{};
    return read(label, param + 8) && material_name(label, expected) &&
           read(type, param + 16) && type == kind && read(size, param + 17) && size == sizeof(T) &&
           read(offset, param + 18) && (!expected_offset || offset == *expected_offset) &&
           native_capture::read_metadata(&value, values + offset, sizeof(T));
}

struct MaterialParameters {
    U resource{}, records{}, values{};
    uint16_t count{};
};

inline std::optional<MaterialParameters> material_parameters(U material) {
    MaterialParameters parameters{};
    uint32_t magic{};
    if (!read(parameters.resource, material) || !parameters.resource ||
        !read(magic, parameters.resource) || magic != 0x54414d46 ||  // FMAT
        !read(parameters.records, parameters.resource + 80) || !parameters.records ||
        !read(parameters.count, parameters.resource + 158) || parameters.count > 256 ||
        !read(parameters.values, material + 0x48) || !parameters.values) return {};
    return parameters;
}

struct VrMoonObservation {
    U id = UINT64_MAX, wrapper{};
    std::optional<native_scene::VrMoonState> state;
    bool conflict{};
};
inline std::array<VrMoonObservation, frames.size()> vr_moon_observations;

inline void observe_vr_moon(const native_models::EvaluatedModel& evaluated, U wrapper, U id) {
    using namespace native_scene;
    U materials{}, label{};
    uint16_t shape_count{}, material_count{};
    if (evaluated.bone_count != 1 || !read(shape_count, evaluated.resource + 106) || shape_count != 1 ||
        !read(material_count, evaluated.resource + 108) || material_count != 1 ||
        !read(materials, wrapper + 0x120) || !materials) return;
    const auto visibility = native_models::read_visibility(wrapper, evaluated.resource, shape_count);
    if (visibility && !visibility->visible(0)) return;
    const auto params = material_parameters(materials);
    uint8_t textures{};
    if (!params || params->count != 66 || !read(label, params->resource + 8) ||
        !material_name(label, "mVRMoon") || !read(textures, params->resource + 157) || textures != 4) return;

    VrMoonState moon{};
    Affine transform{};
    std::vector<NativeSceneLiveBone> unused;
    if (!read_asset_world(evaluated, transform, unused, false)) return;
    for (size_t row = 0; row < moon.transform.size(); ++row)
        std::copy_n(transform.begin() + row * 4, 4, moon.transform[row].begin());
    const auto parameter = [&](auto& value, uint32_t index, std::string_view name, uint8_t type, uint16_t offset) {
        return read_material_parameter(value, params->records + 32 * index, params->values, name, type, offset);
    };
    TextureSrt srt{};
    VrMoonState::Row prepass_alpha{};
    if (!parameter(moon.emission, 13, "material_emission_intensity", 12, 52) ||
        !parameter(moon.force_alpha, 28, "material_force_alpha", 12, 112) ||
        !parameter(moon.fill_ratio, 32, "material_game_fill_ratio", 12, 128) ||
        !parameter(moon.fill_color, 59, "material_game_fill_color", 15, 324) ||
        !parameter(prepass_alpha, 61, "gsys_xlu_zprepass_alpha", 15, 356) ||
        !parameter(srt, 63, "tex_srt0", 30, 388))
        return;
    const auto uv = vr_moon_texture_transform(srt);
    if (!uv) return;
    moon.uv = *uv;
    moon.prepass_alpha = prepass_alpha[0];

    struct Bindings {
        U material{};
        std::array<U, 4> objects{};
        std::array<uint64_t, 4> keys{};
    };
    static thread_local Bindings bindings;
    std::array<U, 4> objects{};
    for (size_t slot = 0; slot < objects.size(); ++slot) {
        objects[slot] = native_furniture_source::active_texture(materials, slot);
        if (!objects[slot]) return;
    }
    if (bindings.material != materials || bindings.objects != objects) {
        Bindings updated{.material = materials, .objects = objects};
        for (size_t slot = 0; slot < objects.size(); ++slot) {
            updated.keys[slot] = native_furniture_source::texture_fingerprint(objects[slot]);
            if (!updated.keys[slot]) return;
        }
        bindings = updated;
    }
    moon.texture_keys = bindings.keys;
    std::lock_guard guard(lock);
    auto& frame = vr_moon_observations[id % vr_moon_observations.size()];
    if (frame.id != UINT64_MAX && frame.id > id) return;
    if (frame.id == id && frame.wrapper != wrapper) frame.conflict = true;
    if (frame.id != id || !frame.conflict) frame = {id, wrapper, moon, false};
}

inline std::optional<native_scene::VrMoonState> vr_moon(U id, U scene) {
    if (!scene) return {};
    std::optional<native_scene::VrMoonState> state;
    {
        std::lock_guard guard(lock);
        const auto& frame = vr_moon_observations[id % vr_moon_observations.size()];
        if (frame.id != id || frame.conflict) return {};
        state = frame.state;
    }
    // The scene packer puts these evaluated controls in User0 row 20 yz.
    std::array<float, 2> fade{};
    if (!state || !read(fade, scene + 0x3a0)) return {};
    state->scatter_range = fade[0];
    state->scatter_start = fade[1];
    return native_scene::valid_vr_moon(*state) ? state : std::nullopt;
}

struct ParkCloudObservation {
    U id = UINT64_MAX, wrapper{};
    std::optional<native_scene::ParkCloudState> cloud;
    bool conflict{};
};
inline std::array<ParkCloudObservation, frames.size()> park_cloud_observations;

inline void observe_park_clouds(const native_models::EvaluatedModel& model, U wrapper, U id,
                                native_scene::ParkCloudModel kind) {
    using namespace native_scene;
    U materials{}, label{};
    uint16_t shape_count{}, material_count{};
    if (model.bone_count != 1 || !read(shape_count, model.resource + 106) || shape_count != 1 ||
        !read(material_count, model.resource + 108) || material_count != 1 ||
        !read(materials, wrapper + 0x120) || !materials) return;
    const auto visibility = native_models::read_visibility(wrapper, model.resource, shape_count);
    if (visibility && !visibility->visible(0)) return;
    const auto params = material_parameters(materials);
    if (!params || params->count != 46 || !read(label, params->resource + 8) ||
        !material_name(label, "ParkVR_m")) return;
    uint8_t textures{};
    if (!read(textures, params->resource + 157) || textures != park_cloud_source_slots.size()) return;
    const auto parameter = [&](auto& value, uint32_t index, std::string_view name, uint8_t type, uint16_t offset) {
        return read_material_parameter(value, params->records + 32 * index, params->values, name, type, offset);
    };
    ParkCloudState cloud{.model = kind};
    Affine transform{};
    std::vector<NativeSceneLiveBone> unused;
    if (!read_asset_world(model, transform, unused, false)) return;
    for (size_t row = 0; row < cloud.transform.size(); ++row)
        std::copy_n(transform.begin() + row * 4, 4, cloud.transform[row].begin());
    std::array<float, 2> indirect{};
    if (!parameter(indirect, 31, "indirect_scale", 13, 124) ||
        !parameter(cloud.material[0][2], 8, "material_force_alpha", 12, 32) ||
        !parameter(cloud.material[0][3], 9, "gsys_alpha_test_ref_value", 12, 36)) return;
    std::ranges::copy(indirect, cloud.material[0].begin());
    constexpr std::array colors{"const_color1", "const_color2", "const_color3", "const_color4"};
    for (uint16_t i = 0; i < colors.size(); ++i)
        if (!parameter(cloud.material[i + 1], 32 + i, colors[i], 15, 132 + 16 * i)) return;
    constexpr std::array scalars{"const_float0", "const_float1", "const_float2", "const_float3",
                                 "const_float4", "const_float5", "const_float6", "const_float7"};
    for (uint16_t i = 0; i < scalars.size(); ++i)
        if (!parameter(cloud.material[5 + i / 4][i % 4], 15 + i, scalars[i], 12, 60 + 4 * i)) return;
    constexpr std::array transforms{"tex_srt0", "tex_srt1", "tex_srt2"};
    constexpr std::array<uint16_t, 3> records{43, 45, 44};
    constexpr std::array<uint16_t, 3> offsets{308, 356, 332};
    for (size_t i = 0; i < transforms.size(); ++i) {
        TextureSrt srt{};
        if (!parameter(srt, records[i], transforms[i], 30, offsets[i])) return;
        const auto packed = axis_aligned_texture_transform(srt);
        if (!packed) return;
        cloud.uv[2 * i] = {(*packed)[0], 0.f, 0.f, (*packed)[1]};
        cloud.uv[2 * i + 1] = {(*packed)[2], (*packed)[3], 0.f, 0.f};
    }

    // Hash only when the active texture identity changes. The viewer resolves
    // the hashes against the archived data before drawing this variant.
    struct TextureCache {
        U material{};
        std::array<U, 4> source{};
        std::array<uint64_t, 4> fingerprints{};
    };
    static thread_local TextureCache cache;
    std::array<U, 4> source{};
    for (size_t i = 0; i < source.size(); ++i) {
        source[i] = native_furniture_source::active_texture(materials, park_cloud_source_slots[i]);
        if (!source[i]) return;
    }
    if (cache.material != materials || cache.source != source) {
        TextureCache updated{.material = materials, .source = source};
        for (size_t i = 0; i < source.size(); ++i) {
            updated.fingerprints[i] = native_furniture_source::texture_fingerprint(source[i]);
            if (!updated.fingerprints[i]) return;
        }
        cache = updated;
    }
    cloud.fingerprints = cache.fingerprints;
    std::lock_guard guard(lock);
    auto& frame = park_cloud_observations[id % park_cloud_observations.size()];
    if (frame.id != UINT64_MAX && frame.id > id) return;
    if (frame.id == id && frame.wrapper != wrapper) frame.conflict = true;
    if (frame.id != id || !frame.conflict) frame = {id, wrapper, cloud, false};
}

inline std::optional<native_scene::ParkCloudState> park_clouds(U id, U scene) {
    if (!scene) return {};
    std::optional<native_scene::ParkCloudState> cloud;
    {
        std::lock_guard guard(lock);
        const auto& observed = park_cloud_observations[id % park_cloud_observations.size()];
        if (observed.id != id || observed.conflict) return {};
        cloud = observed.cloud;
    }
    if (!cloud || !native_capture::read_metadata(cloud->edge_tint.data(), scene + 0x694, 3 * sizeof(float)) ||
        !native_capture::read_metadata(cloud->edge_direction.data(), scene + 0x6bc, 3 * sizeof(float)) ||
        !read(cloud->edge_controls, scene + 0x6d8) || !native_scene::valid_park_clouds(*cloud)) return {};
    return cloud;
}

inline std::optional<float> feather_palette_row(U wrapper) {
    U material{}, label{};
    if (!read(material, wrapper + 0x120) || !material) return {};
    const auto parameters = material_parameters(material);
    float row{};
    if (!parameters || parameters->count <= 35 || !read(label, parameters->resource + 8) ||
        !material_name(label, "mFeather") ||
        !read_material_parameter(row, parameters->records + 32 * 35, parameters->values, "const_float1", 12, 140) ||
        !native_scene::field_feather_palette_row(row)) return {};
    return row;
}

enum class EmissionAlpha { none, color0, color4, alpha_mask };

inline std::optional<native_scene::SurfaceEmissionMotion> read_surface_emission_motion(
    U material, uint32_t shape, std::string_view name, EmissionAlpha alpha) {
    const auto parameters = material_parameters(material);
    U label{};
    if (!parameters || parameters->count <= 63 || !read(label, parameters->resource + 8) || !material_name(label, name))
        return {};

    native_scene::TextureSrt transform{};
    float intensity{};
    if (!read_material_parameter(transform, parameters->records + 32 * 63, parameters->values, "tex_srt0", 30, 388) ||
        !read_material_parameter(intensity, parameters->records + 32 * 13, parameters->values,
                                 "material_emission_intensity", 12, 52)) return {};
    if (alpha != EmissionAlpha::none) {
        const bool edge = alpha == EmissionAlpha::color4;
        std::array<float, 4> color{};
        if (!read_material_parameter(color, parameters->records + 32 * (edge ? 55 : 52), parameters->values,
                                     edge ? "const_color4" : "const_color0", 15, edge ? 260 : 212) ||
            (alpha == EmissionAlpha::color0 && (!std::isfinite(color[3]) || color[3] > 1.f)))
            return {};
        // The original RGB program clamps the sampled contribution before applying intensity.
        intensity *= alpha == EmissionAlpha::color0 ? std::max(color[3], 0.f) : color[3];
    }
    const auto uv = native_scene::axis_aligned_texture_transform(transform);
    if (!uv) return {};
    const native_scene::SurfaceEmissionMotion motion{0, shape, *uv, intensity};
    if (!native_scene::valid_surface_emission_motion(motion)) return {};
    return motion;
}

inline void attach_event_emission_motion(AssetPose& pose, const native_models::EvaluatedModel& evaluated,
                                         U wrapper, uint32_t shape_mask) {
    struct Recipe {
        std::string_view model, material;
        uint16_t bones, shape;
        bool night;
    };
    constexpr Recipe recipes[]{
        {"EvtobjCountdownStall", "mEvtCountdownDenshoku", 1, 3, false},
        {"EvtobjLamp", "mReBody", 1, 0, false},
        {"EvtobjChristmasGarland", "mBody", 4, 0, true},
        {"EvtobjChristmasDecorations", "mBody", 1, 1, true},
    };
    const auto recipe = std::ranges::find(recipes, evaluated.name(), &Recipe::model);
    if (recipe == std::end(recipes) || evaluated.bone_count != recipe->bones) return;
    const auto shape = recipe->shape;
    if (!(shape_mask & (1u << shape))) return;

    U shapes{}, materials{};
    uint32_t magic{};
    uint16_t slot{}, material_count{};
    if (!read(shapes, evaluated.resource + 40) || !shapes ||
        !read(magic, shapes + 96 * shape) || magic != 0x50485346 ||  // FSHP
        !read(slot, shapes + 96 * shape + 82) || slot != 0 ||
        !read(material_count, evaluated.resource + 108) || slot >= material_count ||
        !read(materials, wrapper + 0x120) || !materials) return;
    if (const auto motion = read_surface_emission_motion(materials + 0x80 * slot, shape, recipe->material,
                                                          EmissionAlpha::none)) {
        pose.surface_emission.push_back(*motion);
        pose.night_emission = recipe->night;
    }
}

inline std::optional<EmissionAlpha> furniture_emission_alpha(U material, bool body) {
    U assignment{}, label{}, keys{}, values{};
    uint32_t count{};
    if (!read(assignment, material + 32) || !assignment || !read(label, assignment) ||
        !material_name(label, "Park_UBER") || !read(values, assignment + 48) || !values ||
        !read(keys, assignment + 56) || !keys || !read(count, keys + 4) || count > 512) return {};
    U color{}, edge{};
    for (uint32_t i = 0; i < count; ++i) {
        if (!read(label, keys + 32 + i * 16)) return {};
        if (material_name(label, "material_emission_color")) {
            if (!read(color, values + i * sizeof(U))) return {};
            if (material_name(color, "3")) return EmissionAlpha::color0;
            if (!body || !material_name(color, "200")) return {};
        } else if (body && material_name(label, "enable_emission_edge")) {
            if (!read(edge, values + i * sizeof(U))) return {};
        }
        if (color && edge) break;
    }
    if (!color) return {};
    if (material_name(edge, "1")) return EmissionAlpha::color4;
    if (material_name(edge, "0")) return EmissionAlpha::alpha_mask;
    return {};
}

inline std::optional<native_scene::AnimatedTextureBinding> find_animated_texture_binding(
    const native_models::EvaluatedModel& evaluated, U wrapper) {
    const auto* profile = native_scene::animated_texture_profile(evaluated.name());
    if (!profile) return {};
    const auto visibility = native_models::read_visibility(wrapper, evaluated.resource, profile->section_count);
    return native_scene::read_animated_texture_binding(*profile, evaluated.resource, wrapper,
        visibility && visibility->visible(profile->shape), native_capture::read_metadata,
        native_furniture_source::active_texture, native_furniture_source::texture_fingerprint);
}

struct FurnitureEmissionSection {
    uint16_t shape, slot;
    EmissionAlpha alpha;
    std::string_view material;
};

inline std::vector<FurnitureEmissionSection> furniture_emission_sections(U resource, U materials, uint16_t material_count) {
    U shapes{};
    uint16_t shape_count{};
    if (!read(shapes, resource + 40) || !shapes || !read(shape_count, resource + 106) || shape_count > 256) return {};
    std::vector<FurnitureEmissionSection> result;
    for (uint16_t slot = 0; slot < material_count; ++slot) {
        U material{}, label{};
        uint32_t magic{};
        if (!read(material, materials + 0x80 * slot) || !material || !read(magic, material) || magic != 0x54414d46 ||
            !read(label, material + 8)) continue;
        const auto& rgb_materials = native_scene::furnishing_rgb_emission_materials;
        const auto name = std::ranges::find_if(rgb_materials, [&](auto candidate) { return material_name(label, candidate); });
        if (name == rgb_materials.end()) continue;
        const auto alpha = furniture_emission_alpha(material, *name == "mReBody");
        if (!alpha) continue;
        for (uint16_t shape = 0; shape < shape_count; ++shape) {
            const U record = shapes + 96 * shape;
            uint16_t binding{};
            if (!read(magic, record) || magic != 0x50485346 || !read(binding, record + 82) || binding != slot) continue;
            result.push_back({shape, slot, *alpha, *name});
        }
    }
    std::ranges::sort(result, {}, &FurnitureEmissionSection::shape);
    return result;
}

inline std::vector<native_scene::SurfaceEmissionMotion> find_furniture_emission_motion(
    const native_models::EvaluatedModel& model, U wrapper) {
    U materials{};
    uint16_t count{};
    if (!read(materials, wrapper + 0x120) || !materials || !read(count, model.resource + 108) || !count || count > 96)
        return {};

    // The base model owns the shader assignment and shape bindings. Texture remakes
    // and animation change the instance material, so the evaluated values are read on each call.
    static std::mutex sections_lock;
    static std::map<std::string, std::vector<FurnitureEmissionSection>, std::less<>> cache;
    std::vector<FurnitureEmissionSection> sections;
    {
        std::lock_guard guard(sections_lock);
        const auto found = cache.find(model.name());
        if (found != cache.end()) {
            sections = found->second;
        } else {
            sections = furniture_emission_sections(model.resource, materials, count);
            if (cache.size() >= 512) cache.clear();
            cache.emplace(model.name(), sections);
        }
    }
    std::vector<native_scene::SurfaceEmissionMotion> result;
    for (const auto& section : sections) {
        if (section.slot >= count) continue;
        if (const auto motion = read_surface_emission_motion(materials + 0x80 * section.slot, section.shape,
                                                              section.material, section.alpha))
            result.push_back(*motion);
    }
    return result;
}

struct RoomEnvironmentMaterialState {
    MaterialParameters parameters;
    uint32_t binding{};
    std::array<float, 4> controls{};
};

inline std::optional<RoomEnvironmentMaterialState> read_room_environment_material(
    const native_models::EvaluatedModel& evaluated, U wrapper) {
    U materials{}, name{};
    uint16_t shapes{}, count{};
    if (evaluated.bone_count != 1 || !read(shapes, evaluated.resource + 106) || shapes != 1 ||
        !read(count, evaluated.resource + 108) || count != 1 ||
        !read(materials, wrapper + 0x120) || !materials) return {};
    const auto visibility = native_models::read_visibility(wrapper, evaluated.resource, shapes);
    const auto parameters = material_parameters(materials);
    if (!visibility || !visibility->visible(0) || !parameters || parameters->count <= 36 ||
        !read(name, parameters->resource + 8) || !material_name(name, "mEnv")) return {};

    RoomEnvironmentMaterialState state{*parameters};
    auto& values = state.controls;
    constexpr std::array<std::string_view, 3> keys{"const_float0", "const_float1", "const_float2"};
    for (size_t slot = 0; slot < 4; ++slot) {
        const auto texture = native_furniture_source::active_texture(materials, slot);
        std::array<char, 64> label{};
        if (!texture || !read(name, texture + 0x60)) return {};
        const auto index = native_scene::room_environment::texture_index(
            native_furniture_source::room_texture_name(name, label));
        if (!index) return {};
        state.binding |= uint32_t(*index) << (8 * slot);
    }
    for (size_t i = 0; i < keys.size(); ++i) {
        if (!read_material_parameter(values[i], parameters->records + 32 * (34 + i), parameters->values,
                                     keys[i], 12, uint16_t(136 + 4 * i)) || !(values[i] >= 0 && values[i] <= 1))
            return {};
    }
    if (!read_material_parameter(values[3], parameters->records + 32 * 13, parameters->values,
                                 "material_emission_intensity", 12, 52) ||
        !std::isfinite(values[3]) || values[3] < 0) return {};
    return state;
}

inline std::optional<AssetPose> find_room_environment(const native_models::EvaluatedModel& evaluated, U wrapper) {
    const auto state = read_room_environment_material(evaluated, wrapper);
    if (!state) return {};
    AssetPose pose{};
    if (!read_asset_world(evaluated, pose.transform, pose.palette, false)) return {};
    const auto reference = native_furniture_source::room_environment_reference(evaluated.name(), state->binding);
    if (!reference) return {};
    pose.mesh = *reference;
    pose.instance_parameters = state->controls;
    return pose;
}

struct TelevisionProgram {
    uint64_t signature;
    uint32_t count, ordinal;
    bool operator==(const TelevisionProgram&) const = default;
};
struct TelevisionFrame {
    U id = UINT64_MAX;
    TelevisionProgram program{};
    bool conflict = false;
};
inline std::array<TelevisionFrame, frames.size()> television_frames;

inline std::optional<TelevisionProgram> television_program_texture(U texture) {
    namespace tv = native_scene::television_program;
    U name{}, directory{}, table{};
    uint32_t count{};
    std::array<char, 64> label{};
    if (!texture || !read(name, texture + 0x60) || !read(directory, texture + 0x68) || !directory ||
        !read(count, directory + 4) || !count || count > tv::max_frames ||
        !read(table, directory + 8) || !table) return {};
    const auto frame = tv::frame_number(native_furniture_source::room_texture_name(name, label));
    if (!frame || *frame >= count) return {};
    struct Cache { U directory; uint64_t epoch, signature; };
    static thread_local Cache cache{};
    const auto epoch = native_furniture_source::television_program_epoch.load(std::memory_order_relaxed);
    if (cache.directory != directory || cache.epoch != epoch) {
        std::array<uint64_t, tv::max_frames> hashes{};
        for (uint32_t slot = 0; slot < count; ++slot) {
            U image{}, parent{};
            uint32_t magic{}, width{}, height{}, encoding{};
            if (!read(image, table + slot * sizeof(U)) || !image || !read(magic, image) || magic != 0x49545242 ||
                !read(parent, image + 0x68) || parent != directory ||
                !read(width, image + 0x24) || width != tv::width || !read(height, image + 0x28) || height != tv::height ||
                !read(encoding, image + 0x1c) || encoding != 0x1a06 || !read(name, image + 0x60)) return {};
            const auto ordinal = tv::frame_number(native_furniture_source::room_texture_name(name, label));
            if (!ordinal || *ordinal >= count || hashes[*ordinal]) return {};
            hashes[*ordinal] = native_furniture_source::texture_fingerprint(image);
            if (!hashes[*ordinal]) return {};
        }
        uint64_t signature = tv::initial_signature;
        for (uint32_t i = 0; i < count; ++i) signature = tv::include_frame(signature, hashes[i]);
        if (!signature) return {};
        cache = {directory, epoch, signature};
    }
    return TelevisionProgram{cache.signature, count, *frame};
}

inline void observe_television_program(const native_models::EvaluatedModel& model, U wrapper, U component,
                                       U assembly, U base, U id) {
    // The program actor retains both the on-air and queued material animation. Its playback rate
    // is set to zero before the queued program is admitted to air.
    U actor{}, type{}, owner{}, animation{}, bound_assembly{}, materials{}, label{};
    uint16_t count{};
    float rate{};
    if (!component || !assembly || !base || !read(actor, component + 0x48) || !actor ||
        !read(type, actor) || type != base + 0x4809de8 || !read(owner, actor + 0x60) || owner != component ||
        !read(animation, component + 0x1138) || !animation ||
        !read(bound_assembly, animation + 0xa0) || bound_assembly != assembly ||
        !read(rate, animation + 0xa8) || !(rate > 0.f && rate <= 8.f) ||
        !read(count, model.resource + 108) || count != 1 || !read(materials, wrapper + 0x120) || !materials) return;
    const auto parameters = material_parameters(materials);
    if (!parameters || !read(label, parameters->resource + 8) || !material_name(label, "mTv")) return;
    const auto program = television_program_texture(native_furniture_source::active_texture(materials, 0));
    if (!program) return;
    std::lock_guard guard(lock);
    auto& frame = television_frames[id % television_frames.size()];
    if (frame.id > id && frame.id != UINT64_MAX) return;
    if (frame.id != id) frame = {id, *program};
    else frame.conflict |= frame.program != *program;
}

inline std::optional<PoweredTelevision> television_power(const native_models::EvaluatedModel& model, U wrapper,
                                                         std::array<uint64_t, 2> remakes) {
    if (!native_scene::television_program::model(model.name())) return {};
    U shapes{}, materials{};
    uint16_t count{}, shape_count{};
    if (!read(shapes, model.resource + 40) || !shapes || !read(materials, wrapper + 0x120) || !materials ||
        !read(count, model.resource + 108) || count > 8 || !read(shape_count, model.resource + 106) ||
        !shape_count || shape_count > 8) return {};
    for (uint16_t shape = 0; shape < shape_count; ++shape) {
        uint32_t magic{};
        uint16_t material{};
        const auto resource = shapes + shape * 96;
        if (!read(magic, resource) || magic != 0x50485346 || !read(material, resource + 82) || material >= count)
            continue;
        const auto parameters = material_parameters(materials + material * 0x80);
        U label{};
        if (!parameters || !read(label, parameters->resource + 8) || !material_name(label, "mTv")) continue;
        float intensity{};
        if (parameters->count <= 13 || !read_material_parameter(intensity, parameters->records + 32 * 13,
            parameters->values, "material_emission_intensity", 12, 52) || !(intensity > 0.f && intensity <= 8.f) ||
            native_furniture_source::active_texture(materials + material * 0x80, 0)) return {};
        const auto visibility = native_models::read_visibility(wrapper, model.resource, shape_count);
        if (visibility && visibility->visible(shape))
            return PoweredTelevision{std::string(model.name()), remakes, model.bone_count, shape, intensity};
    }
    return {};
}

inline std::array<float, 4> museum_water_offsets(U material) {
    constexpr std::array<float, 4> identity{1, 1, 1, 1};
    const auto parameters = material_parameters(material);
    native_scene::TextureSrt first{}, second{};
    if (!parameters || parameters->count <= 64 ||
        !read_material_parameter(first, parameters->records + 32 * 63, parameters->values, "tex_srt0", 30, 388) ||
        !read_material_parameter(second, parameters->records + 32 * 64, parameters->values, "tex_srt1", 30, 412))
        return identity;
    const auto uv0 = native_scene::axis_aligned_texture_transform(first);
    const auto uv1 = native_scene::axis_aligned_texture_transform(second);
    if (!uv0 || !uv1 || (*uv0)[0] != 1.f || (*uv0)[1] != 1.f || (*uv1)[0] != 1.f || (*uv1)[1] != 1.f)
        return identity;
    // The material animation changes translation only. The viewer uses one as the zero-offset value.
    return {1.f + (*uv0)[2], 1.f + (*uv0)[3], 1.f + (*uv1)[2], 1.f + (*uv1)[3]};
}

inline std::vector<AssetPose> find_museum_water(const native_models::EvaluatedModel& model, U wrapper, U heap,
                                              const native_scene::museum_rooms::Water& water) {
    uint16_t shape_count{};
    U shapes{};
    if (model.bone_count != 1 || !read(shape_count, model.resource + 106) || !shape_count || shape_count > 32 ||
        !read(shapes, model.resource + 40) || !shapes) return {};
    const auto visible = native_models::read_visibility(wrapper, model.resource, shape_count);
    const uint32_t active = visible ? visible->shapes.front() & water.shape_mask : 0;
    if (!active) return {};

    AssetPose root{};
    if (!read_asset_world(model, root.transform, root.palette, false)) return {};
    root.scene_heap = heap;
    root.scene_parent = scene_heap_parent(heap);
    std::vector<AssetPose> result;
    auto add = [&](uint32_t mask, std::array<float, 4> offsets) {
        const auto reference = native_furniture_source::model_reference(water.model, 1, {}, true, mask);
        if (!reference) return;
        result.push_back(root);
        result.back().mesh = *reference;
        result.back().instance_parameters = offsets;
    };

    U materials{};
    uint16_t material_count{};
    std::array<uint32_t, 64> masks{};
    if (!read(materials, wrapper + 0x120) || !materials || !read(material_count, model.resource + 108) ||
        !material_count || material_count > masks.size()) {
        add(active, {1, 1, 1, 1});
        return result;
    }
    uint32_t ungrouped = 0;
    for (uint16_t shape = 0; shape < shape_count; ++shape) {
        const uint32_t bit = 1u << shape;
        if (!(active & bit)) continue;
        uint16_t material{};
        if (!read(material, shapes + 96 * shape + 82) || material >= material_count) ungrouped |= bit;
        else masks[material] |= bit;
    }
    for (uint16_t material = 0; material < material_count; ++material)
        if (masks[material]) add(masks[material], museum_water_offsets(materials + 0x80 * material));
    if (ungrouped) add(ungrouped, {1, 1, 1, 1});
    return result;
}

inline std::optional<std::array<float, 4>> find_furnishing_texture_motion(
    const native_scene::FurnishingTextureMotionProfile& profile, const native_models::EvaluatedModel& model, U wrapper) {
    U shapes{}, materials{}, label{};
    uint16_t shape_count{}, material_count{}, slot{};
    uint32_t magic{};
    if (model.bone_count != profile.bones || !read(shape_count, model.resource + 106) || shape_count != profile.shapes ||
        !read(shapes, model.resource + 40) || !shapes || !read(material_count, model.resource + 108) ||
        !read(materials, wrapper + 0x120) || !materials) return {};
    const auto shape = shapes + 96 * profile.shape;
    if (!read(magic, shape) || magic != 0x50485346 || !read(label, shape + 8) ||
        !material_name(label, profile.section) || !read(slot, shape + 82) || slot >= material_count) return {};
    const auto parameters = material_parameters(materials + 0x80 * slot);
    if (!parameters || !read(label, parameters->resource + 8) || !material_name(label, profile.material)) return {};
    native_scene::TextureSrt transform{};
    for (uint16_t i = 0; i < parameters->count; ++i) {
        if (read_material_parameter(transform, parameters->records + 32 * i, parameters->values, "tex_srt0", 30))
            return native_scene::furnishing_uv_transform(transform, profile.motion);
    }
    return {};
}

// Reads the live RGB of a field structure's runtime TEV color (field_material_tint.h).
inline std::optional<std::array<float, 4>> find_field_material_tint(
    const native_scene::field_material_tint::Profile& profile, U resource, U wrapper) {
    U materials{}, label{};
    uint16_t material_count{};
    if (!read(material_count, resource + 108) || !material_count || material_count > 64 ||
        !read(materials, wrapper + 0x120) || !materials) return {};
    for (uint16_t slot = 0; slot < material_count; ++slot) {
        const auto parameters = material_parameters(materials + 0x80 * slot);
        if (!parameters || !read(label, parameters->resource + 8) || !material_name(label, profile.material)) continue;
        std::array<float, 4> color{};
        for (uint16_t i = 0; i < parameters->count; ++i) {
            if (!read_material_parameter(color, parameters->records + 32 * i, parameters->values, profile.parameter, 15))
                continue;
            if (!std::ranges::all_of(color, [](float value) { return value >= 0.f && value <= 1.f; })) return {};
            color[3] = 1.f;
            return color;
        }
        return {};
    }
    return {};
}

inline std::optional<AssetPose> find_asset_pose(const native_models::EvaluatedModel& evaluated, U wrapper, bool field) {
    if (!native_furniture_source::enabled() || evaluated.bone_count > 256) return {};
    if (native_scene::room_environment::model(evaluated.name())) return find_room_environment(evaluated, wrapper);
    const auto* tree = field ? native_scene::interactive_tree(evaluated.name()) : nullptr;
    uint32_t shape_mask = 0;
    if (field && (native_scene::field_model_visibility(evaluated.name()) ||
                  !native_scene::museum_rooms::archive(evaluated.name()).empty())) {
        uint16_t shapes{};
        if (!read(shapes, evaluated.resource + 106) || !shapes || shapes > 32) return {};
        const auto visible = native_models::read_visibility(wrapper, evaluated.resource, shapes);
        if (!visible || !visible->shapes.front()) return {};
        shape_mask = visible->shapes.front();
        if (tree && shape_mask == (UINT32_MAX >> (32 - shapes))) shape_mask = 0;
    }
    AssetPose pose{};
    pose.seasonal_foliage = tree && tree->graded;
    if (evaluated.name() == native_scene::field_feather_model) {
        pose.foliage_v = feather_palette_row(wrapper);
        if (!field || !pose.foliage_v) return {};
    }
    if (!read_asset_world(evaluated, pose.transform, pose.palette, evaluated.bone_count > 1)) return {};
    const auto remakes = native_furniture_source::active_remakes(wrapper, evaluated.resource);
    const auto reference = native_furniture_source::model_reference(evaluated.name(), evaluated.bone_count,
                                                                  remakes, field, shape_mask);
    if (!reference) return {};
    pose.mesh = *reference;
    if (field)
        if (const auto* tint = native_scene::field_material_tint::profile(evaluated.name()))
            if (const auto live = find_field_material_tint(*tint, evaluated.resource, wrapper))
                pose.instance_parameters = *live;
    if (const auto binding = find_animated_texture_binding(evaluated, wrapper))
        if (const auto animated = native_furniture_source::animated_texture_reference(
                evaluated.name(), evaluated.bone_count, *reference, *binding)) pose.mesh = *animated;
    if (!field)
        if (const auto* profile = native_scene::furnishing_visibility::profile(evaluated.name())) {
            uint16_t shapes{};
            if (evaluated.bone_count != profile->bones ||
                !read(shapes, evaluated.resource + 106) || shapes != profile->shapes) return {};
            const auto visibility = native_models::read_visibility(wrapper, evaluated.resource, shapes);
            if (!visibility || !visibility->shapes.front()) return {};
            const auto mask = visibility->shapes.front();
            if (mask != (1u << shapes) - 1) {
                const auto masked = native_scene::furnishing_visibility::reference(pose.mesh, mask);
                if (!masked) return {};
                pose.mesh = *masked;
            }
        }
    if (shape_mask && native_scene::event_field_model(evaluated.name())) {
        attach_event_emission_motion(pose, evaluated, wrapper, shape_mask);
    } else if (!field && evaluated.name().starts_with("Ftr")) {
        if (const auto* profile = native_scene::furnishing_texture_motion_profile(evaluated.name()))
            pose.instance_parameters = find_furnishing_texture_motion(*profile, evaluated, wrapper)
                .value_or(native_scene::identity_furnishing_uv(profile->motion));
        pose.surface_emission = find_furniture_emission_motion(evaluated, wrapper);
        pose.television = television_power(evaluated, wrapper, remakes);
    }
    return pose;
}

inline std::optional<AssetPose> find_construction_snow(const native_models::EvaluatedModel& model, U wrapper) {
    U shapes{}, materials{};
    uint16_t shape_count{}, material_count{};
    if (!read(shapes, model.resource + 40) || !shapes || !read(materials, model.resource + 56) || !materials ||
        !read(shape_count, model.resource + 106) || !shape_count || shape_count > 32 ||
        !read(material_count, model.resource + 108) || !material_count || material_count > 96) return {};

    std::optional<uint16_t> snow;
    for (uint16_t i = 0; i < material_count; ++i) {
        const U material = materials + 168 * i;
        uint32_t magic{};
        U name{};
        if (read(magic, material) && magic == 0x54414d46u && read(name, material + 8) &&
            material_name(name, "mWinterSnow")) {
            snow = i;
            break;
        }
    }
    if (!snow) return {};
    const auto visible = native_models::read_visibility(wrapper, model.resource, shape_count);
    if (!visible) return {};
    uint32_t mask = 0;
    for (uint16_t i = 0; i < shape_count; ++i) {
        if (!visible->visible(i)) continue;
        const U shape = shapes + 96 * i;
        uint32_t magic{};
        uint16_t material{};
        if (read(magic, shape) && magic == 0x50485346u && read(material, shape + 82) && material == *snow)
            mask |= 1u << i;
    }
    if (!mask) return {};

    AssetPose pose{};
    if (!read_asset_world(model, pose.transform, pose.palette, model.bone_count > 1)) return {};
    const auto reference = native_furniture_source::model_reference(model.name(), model.bone_count, {}, true, mask);
    if (!reference) return {};
    pose.mesh = *reference;
    return pose;
}

inline std::optional<std::array<float, 4>> countdown_material_state(U material, bool animated_mask) {
    const auto parameters = material_parameters(material);
    if (!parameters || parameters->count < 3) return {};
    native_scene::TextureSrt transform{};
    const auto param = parameters->records + 32 * (parameters->count - (animated_mask ? 2 : 3));
    if (!read_material_parameter(transform, param, parameters->values, animated_mask ? "tex_srt1" : "tex_srt0", 30))
        return {};
    const auto uv = native_scene::axis_aligned_texture_transform(transform);
    if (!uv || !animated_mask) return uv;

    // The circle animates only the mask's horizontal offset and its glow color.
    std::array<float, 4> glow{};
    if ((*uv)[0] != 1 || (*uv)[1] != 1 || (*uv)[3] != 0 || parameters->count <= 52 ||
        !read_material_parameter(glow, parameters->records + 32 * 52, parameters->values, "const_color0", 15) || glow[3] != 1 ||
        !std::ranges::all_of(glow, [](float value) { return std::isfinite(value); })) return {};
    return std::array{(*uv)[2], glow[0], glow[1], glow[2]};
}

inline std::vector<AssetPose> find_countdown(const native_models::EvaluatedModel& model, U wrapper) {
    const auto visible = native_models::read_visibility(wrapper, model.resource, native_scene::countdown_sections);
    U shapes{}, materials{};
    uint16_t material_count{};
    Affine transform{};
    std::vector<NativeSceneLiveBone> unused;
    if (!visible || model.bone_count != 1 || !read(shapes, model.resource + 40) || !shapes ||
        !read(materials, wrapper + 0x120) || !materials || !read(material_count, model.resource + 108) ||
        material_count != native_scene::countdown_sections || !read_asset_world(model, transform, unused, false)) return {};
    std::vector<AssetPose> sections;
    for (uint32_t i = 0; i < native_scene::countdown_sections; ++i) {
        if (!visible->visible(i)) continue;
        uint16_t slot{};
        if (!read(slot, shapes + 96 * i + 82) || slot >= material_count) continue;
        const auto state = countdown_material_state(materials + 0x80 * slot, native_scene::countdown_animated_mask(i));
        if (!state) continue;
        if (const auto reference = native_furniture_source::countdown_reference(i)) {
            AssetPose pose{*reference, transform, {}};
            pose.instance_parameters = *state;
            sections.push_back(std::move(pose));
        }
    }
    return sections;
}
#endif

inline bool copy_pose(const native_models::EvaluatedModel& evaluated, Pose& pose) {
    const auto& model = *pose.model;
    if (model.bindings.empty()) {
        WorldColumns root{};
        native_capture::copy(root.data(), evaluated.root, sizeof(root));
        return world_affine(root, pose.transform);
    }

    std::vector<WorldColumns> source(model.bones);
    if (!native_capture::read_metadata(source.data(), evaluated.root, source.size() * sizeof(WorldColumns)) ||
        !world_affine(source.front(), pose.transform)) return false;
    pose.palette.reserve(model.bindings.size());
    for (const auto& bind : model.bindings) {
        Affine world{};
        if (bind.bone >= source.size() || !world_affine(source[bind.bone], world)) return false;
        NativeSceneLiveBone matrix{};
        for (size_t row = 0; row < 3; ++row)
            for (size_t col = 0; col < 4; ++col) {
                double value = col == 3 ? world[4 * row + 3] : 0;
                for (size_t k = 0; k < 3; ++k)
                    value += double(world[4 * row + k]) * bind.inverse[4 * k + col];
                matrix.model[4 * row + col] = static_cast<float>(value);
            }
        if (!std::ranges::all_of(matrix.model, [](float value) { return std::isfinite(value); })) return false;
        pose.palette.push_back(matrix);
    }
    return true;
}

inline std::optional<Pose> find_pose(const native_models::EvaluatedModel& evaluated, std::span<const RoomModel> models) {
    const auto name = evaluated.name();
    const auto model = std::ranges::lower_bound(models, name, {}, &RoomModel::name);
    if (model == models.end() || model->name != name || model->bones != evaluated.bone_count) return std::nullopt;
    Pose pose{&*model, evaluated.resource, {}, {}};
    if (!copy_pose(evaluated, pose)) return std::nullopt;
    return pose;
}

using native_models::read_visibility;

#ifdef NX_LIVE_FURNITURE
inline std::optional<AssetPose> find_island_flag(const native_models::EvaluatedModel& model, U wrapper) {
    using namespace native_scene::asset_channel;
    if (!native_furniture_source::enabled() || model.bone_count != island_flag_bones(model.name())) return {};
    uint16_t count{};
    U table{};
    if (!read(count, model.resource + 106) || !read(table, model.resource + 40) || !table) return {};
    const auto visibility = read_visibility(wrapper, model.resource, count);
    if (!visibility) return {};
    for (uint16_t index = 0; index < count; ++index) {
        if (!visibility->visible(index)) continue;
        const U shape = table + index * 96;
        U name{};
        uint16_t material{};
        std::array<char, 64> label{};
        if (!read(name, shape + 8) || native_furniture_source::room_texture_name(name, label) != island_flag_shape ||
            !read(material, shape + 82)) continue;
        const auto texture = native_furniture_source::active_design(wrapper, model.resource, material,
                                                                    "mMyDesign", "mMyDesign_Alb");
        const auto reference = native_design_source::flag_reference(texture, model.name(), model.bone_count);
        AssetPose pose{};
        if (!reference || !read_asset_world(model, pose.transform, pose.palette, true)) return {};
        pose.mesh = *reference;
        return pose;
    }
    return {};
}

inline bool field_marker(const native_models::EvaluatedModel& model) {
    uint16_t shapes{}, materials{}, slot{};
    U shape_table{}, material_table{}, name{};
    std::array<char, 64> label{};
    return read(shapes, model.resource + 106) && shapes == 1 &&
           read(materials, model.resource + 108) && materials == 1 &&
           read(shape_table, model.resource + 40) && shape_table &&
           read(slot, shape_table + 82) && slot == 0 &&
           read(material_table, model.resource + 56) && material_table &&
           read(name, material_table + 8) && native_furniture_source::room_texture_name(name, label) == "mDummy";
}

inline std::optional<AssetPose> find_design_easel(const native_models::EvaluatedModel& model, U wrapper) {
    if (model.bone_count != 1 || !native_furniture_source::enabled()) return {};
    uint16_t count{};
    U table{};
    if (!read(count, model.resource + 106) || count != 2 || !read(table, model.resource + 40) || !table) return {};
    const auto visibility = read_visibility(wrapper, model.resource, count);
    if (!visibility || !visibility->visible(1)) return {};
    uint16_t material{};
    if (!read(material, table + 96 + 82)) return {};
    const auto texture = native_furniture_source::active_design(wrapper, model.resource, material,
                                                                "mReFabric", "mReFabric_Alb");
    const auto reference = native_design_source::easel_reference(texture, visibility->shapes[0]);
    AssetPose pose{};
    if (!reference || !read_asset_world(model, pose.transform, pose.palette, false)) return {};
    pose.mesh = *reference;
    return pose;
}

inline bool furniture_actor(U component, U base) {
    constexpr U furniture_type = 0x48a4a78;
    U actor{}, type{};
    return component && base && read(actor, component + 0x48) && actor &&
           read(type, actor) && type == base + furniture_type;
}

inline bool island_building(std::string_view name) {
    return name == "StrcAirPortA00" || name == "StrcOfficeA00Build" || name == "StrcOfficeA01" ||
           name == "StrcMarketA01" || name == "StrcMarketA02";
}

inline bool mannequin_assembly(U wrapper, U assembly, std::span<const std::string_view> stand_names) {
    U entries{};
    int32_t count{};
    if (!assembly || !read(count, assembly + 0x30) || count < 2 || count > 32 ||
        !read(entries, assembly + 0x38) || !entries) return false;
    for (int32_t i = 0; i < count; ++i) {
        U entry{}, sibling{}, resource{}, name{};
        uint32_t tag{};
        std::array<char, 64> label{};
        if (read(entry, entries + i * 8) && entry && read(sibling, entry) && sibling && sibling != wrapper &&
            read(resource, sibling + 0xd8) && resource && read(tag, resource) && tag == 0x4c444d46u &&
            read(name, resource + 8)) {
            const auto part = native_furniture_source::room_texture_name(name, label);
            if (std::ranges::find(stand_names, part) != stand_names.end()) return true;
        }
    }
    return false;
}

inline std::optional<AssetPose> find_clothing_display(const native_models::EvaluatedModel& model, U wrapper,
                                                       U assembly, const native_scene::asset_channel::OutfitMaterial& fabric) {
    using namespace std::literals;
    constexpr std::array tops{"FtrHangerTops"sv, "FtrTorsoTops"sv, "FtrTorsoTopsPants"sv};
    constexpr std::array bottoms{"FtrHangerBottoms"sv, "FtrTorsoBottoms"sv, "FtrTorsoBottomsPants"sv};
    constexpr std::array caps{"FtrHangerCap"sv, "FtrTorsoCap"sv, "FtrHangerCapFullface"sv,
                              "FtrHangerCapMask"sv, "FtrHangerCapOrnament"sv};
    const std::span<const std::string_view> stands = fabric.material == "mTops" ? std::span{tops} :
        fabric.material == "mBottoms" ? std::span{bottoms} : std::span<const std::string_view>{caps};
    // In a sock display the garment and hanger are sections of the same model.
    if (model.bone_count != 1 || (fabric.material != "mSocks" && !mannequin_assembly(wrapper, assembly, stands))) return {};
    uint16_t shape_count{}, material_count{};
    U shapes{}, materials{};
    if (!read(shape_count, model.resource + 106) || !shape_count || shape_count > 32 ||
        !read(material_count, model.resource + 108) || !material_count || material_count > 32 ||
        !read(shapes, model.resource + 40) || !shapes || !read(materials, wrapper + 0x120) || !materials) return {};
    const auto visibility = read_visibility(wrapper, model.resource, shape_count);
    if (!visibility) return {};
    uint32_t mask{};
    std::array<uint64_t, 2> textures{};
    for (uint16_t index = 0; index < shape_count; ++index) {
        if (!visibility->visible(index)) continue;
        const auto shape = shapes + index * 96;
        uint16_t slot{};
        U header{}, name{};
        uint32_t tag{};
        if (!read(slot, shape + 82) || slot >= material_count) return {};
        const U material = materials + slot * 0x80;
        if (!read(header, material) || !read(tag, header) || tag != 0x54414d46 || !read(name, header + 8)) return {};
        std::array<char, 64> label{};
        const auto active = native_furniture_source::room_texture_name(name, label);
        if (active == "mShadow" || active == "mCapVis") continue;
        mask |= 1u << index;
        if (active != fabric.material) continue;
        const auto bound = native_furniture_source::active_texture_digests(material, header, {fabric.albedo, fabric.opacity});
        if (!bound[0] || (!fabric.opacity.empty() && !bound[1]) || (textures[0] && textures != bound)) return {};
        textures = bound;
    }
    AssetPose pose{};
    if (!textures[0] || !read_asset_world(model, pose.transform, pose.palette, false)) return {};
    const auto reference = native_furniture_source::clothing_display_reference(model.name(), mask, textures);
    if (!reference) return {};
    pose.mesh = *reference;
    return pose;
}

inline std::optional<AssetPose> find_mannequin_shirt(const native_models::EvaluatedModel& model, U wrapper) {
    if (model.bone_count != 18) return {};
    const auto visibility = read_visibility(wrapper, model.resource, 1);
    if (!visibility || !visibility->visible(0)) return {};
    const auto texture = native_furniture_source::active_shirt_design(wrapper, model.resource);
    // The display owns a shirt model and a design binding without an equipped item.
    const auto reference = native_design_source::shirt_reference(texture, 0, model.bone_count);
    AssetPose pose{};
    if (!reference || !read_asset_world(model, pose.transform, pose.palette, true)) return {};
    pose.mesh = *reference;
    return pose;
}

inline std::optional<RoomShellPose> find_surfaces(const native_models::EvaluatedModel& model, U wrapper,
                                                  bool localized = false) {
    const U resource = model.resource;
    uint16_t shapes{}, materials{};
    U shape_table{}, material_table{};
    if (model.bone_count > 256 || !read(shapes, resource + 106) || !read(materials, resource + 108) ||
        !materials || materials > 64 || !read(shape_table, resource + 40) || !shape_table ||
        !read(material_table, wrapper + 0x120) || !material_table) return {};
    const auto visible = read_visibility(wrapper, resource, shapes);
    RoomShellPose pose{};
    if (!visible || !read_asset_world(model, pose.transform, pose.palette, model.bone_count > 1)) return {};
    const auto name = model.name();
    const bool wall = name.starts_with("RoomMdlWall") || name.starts_with("RoomMdlWindow") ||
                      name.starts_with("RoomMdlCurtain");
    for (uint16_t index = 0; index < shapes; ++index) {
        if (!visible->visible(index)) continue;
        const U shape = shape_table + index * 96;
        uint32_t magic{};
        uint16_t material_index{};
        if (!read(magic, shape) || magic != 0x50485346 ||
            !read(material_index, shape + 82) || material_index >= materials) continue;
        const U material = material_table + material_index * 0x80;
        U header{}, label{};
        if (!read(header, material) || !read(magic, header) || magic != 0x54414d46 || !read(label, header + 8))
            continue;
        std::array<char, 64> mat_name{}, finish_name{};
        const auto mat = native_furniture_source::room_texture_name(label, mat_name);
        if (localized) {
            const auto albedo = native_scene::asset_channel::localized_sign_albedo(mat);
            if (albedo.empty()) continue;
            const auto color = native_furniture_source::active_texture_digests(material, header, {albedo, {}})[0];
            const auto mesh = native_furniture_source::localized_sign_reference(name, model.bone_count, index, color);
            if (mesh) pose.surfaces.push_back({*mesh, false, index});
            continue;
        }
        if (mat.empty() || mat == "mOutside" || mat == "mShadow" || mat == "mDummyCeling" || mat == "mSoftMesh")
            continue;
        const auto finish = native_furniture_source::active_room_finish(material, header, finish_name);
        if (!finish) continue;
        const auto mesh = native_furniture_source::room_surface_reference(name, model.bone_count, index, *finish);
        const bool entrance_wall = name.starts_with("RoomMdlEntrance") && mat == "mDummyWall";
        // This landing is the inward-facing surround and soffit. The separate room floor stays visible.
        const bool standard_entrance = name == "RoomMdlEntranceNml2m" || name == "RoomMdlEntranceNml4m";
        const bool entrance_surround = standard_entrance && mat == "mDummyLanding";
        if (mesh) pose.surfaces.push_back({*mesh, wall || entrance_wall || entrance_surround, index});
    }
    if (localized && pose.surfaces.empty()) return {};
    return pose;
}

struct VillagerExpressionTexture { uint32_t offset{}; U directory{}; };

inline VillagerExpressionTexture villager_expression_texture(U resource, U info, std::string_view prefix,
                                                             bool include_neutral) {
    constexpr auto limit = native_scene::asset_channel::VillagerMouthBindings::offset_limit;
    if (info <= resource || info - resource >= limit) return {};
    U directory = 0, label = 0;
    uint16_t size = 0;
    std::array<char, 16> name{};
    if (!read(directory, info + 0x68) || directory <= resource ||
        !read(label, info + 0x60) || !read(size, label) || size <= prefix.size() || size >= name.size() ||
        !native_capture::read_metadata(name.data(), label + 2, size)) return {};
    const std::string_view texture(name.data(), size);
    if (!texture.starts_with(prefix)) return {};
    const auto selector = texture.substr(prefix.size());
    if ((!include_neutral && selector == "0") || selector.find_first_not_of("0123456789") != selector.npos) return {};
    return {static_cast<uint32_t>(info - resource), directory};
}

inline U villager_expression(U resource, U material, std::string_view prefix, size_t slot = 0,
                             bool include_neutral = false) {
    return villager_expression_texture(resource, native_furniture_source::active_texture(material, slot),
                                       prefix, include_neutral).offset;
}

inline bool stream_villager_mouth_bindings() {
    static const bool requested = [] {
        const auto* setting = std::getenv("NX_NATIVE_SCENE_VILLAGER_MOUTH_BINDINGS");
        return setting && std::string_view(setting) == "1";
    }();
    return requested;
}

inline std::optional<native_scene::asset_channel::VillagerMouthBindings> villager_mouth_bindings(
    U resource, U material, U header) {
    constexpr std::array<std::string_view, 3> roles{"mMouth_Alb.", "mMouth_Nrm.", "mMouth_Mix."};
    uint8_t texture_count = 0;
    if (!read(texture_count, header + 157) || texture_count < roles.size()) return {};

    std::array<U, roles.size()> active{};
    std::array<VillagerExpressionTexture, roles.size()> textures{};
    for (size_t slot = 0; slot < roles.size(); ++slot) {
        active[slot] = native_furniture_source::active_texture(material, slot);
        textures[slot] = villager_expression_texture(resource, active[slot], roles[slot], true);
        if (!textures[slot].offset || textures[slot].directory != textures[0].directory) return {};
    }
    // An evaluated change during the read must leave the legacy request available.
    for (size_t slot = 0; slot < roles.size(); ++slot)
        if (active[slot] != native_furniture_source::active_texture(material, slot)) return {};

    const native_scene::asset_channel::VillagerMouthBindings bindings{
        textures[0].offset, textures[1].offset, textures[2].offset};
    return bindings.valid() ? std::optional{bindings} : std::nullopt;
}

inline std::optional<VillagerPose> find_villager_pose(const native_models::EvaluatedModel& model, U wrapper,
                                                      bool attachment) {
    const auto* special_outfit = native_scene::asset_channel::special_outfit_model(model.name());
    const bool outfit = special_outfit || native_scene::asset_channel::villager_outfit_model(model.name());
    if (!native_furniture_source::enabled() || model.bone_count > 256 ||
        !(attachment || outfit || native_scene::asset_channel::npc_body_model(model.name()))) return {};
    const U resource = model.resource;
    uint16_t shapes = 0, materials = 0;
    U shapes_table = 0, materials_table = 0;
    if (!read(shapes, resource + 106) || !read(materials, resource + 108) || !materials || materials > 64 ||
        !read(shapes_table, resource + 40) || !shapes_table ||
        !read(materials_table, wrapper + 0x120) || !materials_table) return {};
    const auto visible = read_visibility(wrapper, resource, shapes);
    if (!visible) return {};
    VillagerPose pose{};
    if (!read_asset_world(model, pose.transform, pose.palette, true)) return {};
    if (special_outfit) {
        std::ranges::copy(model.name().substr(special_outfit->model_prefix.size(), 3), pose.species.begin());
        pose.special_outfit = true;
    } else if (native_scene::asset_channel::special_npc_model(model.name())) {
        std::ranges::copy(model.name().substr(5, 3), pose.species.begin());
    }
    for (uint16_t index = 0; index < shapes; ++index) {
        if (!visible->visible(index)) continue;
        const U shape = shapes_table + index * 96;
        uint16_t material_index = 0, length = 0;
        uint32_t magic = 0;
        U header = 0, label = 0;
        std::array<char, 32> name{};
        if (!read(magic, shape) || magic != 0x50485346 ||
            !read(material_index, shape + 82) || material_index >= materials) continue;
        const U material = materials_table + material_index * 0x80;
        if (!read(header, material) || !read(magic, header) || magic != 0x54414d46 ||
            !read(label, header + 8) || !read(length, label) || !length || length >= name.size() ||
            !native_capture::read_metadata(name.data(), label + 2, length)) continue;
        const std::string_view mat(name.data(), length);
        // The evaluated shape list controls whether covered NPC hair and ears are visible.
        if (mat == "mOutside" || mat == "mShadow" || mat == "mWinterSnow" ||
            (mat == "mCapVis" && (outfit || attachment))) continue;
        if (attachment) {
            uint64_t remake = 0;
            if (mat == "mReBody" || mat == "mReFabric") {
                const auto active = native_furniture_source::active_remakes(wrapper, resource);
                remake = active[mat == "mReFabric"];
                if (!remake) continue;
            }
            if (auto request = native_furniture_source::villager_reference(model.name(), model.bone_count, index, remake))
                pose.sections.push_back(*request);
            continue;
        }
        if (outfit) {
            const auto& garment = special_outfit ? *special_outfit : native_scene::asset_channel::special_outfit_materials.front();
            if (mat != garment.material && !(special_outfit && mat == "mSoftmesh")) continue;
            const auto [color, opacity] =
                native_furniture_source::active_texture_digests(material, header, {garment.albedo, garment.opacity});
            if (color && (special_outfit || opacity))
                if (auto request = native_furniture_source::villager_reference(model.name(), model.bone_count,
                                                                               index, color, opacity))
                    pose.sections.push_back(*request);
            continue;
        }
        const auto neutral = native_furniture_source::villager_reference(model.name(), model.bone_count, index, 0);
        if (!neutral) continue;
        if (mat == "mMouth" && native_scene::asset_channel::villager_model(model.name()) &&
            stream_villager_mouth_bindings()) {
            if (const auto bindings = villager_mouth_bindings(resource, material, header)) {
                if (const auto request = native_furniture_source::villager_reference(model.name(), model.bone_count,
                                                                                     index, *bindings)) {
                    pose.sections.push_back(*request);
                    continue;
                }
            }
        }
        U color = 0, mix = 0;
        const bool eyes = mat == "mEye";
        const bool mix_mask = native_scene::asset_channel::npc_face_mix_mask(model.name(), index);
        if (eyes || mat == "mMouth") {
            color = villager_expression(resource, material, eyes ? "mEye_Alb." : "mMouth_Alb.", 0, mix_mask);
            if (mix_mask) mix = villager_expression(resource, material, eyes ? "mEye_Mix." : "mMouth_Mix.", 2, true);
        }
        const auto active = color && (!mix_mask || mix)
            ? native_furniture_source::villager_reference(model.name(), model.bone_count, index, color, mix) : neutral;
        pose.sections.push_back(active.value_or(*neutral));
    }
    return pose.sections.empty() ? std::nullopt : std::optional{std::move(pose)};
}
#endif

inline const MaterialFrame* active_expression(U wrapper, U resource, const MaterialAnimation& animation) {
    U current_resource = 0, materials = 0, header = 0, label = 0, textures = 0, views = 0;
    uint32_t magic = 0;
    uint16_t label_size = 0;
    std::array<char, 8> name{};
    std::array<U, 2> active{};
    if (!read(current_resource, wrapper + 0xd8) || current_resource != resource ||
        !read(materials, wrapper + 0x120) || !materials) return nullptr;
    const U material = materials + animation.material * 0x80;
    if (!read(header, material) || !read(magic, header) || magic != 0x54414d46 ||
        !read(label, header + 8) || !read(label_size, label) || label_size != animation.name.size() ||
        label_size >= name.size() || !native_capture::read_metadata(name.data(), label + 2, label_size) ||
        std::string_view(name.data(), label_size) != animation.name ||
        !read(textures, material + 0x50) || !read(views, material + 0x58) ||
        !read(active[0], textures) || !read(active[1], views) || !active[0] || !active[1]) return nullptr;
    const U archive = resource + animation.archive_offset;
    uint64_t signature = 0;
    if (!read(signature, archive) || signature != 0x58544e42 ||
        !read(magic, archive + 0x20) || magic != 0x2020584e) return nullptr;
    for (const auto& frame : animation.frames) {
        const U info = archive + frame.texture_info;
        std::array<U, 2> bound{};
        if (!read(bound, info + 0x88) || bound != active) continue;
        U directory = 0;
        if (read(magic, info) && magic == 0x49545242 &&
            read(directory, info + 0x68) && directory == archive + 0x20) return &frame;
    }
    return nullptr;
}

using AttachmentOwner = bool (*)(U, U, U, U);
using SceneOwner = U (*)(U, U, U, U);

inline void observe(U wrapper, U component = 0, U assembly = 0, U base = 0,
                    AttachmentOwner attachment_owner = nullptr, SceneOwner scene_owner = nullptr) {
    if (!enabled() && !field_enabled()) return;
    const U id = native_capture::frame();
    if (!native_capture::live::frame_window().contains(id)) return;
    const auto evaluated = native_models::read(wrapper);
    if (!evaluated) return;
#ifdef NX_LIVE_FURNITURE
    if (greenhouse_probe_enabled() && evaluated->name() == native_scene::room_black_vr_model) {
        if (enabled() && native_furniture_source::stream_facilities() && scene_owner) {
            // scene_owner verifies the wrapper, component, assembly and live actor handle.
            const U heap = scene_owner(wrapper, component, assembly, base);
            const U parent = scene_heap_parent(heap);
            U actor{};
            if (parent && read(actor, component + 0x48)) {
                const auto exact = native_scene::read_evaluated_room_black_vr(base, wrapper, actor, native_capture::read_metadata);
                std::lock_guard guard(lock);
                greenhouse_black_vr_history.observe_actor(id, {wrapper, heap, parent, exact});
            }
        }
        return;
    }
    if (evaluated->name() == native_scene::vr_moon_model) {
        observe_vr_moon(*evaluated, wrapper, id);
        return;
    }
    if (evaluated->name() == native_scene::park_cloud_names[0] || evaluated->name() == native_scene::park_cloud_names[1]) {
        const auto kind = evaluated->name() == native_scene::park_cloud_names[0]
            ? native_scene::ParkCloudModel::standard : native_scene::ParkCloudModel::summer;
        observe_park_clouds(*evaluated, wrapper, id, kind);
        return;
    }
    if (evaluated->name() == "SysTVProgramReflector") {
        observe_television_program(*evaluated, wrapper, component, assembly, base, id);
        return;
    }
#endif
    auto room = enabled() ? find_pose(*evaluated, room_models) : std::nullopt;
    auto field = field_enabled() ? find_pose(*evaluated, field_models) : std::nullopt;
    std::array<std::optional<Pose>, no_facility> facilities;
    if (enabled()) {
        const auto name = evaluated->name();
        if (name.starts_with("Idr") || name.starts_with("Npc") || name.starts_with("Ftr"))
            for (size_t i = 0; i < facilities.size(); ++i)
                facilities[i] = find_pose(*evaluated, facility_catalogs[i].models);
    }
#ifdef NX_LIVE_FURNITURE
    std::optional<AssetPose> furniture, facility_asset;
    const bool countdown_model = field_enabled() && native_furniture_source::stream_field() &&
                                 evaluated->name() == native_scene::countdown_board;
    auto countdown = countdown_model ? find_countdown(*evaluated, wrapper) : std::vector<AssetPose>{};
    auto flag = field_enabled() ? find_island_flag(*evaluated, wrapper) : std::nullopt;
    const bool design_easel = evaluated->name() == native_scene::asset_channel::design_easel;
    auto easel = design_easel && scene_owner && scene_owner(wrapper, component, assembly, base)
        ? find_design_easel(*evaluated, wrapper) : std::nullopt;
    constexpr std::string_view torso_stand = "FtrTorsoTops";
    constexpr auto custom_shirt = native_scene::asset_channel::custom_shirt;
    const bool stand = evaluated->name() == torso_stand;
    const bool shirt = evaluated->name() == custom_shirt;
    const std::array custom_siblings{stand ? custom_shirt : torso_stand};
    const bool mannequin = (stand || shirt) && furniture_actor(component, base) && scene_owner &&
        scene_owner(wrapper, component, assembly, base) && mannequin_assembly(wrapper, assembly, custom_siblings);
    auto display = mannequin ? (stand ? find_asset_pose(*evaluated, wrapper, false) :
                                        find_mannequin_shirt(*evaluated, wrapper)) : std::nullopt;
    const auto* fabric = enabled() ? native_scene::asset_channel::clothing_display_model(evaluated->name()) : nullptr;
    if (!display) {
        if (fabric && furniture_actor(component, base) && scene_owner && scene_owner(wrapper, component, assembly, base))
            display = find_clothing_display(*evaluated, wrapper, assembly, *fabric);
    }
    if (easel || display) {
        room.reset();
        field.reset();
    }
    const bool room_shell_model = !room && enabled() && native_furniture_source::stream_rooms() &&
                                  native_scene::asset_channel::room_shell_model(evaluated->name());
    auto room_shell = room_shell_model ? find_surfaces(*evaluated, wrapper) : std::nullopt;
    std::optional<Affine> home_probe_extra;
    const auto name = evaluated->name();
    if (enabled() && native_furniture_source::stream_rooms() && evaluated->bone_count == 1 &&
        (name.starts_with("RoomMdlCeling") || name == "RoomMdlEntranceBothCover" || name == "black_vr" ||
         name == native_scene::room_environment::archive)) {
        Affine transform{};
        std::vector<NativeSceneLiveBone> unused;
        if (read_asset_world(*evaluated, transform, unused, false)) home_probe_extra = transform;
    }
    auto signs = field_enabled() && evaluated->name().starts_with("Strc") &&
                 (!field || !field->model->visibility.empty()) &&
                 native_furniture_source::has_localized_sign(evaluated->name())
        ? find_surfaces(*evaluated, wrapper, true) : std::nullopt;
    const bool collect_actor = field_enabled() && !field && !display;
    const bool attachment = collect_actor && attachment_owner &&
                            native_scene::asset_channel::npc_attachment_model(evaluated->name()) &&
                            attachment_owner(wrapper, component, assembly, base);
    const bool facility_actor = enabled() && (native_scene::asset_channel::npc_body_model(evaluated->name()) ||
                                              native_scene::asset_channel::npc_outfit_model(evaluated->name()));
    const bool facility_shell = enabled() &&
        std::ranges::find(facility_catalogs, evaluated->name(), &FacilityCatalog::shell) != std::end(facility_catalogs);
    const bool stream_facilities = enabled() && native_furniture_source::stream_facilities();
    const auto shell = stream_facilities ? native_scene::asset_channel::facility_shell(evaluated->name()) : std::string_view{};
    const bool fixture = stream_facilities && (evaluated->name().starts_with("IdrObj") ||
        (!native_scene::museum_rooms::archive(evaluated->name()).empty() && shell.empty()));
    const auto* greenhouse_model = stream_facilities && greenhouse_probe_enabled()
        ? native_scene::greenhouse_probe_model(evaluated->name()) : nullptr;
    const auto greenhouse_nameboard = stream_facilities && greenhouse_probe_enabled()
        ? native_scene::greenhouse_nameboard_model(evaluated->name()) : std::nullopt;
    const bool needs_heap = attachment || facility_actor || facility_shell ||
        !shell.empty() || fixture || greenhouse_model || greenhouse_nameboard;
    const U scene_heap = scene_owner && needs_heap ? scene_owner(wrapper, component, assembly, base) : 0;
    const auto streamed_shell = scene_heap ? shell : std::string_view{};
    const auto greenhouse_probe = greenhouse_model
        ? find_greenhouse_probe_pose(*evaluated, *greenhouse_model, wrapper, scene_heap) : std::nullopt;
    const auto nameboard_pose = greenhouse_nameboard
        ? find_greenhouse_nameboard_pose(*evaluated, *greenhouse_nameboard, wrapper, scene_heap) : std::nullopt;
    const auto* water = stream_facilities ? native_scene::museum_rooms::water(evaluated->name()) : nullptr;
    std::vector<AssetPose> water_poses;
    if (scene_heap && water) {
        water_poses = find_museum_water(*evaluated, wrapper, scene_heap, *water);
    } else if (scene_heap && (!streamed_shell.empty() || fixture)) {
        facility_asset = find_asset_pose(*evaluated, wrapper, true);
        if (facility_asset) {
            facility_asset->scene_heap = scene_heap;
            facility_asset->scene_parent = scene_heap_parent(scene_heap);
            if (evaluated->name().starts_with("IdrMuseumFish2Structure")) {
                uint16_t shapes{};
                if (read(shapes, evaluated->resource + 106) && shapes && shapes <= 32) {
                    if (const auto visibility = native_models::read_visibility(wrapper, evaluated->resource, shapes)) {
                        if (const auto proxy = native_scene::fish2_probe_placement(native_scene::fish2_probe_room,
                            evaluated->name(), evaluated->bone_count, visibility->shapes.front(), true,
                            facility_asset->transform)) facility_asset->probe_proxy = proxy->id;
                    }
                }
            }
        }
    }
    const bool museum_exhibit = !facility_asset && stream_facilities && scene_owner &&
        native_scene::museum_exhibits::wing(evaluated->name()) != native_scene::museum_exhibits::Wing::none;
    if (museum_exhibit) {
        const U exhibit_heap = scene_owner(wrapper, component, assembly, base);
        facility_asset = find_museum_exhibit_pose(*evaluated, wrapper, exhibit_heap);
    }
    const bool separate_outfit = native_scene::asset_channel::special_outfit_model(evaluated->name()) != nullptr;
    auto villager = collect_actor || (facility_actor && (scene_heap || separate_outfit))
        ? find_villager_pose(*evaluated, wrapper, attachment) : std::nullopt;
    if (villager) villager->scene_heap = scene_heap;
    const bool field_asset = collect_actor && native_furniture_source::stream_field() &&
                             native_furniture_source::field_model(evaluated->name()) && !field_marker(*evaluated);
    const bool requires_sock_binding = fabric && fabric->material == "mSocks";
    const bool ordinary_furniture = !design_easel && !display && !requires_sock_binding &&
        evaluated->name().starts_with("Ftr") && evaluated->name() != "FtrClearModel";
    // A hung door ornament has its own actor and an evaluated root that follows the hinge.
    const bool door_ornament = evaluated->name().starts_with("FtrDoorOrnament");
    const bool stream_outdoor = field_enabled() && native_furniture_source::stream_field();
    const bool construction = stream_outdoor && native_scene::construction_model(evaluated->name()) &&
                              !field_marker(*evaluated);
    auto construction_snow = construction ? find_construction_snow(*evaluated, wrapper) : std::nullopt;
    const U furniture_heap = stream_outdoor && ordinary_furniture && !field && scene_owner &&
        (door_ornament || furniture_actor(component, base)) ? scene_owner(wrapper, component, assembly, base) : 0;
    // The permanent buildings and placed furniture share the island's scene heap.
    const U island_heap = stream_outdoor && scene_owner && island_building(evaluated->name())
        ? scene_owner(wrapper, component, assembly, base) : 0;
    const bool room_environment = enabled() && native_furniture_source::stream_rooms() &&
                                  evaluated->name() == native_scene::room_environment::archive;
    if (field_asset || room_environment || (ordinary_furniture && ((enabled() && !room) || furniture_heap))) {
        furniture = find_asset_pose(*evaluated, wrapper, field_asset);
        if (furniture) {
            furniture->scene_heap = furniture_heap;
            if (!field_asset && base && evaluated->name().starts_with("FtrFish"))
                aquarium_reflection(*furniture, base);
        }
    }
    if (!furniture && !villager && !facility_asset && !museum_exhibit && !water && !room_shell && !home_probe_extra &&
        !signs && !flag && !easel && !display && !countdown_model && !greenhouse_model && !greenhouse_nameboard &&
        !construction && !island_heap && streamed_shell.empty())
#endif
    if (!room && !field && std::ranges::none_of(facilities, [](const auto& pose) { return pose.has_value(); }))
        return;

    std::lock_guard guard(lock);
    auto& frame = frames[id % frames.size()];
    if (frame.id != UINT64_MAX && frame.id > id) return;
    if (frame.id != id) {
        frame.id = id;
        frame.floor = false;
        frame.facility = no_facility;
        frame.facility_name = {};
        frame.facility_heap = 0;
        frame.facility_parent = 0;
        frame.conflicting_facilities = false;
        frame.poses.clear();
        frame.field_poses.clear();
#ifdef NX_LIVE_FURNITURE
        frame.furniture.clear();
        frame.field_assets.clear();
        construction_snow_frames[id % frames.size()].clear();
        frame.countdown.clear();
        frame.facility_water.clear();
        frame.facility_assets.clear();
        frame.field_designs.clear();
        frame.placed_designs.clear();
        frame.room_shells.clear();
        frame.home_probe_extras.clear();
        frame.field_signs.clear();
        frame.villagers.clear();
        frame.greenhouse_probe.clear();
        frame.island_heap = 0;
        frame.conflicting_island_heaps = false;
#endif
        for (auto& poses : frame.facility_poses) poses.clear();
    }
    if (room) {
        frame.floor |= evaluated->name().starts_with("RoomMdlFloor");
        frame.poses.insert_or_assign(wrapper, std::move(*room));
    }
#ifdef NX_LIVE_FURNITURE
    if (room_shell) {
        frame.floor |= native_scene::asset_channel::room_floor(evaluated->name());
        frame.room_shells.insert_or_assign(wrapper, std::move(*room_shell));
    }
    if (home_probe_extra) frame.home_probe_extras.insert_or_assign(wrapper, std::move(*home_probe_extra));
    if (signs) frame.field_signs.insert_or_assign(wrapper, std::move(*signs));
    if (island_heap) {
        frame.conflicting_island_heaps |= frame.island_heap && frame.island_heap != island_heap;
        frame.island_heap = island_heap;
    }
    if (furniture) (field_asset ? frame.field_assets : frame.furniture).insert_or_assign(wrapper, std::move(*furniture));
    if (construction) {
        auto& snow = construction_snow_frames[id % frames.size()];
        if (construction_snow) snow.insert_or_assign(wrapper, std::move(*construction_snow));
        else snow.erase(wrapper);
    }
    if (countdown_model) {
        frame.countdown.erase(wrapper);
        for (auto& pose : countdown) frame.countdown.emplace(wrapper, std::move(pose));
    }
    if (flag) frame.field_designs.insert_or_assign(wrapper, std::move(*flag));
    if (easel) frame.placed_designs.insert_or_assign(wrapper, std::move(*easel));
    if (display) frame.placed_designs.insert_or_assign(wrapper, std::move(*display));
    if (villager) frame.villagers.insert_or_assign(wrapper, std::move(*villager));
    if (greenhouse_model) {
        if (greenhouse_probe) frame.greenhouse_probe.insert_or_assign(wrapper, *greenhouse_probe);
        else frame.greenhouse_probe.erase(wrapper);
    }
    if (greenhouse_nameboard) {
        if (auto* history = greenhouse_nameboard_history.capture(id)) {
            if (nameboard_pose) history->boards.insert_or_assign(wrapper, *nameboard_pose);
            else history->boards.erase(wrapper);
        }
    }
    if (!streamed_shell.empty()) {
        frame.set_facility(streamed_shell, scene_heap);
        frame.facility_parent = scene_heap_parent(scene_heap);
    }
    if (water) {
        frame.facility_water.erase(wrapper);
        for (auto& pose : water_poses) frame.facility_water.emplace(wrapper, std::move(pose));
    }
    if (facility_asset)
        frame.facility_assets.insert_or_assign(wrapper, std::move(*facility_asset));
    else if (museum_exhibit)
        frame.facility_assets.erase(wrapper);
#endif
    if (field) frame.field_poses.insert_or_assign(wrapper, std::move(*field));
    for (size_t i = 0; i < facilities.size(); ++i) {
        if (!facilities[i]) continue;
        if (evaluated->name() == facility_catalogs[i].shell) {
            frame.facility = i;
#ifdef NX_LIVE_FURNITURE
            frame.set_facility(facility_catalogs[i].shell, scene_heap);
#else
            frame.set_facility(facility_catalogs[i].shell, 0);
#endif
        }
        frame.facility_poses[i].insert_or_assign(wrapper, std::move(*facilities[i]));
    }
}

inline bool has_room(U id) {
    std::lock_guard guard(lock);
    const auto& frame = frames[id % frames.size()];
    return frame.id == id && frame.interior();
}

struct RoomCounts {
    size_t objects{}, skinned_meshes{};
    std::string_view facility;
    std::optional<native_scene::RoomProbeFrame> probe;
    std::optional<native_scene::GreenhouseProbeRoomModels> greenhouse_probe;
    U greenhouse_heap{};
};

inline native_scene::GreenhouseProbeNameboardFaces greenhouse_probe_nameboards(
    const native_scene::RoomProbeVolumeFrame& volume, [[maybe_unused]] U heap,
    [[maybe_unused]] U first_room_frame, [[maybe_unused]] native_scene::GreenhouseProbeWriterEvidence& writers) {
    native_scene::GreenhouseProbeNameboardFaces result;
#ifdef NX_LIVE_FURNITURE
    if (!heap || !first_room_frame) return result;
    const auto& roster = original_greenhouse_nameboards();
    std::lock_guard guard(lock);
    for (size_t face = 0; face < result.size(); ++face) {
        const auto source_frame = volume.face_source_frames[face];
        if (source_frame < first_room_frame) continue;
        const auto& observed = greenhouse_nameboard_history.lookup(source_frame);
        const bool same_room = observed.owns(source_frame, heap);
        if (same_room)
            for (const auto& [wrapper, pose] : observed.boards)
                if (pose.scene_heap == heap || (observed.room_parent && pose.scene_parent == observed.room_parent))
                    result[face].push_back(pose.evaluated);
        if (same_room) {
            writers.source_frames[face] = source_frame;
            writers.fixed_writers[face] = observed.fixed_writers;
            writers.nameboard_writers[face] = roster && native_scene::valid_greenhouse_nameboard_writers(
                *roster, result[face], volume.faces[face].culling);
        }
    }
#endif
    return result;
}

#ifdef NX_LIVE_FURNITURE
inline std::optional<native_scene::RoomProbeScene> publish_greenhouse_probe(
    const RoomCounts& room, const std::optional<native_scene::IndoorSurfaceEnvironment>& receiver) {
    auto& retained = greenhouse_retained;
    if (!room.greenhouse_probe) {
        retained.clear();
        return {};
    }
    const auto& observed = *room.greenhouse_probe;
    const auto evaluation = native_scene::room_probe_volume_publisher().latest_evaluation(
        observed.source_frame, observed.first_room_frame);
    const U revision = evaluation ? evaluation->volume.last_source_frame : 0;
    const auto report = [&](std::string_view status, U reused = 0) {
        static thread_local U last_room{}, last_revision{}, last_reused{};
        static thread_local std::string_view last_status;
        if (last_room == observed.room_identity && last_revision == revision && last_status == status &&
            last_reused == reused) return;
        last_room = observed.room_identity;
        last_revision = revision;
        last_status = status;
        last_reused = reused;
        if (reused) {
            std::fprintf(stderr, "native greenhouse probe room=%llu revision=%llu status=retained attempted=%llu reason=%.*s\n",
                static_cast<unsigned long long>(observed.room_identity), static_cast<unsigned long long>(reused),
                static_cast<unsigned long long>(revision), static_cast<int>(status.size()), status.data());
        } else {
            std::fprintf(stderr, "native greenhouse probe room=%llu revision=%llu status=%.*s\n",
                static_cast<unsigned long long>(observed.room_identity), static_cast<unsigned long long>(revision),
                static_cast<int>(status.size()), status.data());
        }
    };
    if (!receiver) {
        retained.clear();
        report("receiver_lighting");
        return {};
    }
    const auto& eye = receiver->probe_eye_gain;
    const std::array receiver_eye{eye[0], eye[1], eye[2]};
    const auto* previous = retained.current(observed.room_identity, observed.source_frame, receiver_eye);
    if (previous && previous->revision == revision) {
        report("complete");
        return *previous;
    }
    const auto reject = [&](std::string_view reason) -> std::optional<native_scene::RoomProbeScene> {
        report(reason, previous ? previous->revision : 0);
        return previous ? std::optional{*previous} : std::nullopt;
    };
    if (!evaluation) return reject("cube_faces");
    const auto& volume = evaluation->volume;
    if (receiver_eye != volume.eye) return reject("receiver_probe_eye");

    const auto resources = native_scene::collected_room_probe_resources(*evaluation);
    if (!resources) return reject("cube_pass_resources");
    const auto lighting = native_scene::bind_room_probe_resources(*evaluation, *resources);
    if (!lighting) return reject("cube_face_lighting");

    native_scene::GreenhouseProbeWriterEvidence writers{observed.room_identity};
    const auto nameboards = greenhouse_probe_nameboards(volume, room.greenhouse_heap, observed.first_room_frame, writers);
    auto scene = native_scene::make_greenhouse_probe_scene(observed, volume,
        {resources->first_source_frame, resources->last_source_frame, *lighting}, nameboards, &writers);
    if (const auto rejection = native_scene::greenhouse_probe_writer_rejection(observed, volume, writers, scene))
        return reject(*rejection);
    retained.remember(*scene);
    report("complete");
    return scene;
}
#endif

inline RoomCounts append(U id, const std::optional<Affine>& view, std::vector<NativeSceneLiveInstance>& instances,
                         std::vector<uint32_t>& palette_offsets, std::vector<NativeSceneLiveBone>& bones,
                         std::vector<native_scene::SurfaceEmissionMotion>* surface_emission = nullptr,
                         [[maybe_unused]] float night_selector = 0.f,
                         std::vector<float>* foliage_v = nullptr, [[maybe_unused]] float season = .5f) {
    std::array<float, 3> eye{};
    if (view)
        for (size_t col = 0; col < 3; ++col)
            for (size_t row = 0; row < 3; ++row)
                eye[col] -= (*view)[row * 4 + col] * (*view)[row * 4 + 3];
    const auto near_wall = [&](const Affine& transform) {
        return transform[2] * (eye[0] - transform[3]) + transform[6] * (eye[1] - transform[7]) +
               transform[10] * (eye[2] - transform[11]) < 0;
    };
    std::lock_guard guard(lock);
    const auto& frame = frames[id % frames.size()];
#ifdef NX_LIVE_FURNITURE
    if (greenhouse_probe_enabled() && frame.id == id && frame.facility_name == native_scene::greenhouse_probe_room) {
        if (auto* history = greenhouse_nameboard_history.capture(id)) {
            history->room_heap = view && !frame.conflicting_interiors() ? frame.facility_heap : 0;
            history->room_parent = history->room_heap ? frame.facility_parent : 0;
            history->fixed_writers = false;
        }
    }
#endif
    if (frame.id != id || frame.conflicting_interiors() || frame.interior() != view.has_value()) return {};
    const auto original_instances = instances.size(), original_offsets = palette_offsets.size(), original_bones = bones.size();
    const auto original_emission = surface_emission ? surface_emission->size() : 0;
    const auto original_foliage = foliage_v ? foliage_v->size() : 0;
    const auto restore = [&] {
        instances.resize(original_instances);
        palette_offsets.resize(original_offsets);
        bones.resize(original_bones);
        if (surface_emission) surface_emission->resize(original_emission);
        if (foliage_v) foliage_v->resize(original_foliage);
        return RoomCounts{};
    };
    RoomCounts count;
    const auto* poses = &frame.field_poses;
    if (view) {
        count.facility = frame.facility_name;
        poses = frame.facility == no_facility ? &frame.poses : &frame.facility_poses[frame.facility];
    }
#ifdef NX_LIVE_FURNITURE
    static U probe_heap{}, probe_epoch{};
    const bool fish2 = view && count.facility == native_scene::fish2_probe_room && frame.facility_heap;
    if (fish2 && frame.facility_heap != probe_heap) probe_epoch = id;
    probe_heap = fish2 ? frame.facility_heap : 0;
    const bool greenhouse = greenhouse_probe_enabled() && view && count.facility == native_scene::greenhouse_probe_room && frame.facility_heap;
    if (greenhouse && frame.facility_heap != greenhouse_heap) greenhouse_epoch = id;
    greenhouse_heap = greenhouse ? frame.facility_heap : 0;
    if (greenhouse && greenhouse_epoch) {
        count.greenhouse_heap = greenhouse_heap;
        auto& observed = count.greenhouse_probe.emplace(native_scene::GreenhouseProbeRoomModels{id, greenhouse_epoch,
                                                                                               greenhouse_epoch, {}});
        for (const auto& [wrapper, model] : frame.greenhouse_probe)
            if (model.scene_heap == frame.facility_heap ||
                (frame.facility_parent && model.scene_parent == frame.facility_parent))
                observed.placements.push_back(model.evaluated);
        if (auto* history = greenhouse_nameboard_history.capture(id))
            history->fixed_writers = native_scene::valid_greenhouse_fixed_writers(observed.placements);
        // Only the original evaluated shell from the current active facility heap can own the room.
        constexpr auto* shell = native_scene::greenhouse_probe_model(native_scene::greenhouse_probe_room);
        static_assert(shell);
        std::optional<native_scene::GreenhouseBlackVrRoom> black_room;
        for (const auto& [wrapper, model] : frame.greenhouse_probe) {
            if (model.evaluated.original != shell) continue;
            const auto owner = native_scene::greenhouse_black_vr_room_owner(greenhouse_epoch, wrapper, shell->model,
                model.evaluated.world_from_model, model.scene_heap, model.scene_parent, frame.facility_heap, frame.facility_parent);
            if (!owner) continue;
            if (black_room) {
                black_room.reset();
                break;
            }
            black_room = owner;
        }
        if (black_room) {
            greenhouse_black_vr_history.observe_room(id, *black_room);
            observed.black_background = greenhouse_black_vr_history.evidence(id, *black_room);
        }
    }
    std::array<native_scene::RoomProbePlacement, native_scene::max_room_probe_placements> room_proxies{};
    size_t proxy_count = 0;
    const auto* shells = view ? (frame.floor ? &frame.room_shells : nullptr) : &frame.field_signs;
    if (shells) {
        for (const auto& [wrapper, shell] : *shells) {
            const bool hide_wall = near_wall(shell.transform);
            const auto added = instances.size();
            uint32_t palette_offset = UINT32_MAX;
            for (const auto& surface : shell.surfaces) {
                if (surface.wall && hide_wall) continue;
                if (instances.size() >= NATIVE_SCENE_LIVE_MAX_INSTANCES) return restore();
                if (instances.size() == added) {
                    if (!count.objects) palette_offsets.resize(instances.size(), UINT32_MAX);
                    if (!shell.palette.empty()) {
                        if (shell.palette.size() > UINT32_MAX - bones.size()) return restore();
                        palette_offset = static_cast<uint32_t>(bones.size());
                        bones.insert(bones.end(), shell.palette.begin(), shell.palette.end());
                    }
                    ++count.objects;
                }
                NativeSceneLiveInstance instance{surface.mesh, {1, 1, 1, 1}, {}};
                std::ranges::copy(shell.transform, instance.model);
                instances.push_back(instance);
                palette_offsets.push_back(palette_offset);
                if (palette_offset != UINT32_MAX) ++count.skinned_meshes;
            }
        }
    }
    for (const auto& [wrapper, villager] : frame.villagers) {
        if (view && !frame.facility_heap) continue;
        if (villager.special_outfit) {
            // The garment evaluator inherits the wearer's root position and runs outside the actor publisher.
            const auto wearers = std::ranges::count_if(frame.villagers, [&](const auto& item) {
                const auto& body = item.second;
                return !body.special_outfit && body.species == villager.species &&
                       (!view || body.scene_heap == frame.facility_heap) &&
                       body.transform[3] == villager.transform[3] && body.transform[7] == villager.transform[7] &&
                       body.transform[11] == villager.transform[11];
            });
            if (wearers != 1) continue;
        } else if (view && villager.scene_heap != frame.facility_heap) {
            continue;
        }
        if (poses->contains(wrapper)) continue;
        if (villager.sections.size() > NATIVE_SCENE_LIVE_MAX_INSTANCES - instances.size() ||
            villager.palette.size() > UINT32_MAX - bones.size()) return restore();
        if (!count.objects) palette_offsets.resize(instances.size(), UINT32_MAX);
        const auto offset = static_cast<uint32_t>(bones.size());
        bones.insert(bones.end(), villager.palette.begin(), villager.palette.end());
        for (const auto mesh : villager.sections) {
            NativeSceneLiveInstance instance{mesh, {1, 1, 1, 1}, {}};
            std::ranges::copy(villager.transform, instance.model);
            instances.push_back(instance);
            palette_offsets.push_back(offset);
        }
        ++count.objects;
        count.skinned_meshes += villager.sections.size();
    }
    const auto& dynamic = !view ? frame.field_assets : frame.floor ? frame.furniture : frame.facility_assets;
    const auto& broadcast = television_frames[id % television_frames.size()];
    const auto append_assets = [&](const auto& assets, U island_heap = 0) {
        for (const auto& [wrapper, asset] : assets) {
            if (island_heap && asset.scene_heap != island_heap) continue;
            const auto grade = asset.seasonal_foliage ? std::optional{season} : asset.foliage_v;
            if (grade && !foliage_v) continue;
            if (!count.facility.empty()) {
                // Fixed fixtures can use a sibling allocation heap under the active field scene.
                const bool belongs = asset.scene_heap == frame.facility_heap ||
                                     (frame.facility_parent && asset.scene_parent == frame.facility_parent);
                if (!belongs || poses->contains(wrapper)) continue;
            }
            if (fish2 && asset.probe_proxy) {
                if (proxy_count < room_proxies.size()) room_proxies[proxy_count] = {*asset.probe_proxy, asset.transform};
                ++proxy_count;
            }
            uint32_t mesh = asset.mesh;
            if (asset.museum_exhibit) {
                const auto& exhibit = *asset.museum_exhibit;
                if (!native_scene::museum_exhibits::belongs_in(count.facility, exhibit.model)) continue;
                const auto reference = native_furniture_source::museum_exhibit_reference(
                    exhibit.model, exhibit.bones, exhibit.visible_shapes);
                if (!reference) continue;
                mesh = *reference;
            }
            if (instances.size() >= NATIVE_SCENE_LIVE_MAX_INSTANCES) return false;
            if (!count.objects) palette_offsets.resize(instances.size(), UINT32_MAX);
            NativeSceneLiveInstance instance{mesh, {1, 1, 1, 1}, {}};
            const auto first_emission = surface_emission ? surface_emission->size() : 0;
            if (asset.television && broadcast.id == id && !broadcast.conflict && surface_emission &&
                surface_emission->size() < native_scene::max_surface_emission_motion) {
                const auto& screen = *asset.television;
                const auto& program = broadcast.program;
                if (const auto airing = native_furniture_source::model_reference(screen.model, screen.bones,
                        screen.remakes, false, 0, program.count, program.signature)) {
                    instance.mesh = *airing;
                    surface_emission->push_back({static_cast<uint32_t>(instances.size()), screen.shape,
                        native_scene::television_program::frame_uv(program.ordinal, program.count), screen.intensity});
                }
            }
            std::ranges::copy(asset.instance_parameters, instance.rgba);
            std::ranges::copy(asset.transform, instance.model);
            if (asset.palette.size() > UINT32_MAX - bones.size()) return false;
            palette_offsets.push_back(asset.palette.empty() ? UINT32_MAX : static_cast<uint32_t>(bones.size()));
            bones.insert(bones.end(), asset.palette.begin(), asset.palette.end());
            if (surface_emission) {
                for (auto motion : asset.surface_emission) {
                    if (surface_emission->size() >= native_scene::max_surface_emission_motion) break;
                    motion.instance = static_cast<uint32_t>(instances.size());
                    if (asset.night_emission) motion.intensity *= night_selector;
                    surface_emission->push_back(motion);
                }
                if (instance.mesh != asset.mesh)
                    std::ranges::sort(std::span(*surface_emission).subspan(first_emission), {},
                                      &native_scene::SurfaceEmissionMotion::shape);
            }
            if (grade) {
                foliage_v->resize(instances.size(), NATIVE_SCENE_LIVE_NO_FOLIAGE);
                foliage_v->push_back(*grade);
            }
            instances.push_back(instance);
            ++count.objects;
        }
        return true;
    };
    if (!append_assets(dynamic) || (view && !count.facility.empty() && !append_assets(frame.facility_water)) ||
        (!view && (!append_assets(frame.field_designs) || !append_assets(frame.countdown) ||
        !append_assets(construction_snow_frames[id % frames.size()]))) ||
        (!view && frame.island_heap && !frame.conflicting_island_heaps &&
         !append_assets(frame.furniture, frame.island_heap)) ||
        ((!view || frame.floor) && !append_assets(frame.placed_designs))) return restore();
    if (proxy_count == room_proxies.size()) {
        std::ranges::sort(room_proxies, {}, &native_scene::RoomProbePlacement::id);
        native_scene::RoomProbeFrame probe{probe_epoch, {}, {room_proxies.begin(), room_proxies.end()}};
        if (native_scene::valid_room_probe_frame(probe)) count.probe = std::move(probe);
    }
#endif
    for (const auto& [wrapper, pose] : *poses) {
        const auto& [model, resource, transform, palette] = pose;
        const auto visible = view && near_wall(transform) ? (model->wall ? 0 : std::min(model->count, model->wall_start))
                                                         : model->count;
        if (!visible) continue;
        const auto visibility = !model->visibility.empty() ? read_visibility(wrapper, resource, model->resource_shapes)
                                                           : std::nullopt;
        static const bool trace_visibility = std::getenv("NX_NATIVE_SCENE_VISIBILITY_TRACE") != nullptr;
        if (trace_visibility && !model->visibility.empty() && model->name.starts_with("Npc"))
            std::fprintf(stderr, "native shape admission %llu %.*s %llx %.4f %.4f %.4f %08x %u\n",
                         static_cast<unsigned long long>(id), int(model->name.size()), model->name.data(),
                         static_cast<unsigned long long>(wrapper), transform[3], transform[7], transform[11],
                         visibility ? visibility->shapes[0] : 0, unsigned(visibility.has_value()));
        bool published = false;
        uint32_t palette_offset = UINT32_MAX;
        // World models with a runtime TEV color send it on every section; the viewer keeps it on tinted ones.
        std::array<float, 4> color{1, 1, 1, 1};
#ifdef NX_LIVE_FURNITURE
        if (const auto* tint = native_scene::field_material_tint::profile(model->name))
            if (const auto live = find_field_material_tint(*tint, resource, wrapper)) color = *live;
#endif
#ifdef NX_LIVE_FURNITURE
        const auto signs = view ? frame.field_signs.end() : frame.field_signs.find(wrapper);
#endif
        for (uint32_t i = 0; i < visible; ++i) {
            if (!model->visibility.empty()) {
                const auto& section = model->visibility[i];
                if (!(visibility ? visibility->visible(section.shape) : section.authored)) continue;
#ifdef NX_LIVE_FURNITURE
                if (signs != frame.field_signs.end() &&
                    std::ranges::find(signs->second.surfaces, section.shape, &RoomShellPose::Surface::shape) !=
                    signs->second.surfaces.end()) continue;
#endif
            }
            if (instances.size() >= NATIVE_SCENE_LIVE_MAX_INSTANCES) return restore();
            if (!published) {
                published = true;
                if (!count.objects) palette_offsets.resize(instances.size(), UINT32_MAX);
                ++count.objects;
            }
            const bool skinned = !model->skin_meshes.empty() && model->skin_meshes[i];
            if (skinned && palette_offset == UINT32_MAX) {
                if (palette.size() > UINT32_MAX - bones.size()) return restore();
                palette_offset = static_cast<uint32_t>(bones.size());
                bones.insert(bones.end(), palette.begin(), palette.end());
            }
            uint32_t mesh = model->mesh + i;
            for (const auto& animation : model->expressions) {
                if (animation.section != i) continue;
                const auto* frame = active_expression(wrapper, resource, animation);
                if (frame) mesh = frame->mesh;
                static const bool trace = std::getenv("NX_NATIVE_SCENE_NPC_TRACE") != nullptr;
                if (trace)
                    std::fprintf(stderr, "native npc face %llu %.*s %.*s %u %u\n",
                                 static_cast<unsigned long long>(id), int(model->name.size()), model->name.data(),
                                 int(animation.name.size()), animation.name.data(), mesh, frame ? frame->texture_info : 0);
            }
            NativeSceneLiveInstance instance{mesh, {color[0], color[1], color[2], color[3]}, {}};
            std::ranges::copy(skinned ? identity : transform, instance.model);
            instances.push_back(instance);
            palette_offsets.push_back(skinned ? palette_offset : UINT32_MAX);
            count.skinned_meshes += skinned;
        }
    }
    return count;
}
}
