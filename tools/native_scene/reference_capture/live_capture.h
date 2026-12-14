#pragma once

#include "../home_room_probe_scene.h"
#include "../room_probe_scene.h"
#include "../indoor_lighting.h"
#include "../model_capture/indoor_local_lights_source.h"
#include "../terrain_material/ocean_wave_source.h"
#include "../indoor_surface_environment.h"
#include "../model_capture/room_probe_source.h"
#include "../room_shade_projection.h"
#include "../room_shadow_camera.h"
#include "live_render.h"
#include "live_window.h"
#include "native_drum_capture.h"
#include "outdoor_lighting.h"
#include "surface_emission_motion.h"
#include "../plant_wind.h"
#include "../terrain_material/field_grass_wind.h"

#if __has_include("native_sky_source.h")
#include "native_sky_source.h"
#else
#include "../sky_capture/native_sky_source.h"
#endif
#if __has_include("native_waterfall_source.h")
#include "native_waterfall_source.h"
#else
#include "../terrain_material/native_waterfall_source.h"
#endif

#if __has_include("native_scene_tone_source.h")
#include "native_scene_tone_source.h"
#else
#include "../sky_capture/native_scene_tone_source.h"
#endif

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

#if __has_include("native_house_entrance.h")
#include "native_house_entrance.h"
#else
#include "../house_capture/native_house_entrance.h"
#endif

#if defined(NX_COMPILED_LIVE_TERRAIN_CATALOG) && __has_include("live_field_map_catalog.h")
#define NX_COMPILED_NATIVE_LIVE_FIELD_MAP
#include "field_grid.h"
#if __has_include("fence_snow_live.h")
#include "fence_snow_live.h"
#endif
#include <memory>
#endif

#ifdef NX_COMPILED_NATIVE_LIVE_PLAYER
#include "native_player_live.h"
#endif
#if defined(NX_COMPILED_NATIVE_LIVE_RIVER) || defined(NX_COMPILED_NATIVE_LIVE_OAKS) || \
    defined(NX_COMPILED_NATIVE_LIVE_SHORE) || defined(NX_COMPILED_NATIVE_LIVE_GRASS_EDGE)
#include "live_scene_extras.h"
#endif
#ifdef NX_COMPILED_NATIVE_LIVE_RIVER
#include "native_water_live.h"
#endif
#ifdef NX_COMPILED_NATIVE_LIVE_OAKS
#include "native_tree_live.h"
#endif
#ifdef NX_COMPILED_NATIVE_LIVE_FOREGROUND
#include "native_foreground_live.h"
#endif
#if __has_include("native_field_plant_wind.h")
#include "native_field_plant_wind.h"
#endif
#ifdef NX_COMPILED_NATIVE_LIVE_GRASS
#include "native_grass_live.h"
#endif
#ifdef NX_COMPILED_NATIVE_LIVE_HOUSE
#include "native_house_live.h"
#endif
#ifdef NX_COMPILED_NATIVE_LIVE_ROOM
#include "native_room_live.h"
#if defined(NX_COMPILED_NATIVE_HOME_ROOM_PROBE) && defined(NX_LIVE_FURNITURE)
#include "../model_capture/native_home_room_probe_layout.h"
#endif
#endif
#ifdef NX_COMPILED_NATIVE_LIVE_CLOCK
#include "native_clock_live.h"
#endif
#ifdef NX_COMPILED_NATIVE_LIVE_MINIMAP
#include "native_minimap_live.h"
#include "live_minimap_catalog.h"
#endif
#ifdef NX_COMPILED_NATIVE_LIVE_ROAD_PICKER
#include "native_road_picker.h"
#if __has_include("native_tool_ring.h") && __has_include("native_menu_art.h")
#include "native_tool_ring.h"
#endif
#if __has_include("native_home_storage.h") && __has_include("native_menu_art.h")
#include "native_home_storage.h"
#endif
#if __has_include("native_wardrobe.h") && __has_include("native_home_storage.h")
#include "native_wardrobe.h"
#define NX_NATIVE_WARDROBE_ROOM 1
#endif
#if __has_include("native_nook_phone.h")
#include "native_nook_phone.h"
#endif
#if __has_include("native_critterpedia.h")
#include "native_critterpedia.h"
#endif
#if __has_include("native_nook_miles.h")
#include "native_nook_miles.h"
#endif
#if __has_include("native_passport.h")
#include "native_passport.h"
#endif
#if __has_include("live_reaction_wheel_catalog.h")
#include "native_reaction_wheel.h"
#if __has_include("live_reaction_list_catalog.h")
#include "native_reaction_list.h"
#endif
#endif
#endif
#ifdef NX_COMPILED_NATIVE_LIVE_DIALOGUE
#include "native_dialogue_choices.h"
#include "native_pockets.h"
#if __has_include("native_diy_recipes.h")
#include "native_diy_recipes.h"
#define NX_NATIVE_WORKBENCH_HUD 1
#endif
#if __has_include("native_bell.h") && __has_include("live_bell_catalog.h")
#include "native_bell.h"
#endif
#endif

#ifdef NX_COMPILED_NATIVE_PRESENT
#include "present_feed.h"
#if defined(NX_NATIVE_WARDROBE_ROOM) && defined(NX_LIVE_EQUIPMENT_ASSETS)
#include "../player_capture/menu_preview_guest.h"
#define NX_NATIVE_WARDROBE_PREVIEW 1
#endif
#endif

#if defined(NX_NATIVE_WARDROBE_ROOM) || defined(NX_NATIVE_WORKBENCH_HUD)
#define NX_NATIVE_MODAL_ROOM_HUD 1
#endif

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstring>
#include <limits>
#include <memory>
#include <optional>
#include <shared_mutex>
#include <span>
#include <stdexcept>
#include <string_view>
#include <unordered_map>
#include <utility>

#if defined(NX_COMPILED_NATIVE_LIVE_FIELD_MAP) && __has_include("streamed_minimap.h")
#include "streamed_minimap.h"
#define NX_COMPILED_NATIVE_STREAM_LAYOUT 1
#endif

namespace native_capture::live {
#ifdef NX_COMPILED_NATIVE_LIVE_DIALOGUE
struct TextOverlays {
    std::optional<native_dialogue_choices::Result> choices, actions;
    std::optional<native_pockets::Result> pockets;

    void report(U frame) const {
        const auto id = static_cast<unsigned long long>(frame);
        if (choices && choices->observed_frame == frame)
            std::fprintf(stderr, "native scene dialogue choices: frame %llu options %u focus %d\n",
                         id, choices->count, choices->focused);
        if (pockets && pockets->observed_frame == frame)
            std::fprintf(stderr, "native scene pockets: frame %llu slots %u occupied %010llx equipped %010llx focus %d item %016llx qty %u\n",
                         id, pockets->capacity, static_cast<unsigned long long>(pockets->occupied),
                         static_cast<unsigned long long>(pockets->equipped), pockets->focused,
                         static_cast<unsigned long long>(pockets->item ? native_dialogue::page_key(*pockets->item) : 0),
                         pockets->quantity);
        if (pockets && pockets->observed_frame == frame && pockets->wallet_amount)
            std::fprintf(stderr, "native scene pockets wallet: frame %llu amount %016llx focused %u\n", id,
                         static_cast<unsigned long long>(native_dialogue::page_key(*pockets->wallet_amount)),
                         pockets->wallet_focused ? 1u : 0u);
        if (pockets && pockets->observed_frame == frame) {
            if (pockets->clothing_focused)
                std::fprintf(stderr, "native scene pockets clothing button: frame %llu focused\n", id);
            if (const auto& clothing = pockets->clothing)
                std::fprintf(stderr, "native scene pockets clothing: frame %llu wearing %x icons %x focus %d item %016llx prompt %016llx\n",
                    id, clothing->wearing, clothing->icons, clothing->focused, static_cast<unsigned long long>(clothing->item),
                    static_cast<unsigned long long>(clothing->prompt));
        }
        if (actions && actions->observed_frame == frame)
            std::fprintf(stderr, "native scene pockets actions: frame %llu options %u focus %d label %016llx\n",
                         id, actions->count, actions->focused, static_cast<unsigned long long>(actions->label_key));
    }
};

inline TextOverlays append_text_overlays(U frame, std::vector<NativeSceneLiveSprite>& sprites, bool market = false) {
    TextOverlays ui;
    native_dialogue::append(frame, sprites);
#if __has_include("native_bell.h") && __has_include("live_bell_catalog.h")
    if (!market || !native_pockets::pocket_art_enabled()) native_bell::append(frame, sprites);
#endif
    ui.choices = native_dialogue_choices::append(frame, sprites, native_dialogue_choices::Menu::dialogue, market);
    ui.pockets = native_pockets::append(frame, sprites);
    if (ui.pockets)
        ui.actions = native_dialogue_choices::append(frame, sprites, native_dialogue_choices::Menu::item_actions);
    return ui;
}
#endif

struct ApplicationOverlays {
#if defined(NX_COMPILED_NATIVE_LIVE_ROAD_PICKER) && __has_include("native_nook_phone.h")
    std::optional<native_nook_phone::Result> phone;
#endif
#if defined(NX_COMPILED_NATIVE_LIVE_ROAD_PICKER) && __has_include("native_critterpedia.h")
    std::optional<native_critterpedia::Result> critterpedia;
#endif
#if defined(NX_COMPILED_NATIVE_LIVE_ROAD_PICKER) && __has_include("native_nook_miles.h")
    std::optional<native_nook_miles::Result> miles;
#endif
#if defined(NX_COMPILED_NATIVE_LIVE_ROAD_PICKER) && __has_include("native_passport.h")
    std::optional<native_passport::Result> passport;
#endif

    void report([[maybe_unused]] U frame) const {
#if defined(NX_COMPILED_NATIVE_LIVE_ROAD_PICKER) && __has_include("native_nook_phone.h")
        native_nook_phone::report(frame, phone);
#endif
#if defined(NX_COMPILED_NATIVE_LIVE_ROAD_PICKER) && __has_include("native_critterpedia.h")
        native_critterpedia::report(frame, critterpedia);
#endif
#if defined(NX_COMPILED_NATIVE_LIVE_ROAD_PICKER) && __has_include("native_nook_miles.h")
        native_nook_miles::report(frame, miles);
#endif
#if defined(NX_COMPILED_NATIVE_LIVE_ROAD_PICKER) && __has_include("native_passport.h")
        native_passport::report(frame, passport);
#endif
    }
};

inline ApplicationOverlays append_application_overlays([[maybe_unused]] U frame,
                                                        [[maybe_unused]] std::vector<NativeSceneLiveSprite>& sprites) {
    ApplicationOverlays result;
#if defined(NX_COMPILED_NATIVE_LIVE_ROAD_PICKER) && __has_include("native_tool_ring.h") && __has_include("native_menu_art.h")
    native_tool_ring::append(frame, sprites);
#endif
#if defined(NX_COMPILED_NATIVE_LIVE_ROAD_PICKER) && __has_include("native_home_storage.h") && __has_include("native_menu_art.h")
    native_home_storage::append(frame, sprites);
#endif
#if defined(NX_COMPILED_NATIVE_LIVE_ROAD_PICKER) && __has_include("native_wardrobe.h") && __has_include("native_home_storage.h")
    native_wardrobe::append(frame, sprites);
#endif
#if defined(NX_COMPILED_NATIVE_LIVE_ROAD_PICKER) && __has_include("native_nook_phone.h")
    result.phone = native_nook_phone::append(frame, sprites);
#endif
#if defined(NX_COMPILED_NATIVE_LIVE_ROAD_PICKER) && __has_include("native_critterpedia.h")
    result.critterpedia = native_critterpedia::append(frame, sprites);
#endif
#if defined(NX_COMPILED_NATIVE_LIVE_ROAD_PICKER) && __has_include("native_nook_miles.h")
    result.miles = native_nook_miles::append(frame, sprites);
#endif
#if defined(NX_COMPILED_NATIVE_LIVE_ROAD_PICKER) && __has_include("native_passport.h")
    result.passport = native_passport::append(frame, sprites);
#endif
    return result;
}

struct TerrainSection {
    uint32_t mesh;
    std::array<float, 4> color;
};

struct TerrainModel {
    std::string_view archive, model;
    std::span<const TerrainSection> sections;
};

inline constexpr TerrainSection base_ground_section{0, {0.43f, 0.64f, 0.25f, 1.0f}};
inline constexpr TerrainModel base_ground_model{"FldUnit", "Base_0", {&base_ground_section, 1}};

#ifdef NX_COMPILED_LIVE_TERRAIN_CATALOG
#include "live_terrain_catalog.h"
#else
inline constexpr uint32_t terrain_mesh_count = 1;
#endif

#ifdef NX_COMPILED_NATIVE_LIVE_FIELD_MAP
#include "live_field_terrain.h"
#endif

enum class LiveMode { base, terrain, invalid };

inline LiveMode live_mode() {
    static const auto mode = [] {
        const auto* requested = std::getenv("NX_NATIVE_SCENE_LIVE_TERRAIN");
        if (!requested || !*requested) return LiveMode::base;
#ifdef NX_COMPILED_LIVE_TERRAIN_CATALOG
        if (terrain_catalog_fingerprint == requested) return LiveMode::terrain;
#endif
        return LiveMode::invalid;
    }();
    return mode;
}

inline bool drum_requested() {
    static const bool value = [] {
        const auto* requested = std::getenv("NX_NATIVE_SCENE_LIVE_DRUM");
        return requested && std::string_view(requested) == "1";
    }();
    return value;
}

inline bool stats_only_requested() {
    const auto* requested = std::getenv("NX_NATIVE_SCENE_LIVE_STATS_ONLY");
    return requested && std::string_view(requested) == "1";
}

inline bool producer_only_requested() {
    static const bool value = [] {
        const auto* requested = std::getenv("NX_NATIVE_SCENE_LIVE_PRODUCERS");
        return requested && std::string_view(requested) == "1";
    }();
    return value;
}

inline bool grass_requested() {
    static const bool value = [] {
        const auto* setting = std::getenv("NX_NATIVE_SCENE_LIVE_GRASS");
        return setting && std::string_view(setting) == "1";
    }();
    return value;
}

inline bool grass_edge_requested() {
    static const bool value = [] {
        const auto* setting = std::getenv("NX_NATIVE_SCENE_LIVE_GRASS_EDGE");
        return setting && std::string_view(setting) == "1";
    }();
    return value;
}

inline bool park_ground_light_requested() {
    static const bool value = [] {
        const auto* setting = std::getenv("NX_NATIVE_SCENE_PARK_GROUND_LIGHT");
        return setting && std::string_view(setting) == "1";
    }();
    return value;
}

inline bool park_shadow_zone_requested() {
    static const bool value = [] {
        const auto* setting = std::getenv("NX_NATIVE_SCENE_PARK_SHADOW_ZONE");
        return setting && std::string_view(setting) == "1";
    }();
    return value;
}

struct Channel {
    HMODULE library{};
    NativeSceneLive* session{};
    decltype(&native_scene_live_submit) submit{};
    decltype(&native_scene_live_submit_drum) submit_drum{};
    decltype(&native_scene_live_submit_pose) submit_pose{};
    decltype(&native_scene_live_submit_parameters) submit_parameters{};
    decltype(&native_scene_live_close) close{};

    Channel() {
#ifdef NX_COMPILED_NATIVE_PRESENT
        if (native_presentation::external_scene_requested()) return;
#endif
        const auto* dll = _wgetenv(L"NX_NATIVE_SCENE_LIVE_LIBRARY");
        if (!dll || !*dll) return;
        if (live_mode() == LiveMode::invalid) {
            std::fprintf(stderr, "native scene live: compiled terrain catalog differs from the requested assets\n");
            return;
        }
#ifdef NX_COMPILED_NATIVE_PRESENT
        if (native_presentation::enabled())
            return;
#endif
        const auto* assets = _wgetenv(L"NX_NATIVE_SCENE_LIVE_ASSETS");
        const auto* output = _wgetenv(L"NX_NATIVE_SCENE_LIVE_OUTPUT");
        if (assets && *assets && output && *output) {
            library = LoadLibraryW(dll);
            if (library) {
                const auto* entry = stats_only_requested() ? "native_scene_live_open_stats" : "native_scene_live_open";
                auto open = reinterpret_cast<decltype(&native_scene_live_open)>(GetProcAddress(library, entry));
                submit = reinterpret_cast<decltype(submit)>(GetProcAddress(library, "native_scene_live_submit"));
                submit_drum = reinterpret_cast<decltype(submit_drum)>(
                    GetProcAddress(library, "native_scene_live_submit_drum"));
                submit_pose = reinterpret_cast<decltype(submit_pose)>(
                    GetProcAddress(library, "native_scene_live_submit_pose"));
                submit_parameters = reinterpret_cast<decltype(submit_parameters)>(
                    GetProcAddress(library, "native_scene_live_submit_parameters"));
                close = reinterpret_cast<decltype(close)>(GetProcAddress(library, "native_scene_live_close"));
                if (open && submit && close && (!drum_requested() || submit_drum)) session = open(assets, output);
            }
        }
        if (!session) std::fprintf(stderr, "native scene live: could not start the diagnostic renderer\n");
    }

    ~Channel() {
        if (session) close(session);
        if (library) FreeLibrary(library);
    }

    bool ready() const {
#ifdef NX_COMPILED_NATIVE_PRESENT
        if (native_presentation::external_scene_requested()) return live_mode() == LiveMode::terrain;
        if (native_presentation::enabled())
            return live_mode() != LiveMode::invalid;
#endif
        return session != nullptr;
    }

    int32_t publish(U id, uint32_t width, uint32_t height, const std::array<float, 16>& camera,
                    std::vector<NativeSceneLiveInstance>& instances,
                    const std::optional<NativeSceneLiveDrum>& deformation,
                    std::vector<uint32_t>& palette_offsets,
                    std::vector<NativeSceneLiveBone>& bones,
                    const std::optional<NativeSceneLiveGrass>& grass,
                    std::vector<NativeSceneLiveSprite>& sprites,
                    std::vector<float>& foliage_v, [[maybe_unused]] std::string_view digest,
                    [[maybe_unused]] const std::optional<NativeSceneLiveGrassEdge>& grass_edge,
                    [[maybe_unused]] const std::optional<native_scene::OutdoorLighting>& lighting = std::nullopt,
                    [[maybe_unused]] const std::optional<native_scene::SkyScatterParameters>& sky = std::nullopt,
                    std::vector<native_scene::SurfaceEmissionMotion> emission_motion = {},
                    std::vector<native_scene::ParticleMaterialMotion> particle_motion = {},
                    [[maybe_unused]] const std::optional<native_scene::HouseEntranceEnvironment>& entrance = std::nullopt,
                    [[maybe_unused]] const std::optional<native_scene::ParkSkyAtmosphere>& park_sky = std::nullopt,
                    [[maybe_unused]] const std::optional<native_scene::ParkCloudState>& park_clouds = std::nullopt,
                    [[maybe_unused]] const std::optional<native_scene::SceneTone>& scene_tone = std::nullopt,
                    [[maybe_unused]] const std::optional<native_scene::VrMoonState>& moon = std::nullopt,
                    [[maybe_unused]] const std::optional<native_scene::ParkProbeSkyState>& park_probe_sky = std::nullopt,
                    [[maybe_unused]] const std::optional<native_scene::ParkProbeSurfaceState>& park_probe_surface = std::nullopt,
                    [[maybe_unused]] const std::optional<native_scene::ParkFacadeControls>& park_facade_controls = std::nullopt,
                    [[maybe_unused]] const std::optional<native_scene::ParkGroundLight>& park_ground_light = std::nullopt,
                    [[maybe_unused]] const std::optional<native_scene::ParkShadowZone>& park_shadow_zone = std::nullopt,
                    [[maybe_unused]] const std::optional<native_scene::IndoorLighting>& indoor_lighting = std::nullopt,
                    [[maybe_unused]] const std::optional<native_scene::IndoorSurfaceEnvironment>& indoor_surface = std::nullopt,
                    [[maybe_unused]] std::optional<native_scene::RoomProbeFrame> room_probe = std::nullopt,
                    [[maybe_unused]] const std::optional<native_scene::RoomShadeProjection>& room_shade = std::nullopt,
                    [[maybe_unused]] const std::optional<native_scene::RoomShadowCamera>& room_shadow_camera = std::nullopt,
                    [[maybe_unused]] std::optional<native_scene::HomeRoomProbeScene> home_room_probe = std::nullopt,
                    [[maybe_unused]] std::optional<native_scene::RoomProbeScene> room_probe_scene = std::nullopt,
                    [[maybe_unused]] const std::optional<std::array<float, 4>>& waterfall_flow = std::nullopt,
                    [[maybe_unused]] std::optional<native_scene::IndoorLocalLights> indoor_local_lights = std::nullopt,
                    [[maybe_unused]] const std::optional<native_scene::OceanWaves>& ocean_waves = std::nullopt,
                    [[maybe_unused]] std::optional<native_scene::PlantWindFrame> plant_wind = std::nullopt,
                    [[maybe_unused]] const std::optional<native_scene::FieldGrassWind>& field_grass_wind = std::nullopt) {
#ifdef NX_COMPILED_NATIVE_PRESENT
        if (native_presentation::enabled() || native_presentation::external_scene_requested())
            return native_presentation::frames.publish({id, width, height, camera, std::move(instances), deformation,
                                                         std::move(palette_offsets), std::move(bones), grass, 0,
                                                         std::move(sprites), std::move(foliage_v), grass_edge, lighting, sky,
                                                         std::move(emission_motion), entrance, park_sky, park_clouds,
                                                         scene_tone, moon, park_probe_sky, park_probe_surface,
                                                         park_facade_controls, std::move(particle_motion), indoor_lighting,
                                                         indoor_surface, std::move(room_probe), room_shade, room_shadow_camera,
                                                         std::move(home_room_probe), park_ground_light, park_shadow_zone,
                                                         std::move(room_probe_scene), waterfall_flow, std::move(indoor_local_lights),
                                                         ocean_waves, std::move(plant_wind), field_grass_wind}, digest);
#endif
        if (!sprites.empty() || !foliage_v.empty() || !emission_motion.empty() || !particle_motion.empty())
            return NATIVE_SCENE_LIVE_INVALID_ARGUMENT;
        const auto count = static_cast<uint32_t>(instances.size());
        if (!palette_offsets.empty() && palette_offsets.size() != instances.size())
            return NATIVE_SCENE_LIVE_INVALID_ARGUMENT;
        const NativeSceneLivePose pose{palette_offsets.data(), bones.data(), static_cast<uint32_t>(bones.size())};
        if (grass) {
            if (!submit_parameters) return NATIVE_SCENE_LIVE_INVALID_ARGUMENT;
            const NativeSceneLiveFrameInput input{deformation ? &*deformation : nullptr,
                                                 palette_offsets.empty() ? nullptr : &pose, &*grass};
            return submit_parameters(session, id, width, height, camera.data(), instances.data(), count, &input);
        }
        if (!palette_offsets.empty()) {
            if (!submit_pose) return NATIVE_SCENE_LIVE_INVALID_ARGUMENT;
            return submit_pose(session, id, width, height, camera.data(), instances.data(), count,
                               deformation ? &*deformation : nullptr, &pose);
        }
        if (deformation)
            return submit_drum(session, id, width, height, camera.data(), instances.data(), count, &*deformation);
        return submit(session, id, width, height, camera.data(), instances.data(), count);
    }
};

inline Channel& channel() {
    static Channel value;
    return value;
}

inline U pointer_at(U base, U offset) {
    U pointer = 0;
    return base && read_metadata(&pointer, base + offset, sizeof(pointer)) ? pointer : 0;
}

inline std::optional<NativeSceneLiveDrum> read_deformation(U base) {
    const auto manager = read_drum_manager(base);
    if (!manager)
        return std::nullopt;
    const U scene_map = pointer_at(manager->services, 0x50);
    const U scene = pointer_at(scene_map, 0x88);  // Outdoor view zero.
    NativeSceneLiveDrum deformation{};
    if (!scene || !read_metadata(deformation.wave, scene + 0x504, sizeof deformation.wave))
        return std::nullopt;
    std::ranges::copy(manager->parameters, deformation.drum);
    return deformation;
}

inline bool name_is(U address, std::string_view name) {
    std::array<char, 16> bytes{};
    if (name.size() + 2 >= bytes.size() || !read_metadata(bytes.data(), address, bytes.size())) return false;
    const std::string_view raw(bytes.data(), bytes.size());
    if (raw.starts_with(name) && raw[name.size()] == '\0') return true;
    const auto length = static_cast<unsigned char>(bytes[0]) | (static_cast<unsigned char>(bytes[1]) << 8);
    return length == name.size() && raw.substr(2).starts_with(name) && raw[2 + name.size()] == '\0';
}

inline bool is_base_ground(U model, U resource) {
    const U model_name = pointer_at(model, 8);
    if (!name_is(model_name, "Base_0")) return false;
    const U archive_name = pointer_at(pointer_at(pointer_at(resource, 56), 72), 32);
    return name_is(archive_name, "FldUnit");
}

#ifdef NX_COMPILED_LIVE_TERRAIN_CATALOG
template<size_t Size>
inline std::string_view resource_name(U address, std::array<char, Size>& bytes) {
    if (!read_metadata(bytes.data(), address, bytes.size()))
        return {};
    const std::string_view raw(bytes.data(), bytes.size());
    const auto length = static_cast<unsigned char>(bytes[0]) | (static_cast<unsigned char>(bytes[1]) << 8);
    if (length > 0 && length + 2 < bytes.size() && raw[length + 2] == '\0' &&
        raw.substr(2, length).find('\0') == raw.npos)
        return raw.substr(2, length);
    const auto end = raw.find('\0');
    return end == raw.npos ? std::string_view{} : raw.substr(0, end);
}
#endif

inline const TerrainModel* identify_model(U model, U resource) {
#ifdef NX_COMPILED_LIVE_TERRAIN_CATALOG
    if (live_mode() == LiveMode::terrain) {
        std::array<char, 16> archive_name{}, model_name{};
        std::array<char, 48> field_grass_name{};
        const auto archive = resource_name(pointer_at(pointer_at(pointer_at(resource, 56), 72), 32), archive_name);
        const auto model_address = pointer_at(model, 8);
        const auto name = archive == "FldProcGrass" ? resource_name(model_address, field_grass_name) :
                                                     resource_name(model_address, model_name);
        for (const auto& entry : terrain_models)
            if (entry.archive == archive && entry.model == name)
                return &entry;
        return nullptr;
    }
#endif
    return is_base_ground(model, resource) ? &base_ground_model : nullptr;
}

using Clock = std::chrono::steady_clock;
using Mat34 = std::array<float, 12>;
using Mat44 = std::array<float, 16>;

inline Mat44 view_projection(const Mat34& view, const Mat44& projection) {
    Mat44 v{}, result{};
    std::memcpy(v.data(), view.data(), sizeof(view));
    v[15] = 1;
    std::array<double, 16> product{};
    for (size_t row = 0; row < 4; ++row) {
        for (size_t col = 0; col < 4; ++col) {
            double total = 0;
            for (size_t k = 0; k < 4; ++k) total += double(projection[4 * row + k]) * v[4 * k + col];
            product[4 * row + col] = total;
        }
    }
    for (size_t col = 0; col < 4; ++col) {
        product[col + 4] = -product[col + 4];
        product[col + 8] = (product[col + 8] + product[col + 12]) * 0.5;
    }
    for (size_t i = 0; i < result.size(); ++i) result[i] = static_cast<float>(product[i]);
    return result;
}

struct Key {
    U owner, entry;
    bool operator==(const Key&) const = default;
};

struct KeyHash {
    size_t operator()(Key key) const {
        return std::hash<U>{}(key.owner ^ (key.entry + 0x9e3779b97f4a7c15ull +
                                          (key.owner << 6) + (key.owner >> 2)));
    }
};

struct Placement {
    U resource;
    Mat34 model;
    const TerrainModel* terrain;
};

struct AcceptedPlacement {
    Placement placement;
    bool changed;
};

struct Projection {
    float aspect;
    Mat44 matrix;
    uint8_t sources;
};

inline double elapsed_ms(Clock::time_point start) {
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}

struct Cost {
    uint32_t calls = 0;
    double ms = 0;
};

constexpr U node_stride = 0x38;
constexpr uint32_t max_nodes = 16384;

struct SourceSlot {
    U base, index;
    uint32_t capacity;
};

struct ProducerBoundary {
    U base = 0;
    uint32_t capacity = 0, count = 0;
    bool operator==(const ProducerBoundary&) const = default;
};

inline std::optional<ProducerBoundary> producer_boundary(U owner) {
    std::array<uint8_t, 0x4c> manager{};
    if (!read_metadata(manager.data(), owner + 0x510, manager.size()))
        return std::nullopt;
    ProducerBoundary result;
    std::memcpy(&result.capacity, manager.data(), sizeof(result.capacity));
    std::memcpy(&result.base, manager.data() + 8, sizeof(result.base));
    std::memcpy(&result.count, manager.data() + 0x48, sizeof(result.count));
    return result;
}

struct DenseSlot {
    std::atomic_flag busy{};
    bool pending = false;
    bool accepted = false; // Accessed only by the selector under Frame::mutex.

    void lock() {
        while (busy.test_and_set(std::memory_order_acquire))
            while (busy.test(std::memory_order_relaxed)) YieldProcessor();
    }

    void unlock() { busy.clear(std::memory_order_release); }
};

struct DenseLayout {
    U owner, base;
    uint32_t capacity;
    std::unique_ptr<DenseSlot[]> slots;
    std::unique_ptr<Placement[]> pending;
    std::unique_ptr<AcceptedPlacement[]> accepted;

    DenseLayout(U owner, U base, uint32_t capacity)
        : owner(owner), base(base), capacity(capacity), slots(std::make_unique<DenseSlot[]>(capacity)),
          pending(std::make_unique_for_overwrite<Placement[]>(capacity)),
          accepted(std::make_unique_for_overwrite<AcceptedPlacement[]>(capacity)) {}

    void reuse(U next_owner, U next_base) noexcept {
        owner = next_owner;
        base = next_base;
        for (uint32_t index = 0; index < capacity; ++index) {
            slots[index].pending = false;
            slots[index].accepted = false;
        }
    }

    std::optional<U> find(Key key) const {
        if (key.owner != owner || key.entry < base)
            return std::nullopt;
        const U offset = key.entry - base;
        const U index = offset / node_stride;
        if (index >= capacity || offset % node_stride != 0)
            return std::nullopt;
        return index;
    }

    void store(U index, const Placement& placement) {
        auto& slot = slots[index];
        std::lock_guard lock(slot);
        pending[index] = placement;
        slot.pending = true;
    }

    bool write(U index, SourceSlot hint, const Placement& placement, bool strict) {
        if (strict && (hint.base != base || hint.index != index || std::min(hint.capacity, max_nodes) != capacity))
            return false;
        store(index, placement);
        return true;
    }

    std::optional<Placement> load(U index) {
        auto& slot = slots[index];
        std::lock_guard lock(slot);
        if (!slot.pending)
            return std::nullopt;
        return pending[index];
    }
};

struct ProducerTotals {
    uint32_t dense = 0, keyed = 0;
    double ms = 0;
};

struct ProducerBatch {
    uint32_t catalog_nodes = 0;
    std::vector<NativeSceneLiveInstance> instances;
};

struct ProducerCosts {
    struct alignas(64) Lane {
        std::atomic<uint32_t> dense{0}, keyed{0};
        std::atomic<int64_t> ns{0};
    };

    std::atomic<uint32_t> next_lane{0};
    std::array<Lane, 32> lanes;

    void reset() noexcept {
        next_lane.store(0, std::memory_order_relaxed);
        for (auto& lane : lanes) {
            lane.dense.store(0, std::memory_order_relaxed);
            lane.keyed.store(0, std::memory_order_relaxed);
            lane.ns.store(0, std::memory_order_relaxed);
        }
    }

    void add(U generation, bool indexed, Clock::time_point start) {
        static thread_local ProducerCosts* current = nullptr;
        static thread_local U current_generation = 0;
        static thread_local uint32_t index = 0;
        if (current != this || current_generation != generation) {
            current = this;
            current_generation = generation;
            index = std::min(next_lane.fetch_add(1, std::memory_order_relaxed), uint32_t(lanes.size() - 1));
        }
        auto& lane = lanes[index];
        auto& count = indexed ? lane.dense : lane.keyed;
        const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count();
        if (index == lanes.size() - 1) {
            // Extra threads share one bounded overflow lane.
            count.fetch_add(1, std::memory_order_relaxed);
            lane.ns.fetch_add(ns, std::memory_order_relaxed);
        } else {
            count.store(count.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
            lane.ns.store(lane.ns.load(std::memory_order_relaxed) + ns, std::memory_order_relaxed);
        }
    }

    ProducerTotals total() const {
        ProducerTotals result;
        for (const auto& lane : lanes) {
            result.dense += lane.dense.load(std::memory_order_relaxed);
            result.keyed += lane.keyed.load(std::memory_order_relaxed);
            result.ms += lane.ns.load(std::memory_order_relaxed) / 1e6;
        }
        return result;
    }
};

struct Frame {
    struct KeyedSlot {
        Placement pending;
        AcceptedPlacement accepted;
        bool seen = false;
    };

    std::mutex mutex;
    std::shared_mutex producer_gate;
    std::atomic<DenseLayout*> indexed{nullptr};
    std::optional<DenseLayout> layout;
    bool layout_checked = false;
    std::unordered_map<Key, KeyedSlot, KeyHash> keyed;
    std::optional<Mat34> view;
    std::optional<std::array<float, 3>> view_eye;
    std::vector<Projection> projections;
    std::vector<const AcceptedPlacement*> selected;
    size_t instance_count = 0;
    uint32_t changed_nodes = 0;
    ProducerCosts producers;
    Cost cameras, accepts;
    bool failed = false;
    bool eye_conflict = false;
    std::atomic<bool> sealed{false};
    std::atomic<bool> late_producer{false};

    // The frame slot calls this with every lease from the old generation released.
    void reset() noexcept {
        indexed.store(nullptr, std::memory_order_relaxed);
        layout_checked = false;
        selected.clear();
        keyed.clear();
        view.reset();
        view_eye.reset();
        projections.clear();
        instance_count = 0;
        changed_nodes = 0;
        producers.reset();
        cameras = {};
        accepts = {};
        failed = false;
        eye_conflict = false;
        sealed.store(false, std::memory_order_relaxed);
        late_producer.store(false, std::memory_order_relaxed);
    }

    bool store(Key key, SourceSlot hint, const Placement& placement, bool strict = false) {
        if (auto* slots = indexed.load(std::memory_order_acquire)) {
            if (auto index = slots->find(key))
                return slots->write(*index, hint, placement, strict);
        }

        std::lock_guard lock(mutex);
        if (failed || sealed.load(std::memory_order_relaxed))
            return false;
        if (!layout_checked) {
            layout_checked = true;
            const auto capacity = std::min(hint.capacity, max_nodes);
            if (hint.base && hint.index < capacity && key.entry >= hint.base &&
                key.entry - hint.base == hint.index * node_stride) {
                if (layout && layout->capacity == capacity)
                    layout->reuse(key.owner, hint.base);
                else
                    layout.emplace(key.owner, hint.base, capacity);
                layout->store(hint.index, placement);
                indexed.store(&*layout, std::memory_order_release);
                return true;
            }
        }
        // Each (owner, node address) has one location for this frame, even if a later
        // enqueue supplies different hints for the same node. This preserves overwrites.
        auto* slots = indexed.load(std::memory_order_relaxed);
        if (auto index = slots ? slots->find(key) : std::nullopt)
            return slots->write(*index, hint, placement, strict);
        keyed[key].pending = placement;
        if (keyed.size() > max_nodes)
            failed = true;
        return false;
    }

    void accept_placement(const Placement& placement, AcceptedPlacement& previous, bool& seen, bool terrain) {
        if (seen) {
            const auto& first = previous.placement;
            if (previous.changed || (first.resource == placement.resource &&
                !std::memcmp(first.model.data(), placement.model.data(), sizeof(placement.model))))
                return;
            if (!terrain) {
                failed = true;
                return;
            }
            previous.changed = true;
            ++changed_nodes;
            if (first.terrain)
                instance_count -= first.terrain->sections.size();
            return;
        }
        previous = {placement, false};
        seen = true;
        if (placement.terrain) {
            // Both the indexed storage and keyed nodes keep accepted addresses stable until seal.
            selected.push_back(&previous);
            instance_count += placement.terrain->sections.size();
        }
    }

    // The selector reads only slots already published by the enqueue callback.
    void accept(Key key, bool terrain) {
        auto* slots = indexed.load(std::memory_order_relaxed);
        if (auto index = slots ? slots->find(key) : std::nullopt) {
            if (auto pending = slots->load(*index))
                accept_placement(*pending, slots->accepted[*index], slots->slots[*index].accepted, terrain);
            else
                failed = true;
            return;
        }
        const auto source = keyed.find(key);
        if (source == keyed.end()) {
            failed = true;
            return;
        }
        auto& slot = source->second;
        accept_placement(slot.pending, slot.accepted, slot.seen, terrain);
    }

    static void emit_instances(const Placement& placement, std::vector<NativeSceneLiveInstance>& result) {
        for (const auto& section : placement.terrain->sections) {
            NativeSceneLiveInstance instance{};
            instance.mesh = section.mesh;
            std::memcpy(instance.rgba, section.color.data(), sizeof(instance.rgba));
            std::memcpy(instance.model, placement.model.data(), sizeof(instance.model));
            result.push_back(instance);
        }
    }

    std::vector<NativeSceneLiveInstance> instances() const {
        std::vector<NativeSceneLiveInstance> result;
        result.reserve(instance_count);
        for (const auto* accepted : selected) {
            if (!accepted->changed)
                emit_instances(accepted->placement, result);
        }
        return result;
    }

    // Called with both the frame lock and the exclusive producer gate held.
    ProducerBatch producer_batch(ProducerBoundary boundary, ProducerTotals totals) const {
        const auto* slots = indexed.load(std::memory_order_acquire);
        if (!slots || !keyed.empty() || totals.keyed)
            throw std::runtime_error("expected one dense producer layout");
        if (boundary.base != slots->base || std::min(boundary.capacity, max_nodes) != slots->capacity ||
            !boundary.count || boundary.count > slots->capacity)
            throw std::runtime_error("invalid producer manager layout or count");
        if (totals.dense != boundary.count)
            throw std::runtime_error("producer callbacks do not match the manager count");
        ProducerBatch result;
        result.instances.reserve(boundary.count);
        for (uint32_t index = 0; index < boundary.count; ++index) {
            if (!slots->slots[index].pending)
                throw std::runtime_error("producer slots contain a gap");
            const auto& placement = slots->pending[index];
            if (placement.terrain) {
                ++result.catalog_nodes;
                emit_instances(placement, result.instances);
            }
        }
        if (result.instances.size() > NATIVE_SCENE_LIVE_MAX_INSTANCES)
            throw std::runtime_error("producer instances exceed the frame capacity");
        return result;
    }
};

class FrameLease {
public:
    FrameLease() = default;
    FrameLease(const FrameLease&) = delete;
    FrameLease& operator=(const FrameLease&) = delete;
    FrameLease(FrameLease&& other) noexcept
        : record(std::exchange(other.record, nullptr)), state(std::exchange(other.state, nullptr)) {}
    FrameLease& operator=(FrameLease&& other) noexcept {
        if (this == &other) return *this;
        release();
        record = std::exchange(other.record, nullptr);
        state = std::exchange(other.state, nullptr);
        return *this;
    }
    ~FrameLease() { release(); }

    explicit operator bool() const noexcept { return record != nullptr; }
    Frame* operator->() const noexcept { return record; }
    Frame& operator*() const noexcept { return *record; }

private:
    friend class FrameRing;

    FrameLease(Frame& frame, std::atomic<U>& slot) noexcept : record(&frame), state(&slot) {}
    void release() noexcept {
        if (state) state->fetch_sub(1, std::memory_order_acq_rel);
    }

    Frame* record = nullptr;
    std::atomic<U>* state = nullptr;
};

class FrameRing {
    static constexpr unsigned lease_bits = 16;
    static constexpr U initializing = (U{1} << lease_bits) - 1;

public:
    static constexpr size_t capacity = 4;
    static constexpr U max_frame_id = std::numeric_limits<U>::max() >> lease_bits;
    static_assert(max_frame_id == max_live_frame_id);

    FrameLease acquire(U frame_id) noexcept {
        if (!frame_id || frame_id > max_frame_id) return {};
        auto& slot = slots[frame_id % capacity];
        auto state = slot.state.load(std::memory_order_acquire);
        const U target = frame_id << lease_bits;
        for (;;) {
            const U generation = state & ~initializing;
            const U leases = state & initializing;
            if (generation == target) {
                if (leases == initializing) {
                    slot.state.wait(state, std::memory_order_acquire);
                    state = slot.state.load(std::memory_order_acquire);
                    continue;
                }
                if (leases == initializing - 1) return {};
                if (slot.state.compare_exchange_weak(state, state + 1, std::memory_order_acquire))
                    return FrameLease(slot.record, slot.state);
                continue;
            }
            if (generation > target) return {};
            // A loading frame can produce camera data without reaching the scene pass.
            // Four frames later, an unleased slot can be reused even if it was never sealed.
            if (leases) {
                const U current = slot.state.load(std::memory_order_acquire);
                if (state == current) return {};
                state = current;
                continue;
            }
            // This generation and its lease count change together. A callback with a
            // stale frame ID cannot borrow storage after this exclusive reset starts.
            if (slot.state.compare_exchange_weak(state, target | initializing, std::memory_order_acq_rel)) {
                slot.record.reset();
                slot.state.store(target + 1, std::memory_order_release);
                slot.state.notify_all();
                return FrameLease(slot.record, slot.state);
            }
        }
    }

private:
    struct Slot {
        Frame record;
        std::atomic<U> state{0};
    };

    std::array<Slot, capacity> slots;
};

inline FrameLease frame_data(U frame_id) {
    if (!frame_window().contains(frame_id)) return {};
    static FrameRing storage;
    return storage.acquire(frame_id);
}

template<class Update>
inline void observe(Frame& record, Cost& cost, Update update) {
    const auto start = Clock::now();
    std::lock_guard lock(record.mutex);
    if (record.failed || record.sealed.load(std::memory_order_relaxed))
        return;
    try {
        update();
    } catch (...) {
        record.failed = true;
    }
    ++cost.calls;
    cost.ms += elapsed_ms(start);
}

inline const TerrainModel* classify_model(U frame_id, U model, U resource) {
    struct Entry {
        Key key{};
        const TerrainModel* terrain = nullptr;
    };
    static thread_local U generation = 0;
    static thread_local std::array<Entry, 256> cache;
    if (generation != frame_id) {
        generation = frame_id;
        cache.fill({});
    }
    const Key key{model, resource};
    auto& entry = cache[(KeyHash{}(key) >> 3) % cache.size()];
    if (!(entry.key == key))
        entry = {key, identify_model(model, resource)};
    return entry.terrain;
}

inline void enqueue(U owner, U node, U base, U index, U model, U matrix) {
    const U frame_id = frame();
    auto record = frame_data(frame_id);
    if (!record || !model || !matrix)
        return;
    const bool strict = producer_only_requested();
    std::shared_lock producer_lock(record->producer_gate, std::defer_lock);
    if (strict) producer_lock.lock();
    if (record->sealed.load(std::memory_order_relaxed)) {
        if (strict && !record->late_producer.exchange(true, std::memory_order_relaxed))
            std::fprintf(stderr, "native scene live: producer-only frame %llu rejected: late producer\n",
                         static_cast<unsigned long long>(frame_id));
        return;
    }
    const auto start = Clock::now();
    try {
        Placement placement;
        placement.resource = nx::ld<U>(model + 0x18);
        copy(placement.model.data(), matrix, sizeof(placement.model));
        placement.terrain = classify_model(frame_id, model, placement.resource);
        const auto capacity = nx::ld<uint32_t>(owner + 0x510);
        const bool indexed = record->store({owner, node}, {base, index, capacity}, placement, strict);
        record->producers.add(frame_id, indexed, start);
    } catch (...) {
        std::lock_guard lock(record->mutex);
        record->failed = true;
    }
}

inline void look(U object, U dest, U caller) {
    auto record = frame_data(frame());
    if (!record || caller != (drum_requested() ? 0x7a8830 : 0x374b944))
        return;
    observe(*record, record->cameras, [&] {
        Mat34 matrix;
        copy(matrix.data(), dest, sizeof(matrix));
        if (record->view && std::memcmp(record->view->data(), matrix.data(), sizeof(matrix)))
            record->failed = true;
        record->view = matrix;
        if (caller == 0x7a8830 && grass_edge_requested() && !record->eye_conflict) {
            std::array<float, 3> eye{};
            if (!object || !read_metadata(eye.data(), object + 0x38, sizeof(eye)) ||
                !std::ranges::all_of(eye, [](float coordinate) { return std::isfinite(coordinate); }) ||
                (record->view_eye && std::memcmp(record->view_eye->data(), eye.data(), sizeof(eye)))) {
                record->eye_conflict = true;
                record->view_eye.reset();
            } else {
                record->view_eye = eye;
            }
        }
    });
}

inline void project(U object, U dest, U caller) {
    auto record = frame_data(frame());
    if (!record || (caller != 0x3883ab0 && caller != 0x37e567c))
        return;
    observe(*record, record->cameras, [&] {
        if (nx::ld<float>(object + 0x9c) != 100000.0f)
            return;
        const float aspect = nx::ld<float>(object + 0xb0);
        if (!std::isfinite(aspect))
            return;
        Projection projection{aspect, {}, static_cast<uint8_t>(caller == 0x3883ab0 ? 1 : 2)};
        copy(projection.matrix.data(), dest, sizeof(projection.matrix));
        for (auto& prior : record->projections)
            if (prior.aspect == aspect &&
                !std::memcmp(prior.matrix.data(), projection.matrix.data(), sizeof(projection.matrix))) {
                prior.sources |= projection.sources;
                return;
            }
        if (record->projections.size() < 16)
            record->projections.push_back(projection);
        else
            record->failed = true;
    });
}

// The caller holds the frame lock while choosing the projection for this render extent.
inline const Projection* primary_projection(Frame& record, double aspect) {
    const Projection* projection = nullptr;
    for (const auto& candidate : record.projections) {
        if (std::abs(candidate.aspect - aspect) > 1e-5) continue;
        if (projection && std::memcmp(projection->matrix.data(), candidate.matrix.data(), sizeof(Mat44)))
            record.failed = true;
        projection = &candidate;
    }
    return projection;
}

struct FramePublication {
    U frame_id = frame();
    U module_base;
    uint32_t width, height;
    std::optional<NativeSceneLiveDrum> deformation;
    std::optional<NativeSceneLiveGrass> grass;
    FrameLease record;
    bool published = false;
    FramePublication* previous = nullptr;
    static inline thread_local FramePublication* active = nullptr;

    FramePublication(const nx::CPU& cpu, U base)
        : module_base(base), width(static_cast<uint32_t>(cpu.x[3])), height(static_cast<uint32_t>(cpu.x[4])) {
        if (cpu.x[30] != base + 0x386d430 || !width || !height || !channel().ready())
            return;
        const bool producer_only = producer_only_requested();
        if ((drum_requested() || producer_only) && cpu.x[2] != 0)
            return;
        record = frame_data(frame_id);
        if (!record && frame_window().contains(frame_id)) {
            std::fprintf(stderr, "native scene live: unavailable terrain frame slot %llu\n",
                         static_cast<unsigned long long>(frame_id));
        }
        if (record) {
#if defined(NX_COMPILED_NATIVE_LIVE_ROOM) && defined(NX_COMPILED_NATIVE_LIVE_PLAYER)
            bool workbench = false;
#if defined(NX_COMPILED_NATIVE_PRESENT) && defined(NX_NATIVE_WORKBENCH_HUD)
            workbench = native_presentation::external_scene_requested() && native_diy_recipes::workbench_active(frame_id);
#endif
            if (workbench || (native_room_live::enabled() && native_room_live::has_room(frame_id))) {
                try {
                    std::optional<native_scene::RoomShadowCamera> room_shadow_camera;
#ifdef NX_COMPILED_NATIVE_ROOM_SHADOW_CAMERA
                    room_shadow_camera = native_scene::room_shadow_guest::finish_primary(frame_id, cpu, base);
#endif
                    publish_room(cpu.x[2] == 0 ? cpu.x[0] : 0, room_shadow_camera, workbench);
                } catch (const std::exception& error) {
                    std::fprintf(stderr, "native scene live room rejected: %s\n", error.what());
                }
                record = {};
                return;
            }
#ifdef NX_LIVE_FURNITURE
            native_room_live::leave_greenhouse_probe();
#endif
#endif
            if (drum_requested()) {
                deformation = read_deformation(base);
                observe_drum(cpu, base);
            }
#ifdef NX_COMPILED_NATIVE_LIVE_GRASS
            if (grass_requested()) grass = native_grass::read(base);
#endif
            if (producer_only) {
                try {
                    if (live_mode() != LiveMode::terrain)
                        throw std::runtime_error("opaque terrain catalog required");
                    std::unique_lock freeze(record->producer_gate);
                    seal(true);
                } catch (const std::exception& error) {
                    std::fprintf(stderr, "native scene live: producer-only frame %llu rejected: %s\n",
                                 static_cast<unsigned long long>(frame_id), error.what());
                } catch (...) {
                    std::fprintf(stderr, "native scene live: producer-only frame %llu rejected: unexpected failure\n",
                                 static_cast<unsigned long long>(frame_id));
                }
                record = {};
                return;
            }
            previous = active;
            active = this;
        }
    }

    FramePublication(const FramePublication&) = delete;
    FramePublication& operator=(const FramePublication&) = delete;
    ~FramePublication() {
        if (!record) return;
        active = previous;
        try {
            seal();
        } catch (...) {
            std::fprintf(stderr, "native scene live: could not seal terrain frame\n");
        }
    }

#if defined(NX_COMPILED_NATIVE_LIVE_ROOM) && defined(NX_COMPILED_NATIVE_LIVE_PLAYER)
    void publish_room(U active_renderer, std::optional<native_scene::RoomShadowCamera> room_shadow_camera, bool workbench) {
#ifdef NX_NATIVE_MODAL_ROOM_HUD
        static std::atomic<uint64_t> published_extent{};
#endif
        bool app_view = workbench;
#ifdef NX_NATIVE_WARDROBE_PREVIEW
        // The title submits room and preview groups separately. Let the
        // preview group publish this HUD before the room can seal the frame.
        const bool app_visible = native_presentation::external_scene_requested() && native_wardrobe::preview_panel(frame_id);
        const auto preview = app_visible ? native_menu_preview::wardrobe_camera(active_renderer) : std::nullopt;
        if (app_visible && !preview) return;
        app_view |= preview.has_value();
#endif
        Mat34 view;
        Mat44 camera;
        {
            std::unique_lock lock(record->mutex);
            if (record->sealed.load(std::memory_order_relaxed)) return;
            const auto* projection = primary_projection(*record, double(width) / height);
            if (!record->view || !projection || record->failed || app_view) {
#ifdef NX_NATIVE_MODAL_ROOM_HUD
                // This UI continues evaluating while the title suspends the room camera.
                const auto hud_extent = published_extent.load(std::memory_order_acquire);
                bool hud_visible = workbench;
#ifdef NX_NATIVE_WARDROBE_ROOM
                hud_visible |= native_wardrobe::active(frame_id);
#endif
                if (!record->failed && hud_extent && hud_visible) {
                    record->sealed.store(true, std::memory_order_relaxed);
                    lock.unlock();
                    std::optional<native_scene::MenuModelPreview> menu_preview;
#ifdef NX_NATIVE_WARDROBE_PREVIEW
                    if (preview) {
                        menu_preview = native_menu_preview::wardrobe_model(
                            frame_id, module_base, view_projection(preview->view, preview->projection));
                        if (menu_preview)
                            std::fprintf(stderr, "native scene menu model preview frame=%llu instances=%zu bones=%zu\n",
                                         static_cast<unsigned long long>(frame_id), menu_preview->instances.size(),
                                         menu_preview->bone_palette.size());
                    }
#endif
                    if (publish_hud(uint32_t(hud_extent >> 32), uint32_t(hud_extent), std::move(menu_preview))) return;
                    lock.lock();
                    record->sealed.store(false, std::memory_order_relaxed);
                }
#endif
                throw std::runtime_error("the room camera was unavailable at the scene pass");
            }
            // An offscreen group can arrive before the room camera resumes after a menu.
            record->sealed.store(true, std::memory_order_relaxed);
            view = *record->view;
            camera = view_projection(view, projection->matrix);
        }
        std::vector<NativeSceneLiveInstance> instances;
        std::vector<uint32_t> palette_offsets;
        std::vector<NativeSceneLiveBone> bones;
        std::vector<native_scene::SurfaceEmissionMotion> emission_motion;
        std::vector<native_scene::SurfaceEmissionMotion>* motion = nullptr;
#ifdef NX_COMPILED_NATIVE_PRESENT
        if (native_presentation::enabled() || native_presentation::external_scene_requested()) motion = &emission_motion;
#endif
        auto room = native_room_live::append(frame_id, view, instances, palette_offsets, bones, motion);
        if (!room.objects) throw std::runtime_error("the room model placements were unavailable at the scene pass");
        const auto room_instances = instances.size();
        const auto room_bones = bones.size();
        if (!native_player_live::append(frame_id, module_base, terrain_mesh_count, instances, palette_offsets, bones)) {
            instances.resize(room_instances);
            palette_offsets.resize(room_instances);
            bones.resize(room_bones);
        }
        if (bones.empty()) palette_offsets.clear();
        std::vector<NativeSceneLiveSprite> sprites;
#ifdef NX_COMPILED_NATIVE_LIVE_CLOCK
        if (native_hud_live::enabled())
            if (auto overlay = native_hud_live::compose(frame_id)) sprites = std::move(*overlay);
#endif
        const auto apps = append_application_overlays(frame_id, sprites);
#ifdef NX_COMPILED_NATIVE_LIVE_DIALOGUE
#if __has_include("native_diy_recipes.h")
        native_diy_recipes::append(frame_id, sprites);
#endif
        const auto ui = append_text_overlays(frame_id, sprites, room.facility.starts_with("IdrMarket"));
#endif
#if defined(NX_COMPILED_NATIVE_LIVE_ROAD_PICKER) && __has_include("native_nook_phone.h")
        native_nook_phone::append_wipe(frame_id, sprites);
#endif
        std::vector<float> foliage;
        const auto player_instances = instances.size() - room_instances;
        std::vector<native_scene::ParticleMaterialMotion> particle_motion;
#ifdef NX_COMPILED_NATIVE_REACTION_PARTICLES
        native_reaction_particles::append(frame_id, camera, instances, NATIVE_SCENE_LIVE_MAX_INSTANCES, {}, &particle_motion);
        if (!palette_offsets.empty()) palette_offsets.resize(instances.size(), UINT32_MAX);
#endif
        const auto indoor_lighting = native_scene::read_indoor_lighting(module_base, read_metadata);
        if (room_shadow_camera && (!indoor_lighting || !native_scene::room_shadow_matches_direction(
                *room_shadow_camera, indoor_lighting->lights.direction)))
            room_shadow_camera.reset();
        const auto indoor_surface = indoor_lighting ? native_scene::read_indoor_surface_environment(module_base, read_metadata)
                                                    : std::nullopt;
        std::optional<native_scene::IndoorLocalLights> local_lights;
        if (indoor_surface && (room.facility == "IdrMuseumEnt02" || room.facility == "IdrMuseumEnt03")) {
            const auto scene = native_grass::outdoor_scene(module_base, read_metadata);
            local_lights = native_scene::read_indoor_local_lights(module_base, scene, read_metadata);
        }
        if (room.probe && indoor_surface) {
            const auto eye = native_scene::fish2_probe_eye(native_grass::outdoor_scene(module_base, read_metadata), read_metadata);
            if (eye) room.probe->eye = *eye;
            else room.probe.reset();
        } else room.probe.reset();
        std::optional<native_scene::RoomShadeProjection> room_shade;
        if (indoor_surface && room.facility == "IdrMuseumInsect_0")
            room_shade = native_scene::read_room_shade_projection(module_base, active_renderer, read_metadata);
        std::optional<native_scene::RoomProbeScene> greenhouse_probe;
#ifdef NX_LIVE_FURNITURE
        greenhouse_probe = native_room_live::publish_greenhouse_probe(room, indoor_surface);
#endif
        std::optional<native_scene::HomeRoomProbeScene> home_room_probe;
#if defined(NX_COMPILED_NATIVE_HOME_ROOM_PROBE) && defined(NX_LIVE_FURNITURE)
        if (room.facility.empty() && !room.probe)
            home_room_probe = native_room_live::publish_home_room_probe(frame_id, indoor_lighting, indoor_surface);
#endif
        const auto status = channel().publish(frame_id, width, height, camera, instances, {}, palette_offsets, bones,
                                              {}, sprites, foliage, native_player_live::actor_catalog_sha256, {}, {}, {},
                                              std::move(emission_motion), std::move(particle_motion),
                                              {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, indoor_lighting, indoor_surface,
                                              std::move(room.probe), room_shade, room_shadow_camera, std::move(home_room_probe),
                                              std::move(greenhouse_probe), {}, std::move(local_lights));
        published = status == NATIVE_SCENE_LIVE_OK;
#ifdef NX_NATIVE_MODAL_ROOM_HUD
        if (published)
            published_extent.store(uint64_t(width) << 32 | height, std::memory_order_release);
#endif
        if (published) apps.report(frame_id);
#ifdef NX_COMPILED_NATIVE_LIVE_DIALOGUE
        if (published) ui.report(frame_id);
#endif
        std::fprintf(stderr, "native scene live room: frame %llu objects %zu instances %zu resident %zu status %d\n",
                     static_cast<unsigned long long>(frame_id), room.objects, room_instances, player_instances, status);
        if (room.skinned_meshes) {
            std::fprintf(stderr, "native scene live room skin: frame %llu instances %zu matrices %zu\n",
                         static_cast<unsigned long long>(frame_id), room.skinned_meshes, room_bones);
        }
        if (published && !room.facility.empty()) {
            std::fprintf(stderr, "native scene live facility: frame %llu shell %.*s objects %zu instances %zu resident %zu\n",
                         static_cast<unsigned long long>(frame_id), static_cast<int>(room.facility.size()),
                         room.facility.data(), room.objects, room_instances, player_instances);
        }
    }
#endif

    bool publish_hud([[maybe_unused]] uint32_t view_width = 0,
                     [[maybe_unused]] uint32_t view_height = 0,
                     [[maybe_unused]] std::optional<native_scene::MenuModelPreview> menu_preview = std::nullopt) {
#if defined(NX_COMPILED_NATIVE_PRESENT) && defined(NX_COMPILED_NATIVE_LIVE_PLAYER)
        if (!native_presentation::external_scene_requested()) return false;
        native_scene::TypedSceneFrame hud{.id = frame_id, .width = view_width ? view_width : width,
                                           .height = view_height ? view_height : height, .camera = {}};
        const auto apps = append_application_overlays(frame_id, hud.sprites);
#ifdef NX_COMPILED_NATIVE_LIVE_DIALOGUE
#if __has_include("native_diy_recipes.h")
        native_diy_recipes::append(frame_id, hud.sprites);
#endif
#endif
#ifdef NX_COMPILED_NATIVE_LIVE_DIALOGUE
        const auto text = hud.sprites.empty() ? TextOverlays{} : append_text_overlays(frame_id, hud.sprites);
#endif
#if defined(NX_COMPILED_NATIVE_LIVE_ROAD_PICKER) && __has_include("native_nook_phone.h")
        native_nook_phone::append_wipe(frame_id, hud.sprites);
#endif
#ifdef NX_NATIVE_WARDROBE_ROOM
        if (hud.sprites.empty()) native_wardrobe::append_cleared_background(frame_id, hud.sprites);
#endif
        // Publish only when the title evaluated a supported application this frame.
        if (hud.sprites.empty()) return false;
        const auto count = hud.sprites.size();
        hud.hud_only = true;
        hud.menu_preview = std::move(menu_preview);
        published = native_presentation::frames.publish(std::move(hud), native_player_live::actor_catalog_sha256) ==
                    NATIVE_SCENE_LIVE_OK;
        if (published) {
            apps.report(frame_id);
#ifdef NX_COMPILED_NATIVE_LIVE_DIALOGUE
            text.report(frame_id);
#endif
            std::fprintf(stderr, "native scene live HUD: frame %llu sprites %zu\n",
                         static_cast<unsigned long long>(frame_id), count);
        }
#endif
        return published;
    }

    void seal(bool producer_only = false) {
        const auto started = Clock::now();
        if (grass_requested() && !grass) {
            std::fprintf(stderr, "native scene live: grass source unavailable for frame %llu\n",
                         static_cast<unsigned long long>(frame_id));
            return;
        }
        Mat44 camera;
        std::optional<NativeSceneLiveGrassEdge> grass_edge;
        std::vector<NativeSceneLiveInstance> instances;
        ProducerTotals producers;
        Cost cameras, accepts;
        uint32_t enrolled = 0, catalog_nodes = 0;
        unsigned projection_sources = 0;
        {
            std::unique_lock lock(record->mutex);
            if (record->sealed.load(std::memory_order_relaxed))
                return;
            record->sealed.store(true, std::memory_order_relaxed);
            const auto* projection = primary_projection(*record, double(width) / height);
            if (producer_only && !record->view && projection && !record->failed && !record->instance_count) {
                lock.unlock();
                if (publish_hud()) return;
                lock.lock();
            }
            if (!record->view || !projection || (drum_requested() && !deformation) || record->failed ||
                record->instance_count > NATIVE_SCENE_LIVE_MAX_INSTANCES) {
                std::fprintf(stderr, "native scene live: incomplete terrain frame %llu "
                             "view=%d projection=%d drum=%d failed=%d instances=%zu\n",
                             static_cast<unsigned long long>(frame_id), int(record->view.has_value()),
                             int(projection != nullptr), int(deformation.has_value()), int(record->failed),
                             record->instance_count);
                if (producer_only)
                    throw std::runtime_error("camera, deformation or frame data unavailable at pass entry");
                return;
            }
            camera = view_projection(*record->view, projection->matrix);
#if defined(NX_COMPILED_NATIVE_LIVE_GRASS_EDGE) && defined(NX_COMPILED_NATIVE_PRESENT)
            if (grass && grass_edge_requested() && native_presentation::external_scene_requested() && record->view_eye)
                if (const auto ratio = native_grass::read_edge_ratio(module_base)) {
                    const auto& eye = *record->view_eye;
                    grass_edge = NativeSceneLiveGrassEdge{native_scene_extras::grass_edge_texture,
                                                          {eye[0], eye[1], eye[2]}, *ratio};
                }
#endif
            producers = record->producers.total();
            cameras = record->cameras;
            accepts = record->accepts;
            if (producer_only) {
                const auto* slots = record->indexed.load(std::memory_order_acquire);
                const auto boundary = slots ? producer_boundary(slots->owner) : std::nullopt;
                if (!boundary)
                    throw std::runtime_error("dense producer manager unavailable at pass entry");
                auto batch = record->producer_batch(*boundary, producers);
                if (producer_boundary(slots->owner) != boundary)
                    throw std::runtime_error("producer manager changed during publication");
                enrolled = boundary->count;
                catalog_nodes = batch.catalog_nodes;
                instances = std::move(batch.instances);
                projection_sources = projection->sources;
            } else {
                instances = record->instances();
            }
        }
        const auto terrain_instances = instances.size();
        std::array<bool, terrain_mesh_count> used_terrain_meshes{};
        if (live_mode() == LiveMode::terrain) {
            for (const auto& instance : instances) used_terrain_meshes[instance.mesh] = true;
        }
        std::vector<uint32_t> palette_offsets;
        std::vector<NativeSceneLiveBone> bones;
        std::vector<float> foliage_v;
#ifdef NX_COMPILED_NATIVE_LIVE_PLAYER
        if (native_player_live::enabled() && live_mode() == LiveMode::terrain) {
            palette_offsets.resize(terrain_instances, UINT32_MAX);
            if (native_player_live::append(frame_id, module_base, terrain_mesh_count, instances, palette_offsets, bones)) {
                std::fprintf(stderr, "native scene live player: frame %llu instances %zu matrices %zu\n",
                             static_cast<unsigned long long>(frame_id), instances.size() - terrain_instances, bones.size());
            } else {
                instances.resize(terrain_instances);
                palette_offsets.clear();
                bones.clear();
                std::fprintf(stderr, "native scene live player: frame %llu pose unavailable\n",
                             static_cast<unsigned long long>(frame_id));
            }
        }
#endif
#ifdef NX_COMPILED_NATIVE_LIVE_RIVER
        if (native_water_live::enabled() && live_mode() == LiveMode::terrain) {
            const auto before = instances.size();
            if (native_water_live::append(frame_id, native_scene_extras::river_mesh, instances)) {
                if (!palette_offsets.empty()) palette_offsets.resize(instances.size(), UINT32_MAX);
                std::fprintf(stderr, "native scene live river: frame %llu instances %zu\n",
                             static_cast<unsigned long long>(frame_id), instances.size() - before);
            }
        }
#endif
#ifdef NX_COMPILED_NATIVE_STREAM_LAYOUT
        const bool live_shore = stream_shoreline();
#else
        constexpr bool live_shore = false;
#endif
#ifdef NX_COMPILED_NATIVE_LIVE_FIELD_MAP
        field_terrain::Result field;
        if (native_field_grid::enabled() && live_mode() == LiveMode::terrain) {
            std::optional<uint32_t> river;
#ifdef NX_COMPILED_NATIVE_LIVE_RIVER
            if (native_water_live::enabled()) river = native_scene_extras::river_mesh;
#endif
            field = field_terrain::append(frame_id, instances, river, &foliage_v, deformation ? &camera : nullptr, live_shore);
            if (!palette_offsets.empty()) palette_offsets.resize(instances.size(), UINT32_MAX);
            if (field.fences) {
                static bool reported_fences = false;
                if (!reported_fences) {
                    reported_fences = true;
                    std::fprintf(stderr, "native scene live fences: frame %llu instances %zu\n",
                                 static_cast<unsigned long long>(frame_id), field.fences);
                }
            }
        }
#endif
#ifdef NX_COMPILED_NATIVE_LIVE_OAKS
        if (native_tree_live::enabled() && live_mode() == LiveMode::terrain) {
            const auto before = instances.size();
            palette_offsets.resize(before, UINT32_MAX);
#ifdef NX_COMPILED_NATIVE_LIVE_OAK_COLOR
            foliage_v.resize(before, NATIVE_SCENE_LIVE_NO_FOLIAGE);
            auto* rows = &foliage_v;
#else
            std::vector<float>* rows = nullptr;
#endif
            if (native_tree_live::append(frame_id, native_scene_extras::oak_mesh, native_scene_extras::oak_mesh_count,
                                         instances, palette_offsets, rows)) {
                std::fprintf(stderr, "native scene live oaks: frame %llu instances %zu\n",
                             static_cast<unsigned long long>(frame_id), instances.size() - before);
            }
            if (bones.empty()) palette_offsets.clear();
        }
#endif
#ifdef NX_COMPILED_NATIVE_STREAM_LAYOUT
        uint32_t layout_revision = 0;
        if (live_shore && live_mode() == LiveMode::terrain && instances.size() < NATIVE_SCENE_LIVE_MAX_INSTANCES) {
            layout_revision = publish_island_layout(frame_id);
            if (layout_revision) {
                instances.push_back({native_scene::island_layout::shoreline_tag | layout_revision,
                                     {1, 1, 1, 1}, {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0}});
                if (!palette_offsets.empty()) palette_offsets.push_back(UINT32_MAX);
            }
        }
#endif
#ifdef NX_COMPILED_NATIVE_LIVE_SHORE
        if (const auto* setting = std::getenv("NX_NATIVE_SCENE_LIVE_SHORE");
            !live_shore && setting && std::string_view(setting) == "1" && live_mode() == LiveMode::terrain) {
            const auto& shore = native_scene_extras::shore_instances;
            if (instances.size() + std::size(shore) <= NATIVE_SCENE_LIVE_MAX_INSTANCES) {
                instances.insert(instances.end(), std::begin(shore), std::end(shore));
                if (!palette_offsets.empty()) palette_offsets.resize(instances.size(), UINT32_MAX);
                std::fprintf(stderr, "native scene live shore: frame %llu instances %zu\n",
                             static_cast<unsigned long long>(frame_id), std::size(shore));
            }
        }
#endif
        [[maybe_unused]] std::optional<float> window_emission;
        std::vector<native_scene::SurfaceEmissionMotion> emission_motion;
#ifdef NX_COMPILED_NATIVE_LIVE_HOUSE
        if (native_house_live::enabled() && live_mode() == LiveMode::terrain) {
            const auto before = instances.size();
            palette_offsets.resize(before, UINT32_MAX);
            const auto house = native_house_live::append(frame_id, module_base, native_house_live::house_mesh_start,
                                                        instances, palette_offsets, window_emission, &emission_motion, &bones);
            using native_house_live::PublishedHouse;
            if (house != PublishedHouse::none) {
                std::fprintf(stderr, "native scene live house: frame %llu instances %zu\n",
                             static_cast<unsigned long long>(frame_id), instances.size() - before);
            }
            if (house == PublishedHouse::articulated) {
                std::fprintf(stderr, "native scene live door: frame %llu articulated\n",
                             static_cast<unsigned long long>(frame_id));
            }
            if (bones.empty()) palette_offsets.clear();
        }
#endif
#ifdef NX_COMPILED_NATIVE_LIVE_FOREGROUND
        if (native_foreground_live::enabled() && live_mode() == LiveMode::terrain) {
            const auto before = instances.size();
#ifdef NX_LIVE_EQUIPMENT_ASSETS
            const auto objects = native_foreground_live::append(frame_id, instances, foliage_v,
                native_furniture_source::winter_plant_reference, native_furniture_source::world_item_reference,
                native_furniture_source::excavation_reference, native_furniture_source::crop_reference);
#else
            const auto objects = native_foreground_live::append(frame_id, instances, foliage_v);
#endif
            if (objects) {
                if (!palette_offsets.empty()) palette_offsets.resize(instances.size(), UINT32_MAX);
                std::fprintf(stderr, "native scene live foreground: frame %llu objects %zu instances %zu\n",
                             static_cast<unsigned long long>(frame_id), objects, instances.size() - before);
            }
        }
#endif
        [[maybe_unused]] U outdoor_scene = 0;
#ifdef NX_COMPILED_NATIVE_PRESENT
        if (native_presentation::external_scene_requested()) {
            const auto services = pointer_at(pointer_at(module_base, 0x4ab2200), 0);
            outdoor_scene = pointer_at(pointer_at(services, 0x50), 0x88);
        }
#endif
#ifdef NX_COMPILED_NATIVE_LIVE_ROOM
        if (native_room_live::field_enabled() && live_mode() == LiveMode::terrain) {
            const auto before = instances.size();
            std::vector<native_scene::SurfaceEmissionMotion>* motion = nullptr;
#ifdef NX_COMPILED_NATIVE_PRESENT
            if (native_presentation::enabled() || native_presentation::external_scene_requested()) motion = &emission_motion;
#endif
            const auto night = motion ? native_sky_source::read_night_selector(outdoor_scene, read_metadata) : std::nullopt;
            const auto field = native_room_live::append(frame_id, std::nullopt, instances, palette_offsets, bones,
                                                        motion, night.value_or(0.f), &foliage_v,
                                                        grass ? grass->season : .5f);
            if (field.objects) {
                if (bones.empty()) palette_offsets.clear();
                std::fprintf(stderr, "native scene live field models: frame %llu objects %zu instances %zu skinned %zu\n",
                             static_cast<unsigned long long>(frame_id), field.objects,
                             instances.size() - before, field.skinned_meshes);
            }
        }
#endif
        std::vector<NativeSceneLiveSprite> sprites;
#ifdef NX_COMPILED_NATIVE_LIVE_CLOCK
        if (native_hud_live::enabled()) {
            if (auto overlay = native_hud_live::compose(frame_id)) {
                sprites = std::move(*overlay);
                std::fprintf(stderr, "native scene live clock: frame %llu sprites %zu\n",
                             static_cast<unsigned long long>(frame_id), sprites.size());
            }
        }
#endif
#ifdef NX_COMPILED_NATIVE_LIVE_MINIMAP
        if (native_minimap_live::enabled()) {
            static const auto* fingerprint = std::getenv("NX_NATIVE_SCENE_LIVE_MINIMAP_FINGERPRINT");
            const auto map = native_minimap_live::window(frame_id);
            bool appended = false;
            if (map) {
#ifdef NX_COMPILED_NATIVE_STREAM_LAYOUT
                if (stream_minimap()) {
                    if (!layout_revision) layout_revision = publish_island_layout(frame_id);
                    if (layout_revision) {
                        append_streamed_minimap(layout_revision, map->map_pos, map->rectangle, sprites);
                        append_minimap_markers(*map, sprites);
                        appended = true;
                    }
                } else
#endif
                    appended = fingerprint && native_minimap::append(fingerprint, true, map->map_pos, sprites);
            }
            std::fprintf(stderr, "native scene live minimap: frame %llu sprites %u\n",
                         static_cast<unsigned long long>(frame_id), unsigned(appended));
        }
#endif
        const auto apps = append_application_overlays(frame_id, sprites);
#ifdef NX_COMPILED_NATIVE_LIVE_ROAD_PICKER
#if __has_include("live_reaction_wheel_catalog.h")
#if __has_include("live_reaction_list_catalog.h")
        if (!native_reaction_list::append(frame_id, sprites))
#endif
        native_reaction_wheel::append(frame_id, sprites);
#endif
        const auto road_picker = native_road_picker::append(frame_id, sprites, grass ? grass->season : 0.f);
#endif
#ifdef NX_COMPILED_NATIVE_LIVE_DIALOGUE
#if __has_include("native_diy_recipes.h")
        native_diy_recipes::append(frame_id, sprites);
#endif
        const auto ui = append_text_overlays(frame_id, sprites);
#endif
#if defined(NX_COMPILED_NATIVE_STREAM_LAYOUT) && defined(NX_COMPILED_NATIVE_LIVE_MINIMAP)
        if (stream_minimap()) {
            if (const auto map = native_full_map::window(frame_id)) {
                if (!layout_revision) layout_revision = publish_island_layout(frame_id);
                const auto revision = layout_revision ? layout_revision :
                    last_island_layout_revision.load(std::memory_order_relaxed);
                if (revision) append_full_island_map(revision, *map, sprites);
            }
        }
#endif
#if defined(NX_COMPILED_NATIVE_LIVE_ROAD_PICKER) && __has_include("native_nook_phone.h")
        native_nook_phone::append_wipe(frame_id, sprites);
#endif
        std::vector<native_scene::ParticleMaterialMotion> particle_motion;
#ifdef NX_COMPILED_NATIVE_REACTION_PARTICLES
        std::optional<std::array<float, 4>> particle_drum;
        if (deformation) {
            particle_drum.emplace();
            std::ranges::copy(deformation->drum, particle_drum->begin());
        }
        native_reaction_particles::append(frame_id, camera, instances, NATIVE_SCENE_LIVE_MAX_INSTANCES,
                                          particle_drum, &particle_motion);
        if (!palette_offsets.empty()) palette_offsets.resize(instances.size(), UINT32_MAX);
#endif
        if (!foliage_v.empty()) foliage_v.resize(instances.size(), NATIVE_SCENE_LIVE_NO_FOLIAGE);
        const auto enqueue_start = Clock::now();
        std::string_view digest;
#ifdef NX_COMPILED_NATIVE_LIVE_PLAYER
        digest = native_player_live::actor_catalog_sha256;
#endif
        std::optional<native_scene::OutdoorLighting> lighting;
        std::optional<native_scene::SkyScatterParameters> sky;
        std::optional<native_scene::HouseEntranceEnvironment> entrance;
        std::optional<native_scene::ParkSkyAtmosphere> park_sky;
        std::optional<native_scene::ParkCloudState> park_clouds;
        std::optional<native_scene::SceneTone> scene_tone;
        std::optional<native_scene::VrMoonState> moon;
        std::optional<native_scene::ParkProbeSkyState> park_probe_sky;
        std::optional<native_scene::ParkProbeSurfaceState> park_probe_surface;
        std::optional<native_scene::ParkFacadeControls> park_facade_controls;
        std::optional<native_scene::ParkGroundLight> park_ground_light;
        std::optional<native_scene::ParkShadowZone> park_shadow_zone;
        std::optional<std::array<float, 4>> waterfall_flow;
        std::optional<native_scene::OceanWaves> ocean_waves;
#ifdef NX_COMPILED_NATIVE_PRESENT
        if (native_presentation::external_scene_requested()) {
            lighting = native_scene::read_outdoor_lighting(module_base, read_metadata);
            const auto scene = outdoor_scene;
            if (live_mode() == LiveMode::terrain) {
                waterfall_flow = native_waterfall::read_flow(scene, read_metadata);
                ocean_waves = native_scene::read_ocean_waves(scene, read_metadata);
            }
            park_sky = native_sky_source::read_park_sky_atmosphere(module_base, scene, read_metadata);
            if (park_sky) {
                sky = park_sky->scatter;
                scene_tone = native_scene_tone_source::read(module_base, width, height, read_metadata);
                if (live_mode() == LiveMode::terrain) {
                    park_probe_sky = native_sky_source::read_park_probe_sky(scene, read_metadata);
                    if (park_probe_sky) {
                        park_probe_surface = native_sky_source::read_park_probe_surface(scene, read_metadata);
                        park_facade_controls = native_sky_source::read_park_facade_controls(scene, read_metadata);
                        if (park_probe_surface && lighting && park_ground_light_requested())
                            park_ground_light = native_sky_source::read_park_ground_light(scene, read_metadata);
                        if (park_probe_surface && lighting && park_shadow_zone_requested())
                            park_shadow_zone = native_sky_source::read_park_shadow_zone(scene, read_metadata);
                    }
                }
            } else if (const auto input = native_sky_source::read(scene, read_metadata)) {
                sky = input->scatter;
            }
#if defined(NX_COMPILED_NATIVE_LIVE_ROOM) && defined(NX_LIVE_FURNITURE)
            if (park_sky && live_mode() == LiveMode::terrain) {
                park_clouds = native_room_live::park_clouds(frame_id, scene);
                moon = native_room_live::vr_moon(frame_id, scene);
            }
#endif
            entrance = native_house_entrance::read_environment(module_base, scene, read_metadata);
            if (entrance && window_emission) {
                entrance->window_emission = *window_emission;
                entrance->has_window_emission = 1;
            }
        }
#endif
        std::optional<native_scene::PlantWindFrame> plant_wind;
        std::optional<native_scene::FieldGrassWind> field_grass_wind;
        if (!instances.empty() && live_mode() == LiveMode::terrain)
            field_grass_wind = native_scene::read_field_grass_wind(outdoor_scene, read_metadata);
#if __has_include("native_field_plant_wind.h")
        if (!instances.empty() && live_mode() == LiveMode::terrain)
            plant_wind = native_field_plant_wind::snapshot(frame_id, outdoor_scene);
#endif
        const auto status = channel().publish(frame_id, width, height, camera, instances, deformation,
                                              palette_offsets, bones, grass, sprites, foliage_v, digest, grass_edge, lighting, sky,
                                              std::move(emission_motion), std::move(particle_motion),
                                              entrance, park_sky, park_clouds, scene_tone, moon,
                                              park_probe_sky, park_probe_surface, park_facade_controls, park_ground_light, park_shadow_zone,
                                              {}, {}, {}, {}, {}, {}, {}, waterfall_flow, {}, ocean_waves,
                                              std::move(plant_wind), field_grass_wind);
        published = producer_only && status == NATIVE_SCENE_LIVE_OK;
        if (status == NATIVE_SCENE_LIVE_OK) apps.report(frame_id);
#ifdef NX_COMPILED_NATIVE_LIVE_DIALOGUE
        if (status == NATIVE_SCENE_LIVE_OK) ui.report(frame_id);
#endif
#ifdef NX_COMPILED_NATIVE_LIVE_ROAD_PICKER
        if (road_picker && status == NATIVE_SCENE_LIVE_OK)
            std::fprintf(stderr, "native scene live road picker: frame %llu available %03x focus %d opacity %u\n",
                         static_cast<unsigned long long>(frame_id), road_picker->available, road_picker->focused,
                         road_picker->opacity);
#endif
#ifdef NX_COMPILED_NATIVE_LIVE_FIELD_MAP
        if (field.covered && status == NATIVE_SCENE_LIVE_OK)
            std::fprintf(stderr, "native scene live field grid: frame %llu covered %zu terrain %zu rivers %zu\n",
                         static_cast<unsigned long long>(frame_id), field.covered, field.added, field.water);
        if (field.transitioning && status == NATIVE_SCENE_LIVE_OK)
            std::fprintf(stderr, "native scene live field transition: frame %llu cells %zu\n",
                         static_cast<unsigned long long>(frame_id), field.transitioning);
        if (field.roads && status == NATIVE_SCENE_LIVE_OK)
            std::fprintf(stderr, "native scene live paths: frame %llu instances %zu\n",
                         static_cast<unsigned long long>(frame_id), field.roads);
        if (field.ground_designs && status == NATIVE_SCENE_LIVE_OK)
            std::fprintf(stderr, "native scene live ground designs: frame %llu instances %zu\n",
                         static_cast<unsigned long long>(frame_id), field.ground_designs);
#endif
        std::fprintf(stderr, "native scene live: frame %llu instances %zu status %d "
                     "producer_calls %u producer_ms %.3f camera_calls %u camera_ms %.3f "
                     "accept_calls %u accept_ms %.3f seal_ms %.3f enqueue_ms %.3f "
                     "producer_dense %u producer_keyed %u\n",
                     static_cast<unsigned long long>(frame_id), terrain_instances, status, producers.dense + producers.keyed,
                     producers.ms, cameras.calls, cameras.ms, accepts.calls, accepts.ms,
                     std::chrono::duration<double, std::milli>(enqueue_start - started).count(),
                     elapsed_ms(enqueue_start), producers.dense, producers.keyed);
        if (producer_only && status != NATIVE_SCENE_LIVE_OK)
            throw std::runtime_error("submit rejected producer-only terrain frame");
        if (producer_only)
            std::fprintf(stderr, "native scene live producers: frame %llu enrolled %u catalog_nodes %u "
                         "instances %zu projection_sources %u accept_calls %u\n",
                         static_cast<unsigned long long>(frame_id), enrolled, catalog_nodes, terrain_instances,
                         projection_sources, accepts.calls);
        if (deformation && status == NATIVE_SCENE_LIVE_OK)
            std::fprintf(stderr, "native scene live Drum: frame %llu\n", static_cast<unsigned long long>(frame_id));
        if (grass && status == NATIVE_SCENE_LIVE_OK)
            std::fprintf(stderr, "native scene live grass: frame %llu season %.9g\n",
                         static_cast<unsigned long long>(frame_id), double(grass->season));
        if (grass_edge && status == NATIVE_SCENE_LIVE_OK)
            std::fprintf(stderr, "native scene live grass edge: frame %llu ratio %.9g\n",
                         static_cast<unsigned long long>(frame_id), double(grass_edge->ratio));
        if (live_mode() == LiveMode::terrain) {
            std::fprintf(stderr, "native scene live terrain: frame %llu resident_meshes %u active_meshes %zu "
                         "instances %zu changed_nodes %u\n", static_cast<unsigned long long>(frame_id),
                         terrain_mesh_count, size_t(std::count(used_terrain_meshes.begin(), used_terrain_meshes.end(), true)),
                         terrain_instances,
                         record->changed_nodes);
        }
    }
};

inline void accepted(U owner, U node, uint32_t shader_pass) {
    const auto* scope = FramePublication::active;
    if (!scope || scope->frame_id != frame())
        return;
    const bool terrain = live_mode() == LiveMode::terrain;
    if (shader_pass && !terrain)
        return;
    auto& record = *scope->record;
    observe(record, record.accepts, [&] { record.accept({owner, node}, terrain); });
}
}
