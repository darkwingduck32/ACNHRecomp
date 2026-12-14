#pragma once

#include "indoor_lighting.h"
#include "indoor_surface_environment.h"
#include "room_environment.h"
#include "sky_capture/park_probe_illuminance.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace native_scene {

inline constexpr uint32_t home_room_probe_face_count = 6;
inline constexpr uint32_t max_home_room_probe_assets = 512;
inline constexpr uint32_t max_home_room_probe_placements = 4096;
inline constexpr uint32_t max_home_room_probe_bones = 4096;
inline constexpr uint32_t home_room_probe_curtain_bones = 10;
using HomeRoomProbeRow = std::array<float, 4>;
using HomeRoomProbeClip = std::array<HomeRoomProbeRow, 4>;
using HomeRoomProbeName = std::array<char, 64>;
using HomeRoomProbeMatrix = std::array<float, 12>;

enum class HomeRoomProbeFloorAo : uint8_t { unspecified, floor_6x6, floor_8x8, floor_10x6 };

inline std::optional<std::array<uint16_t, 2>> home_room_probe_model_size(std::string_view model, std::string_view prefix) {
    if (!model.starts_with(prefix)) return {};
    model.remove_prefix(prefix.size());
    const auto split = model.find('x');
    if (split == model.npos) return {};
    const auto parse = [](std::string_view lane) -> uint16_t {
        if (lane.empty() || lane.front() == '0') return 0;
        uint16_t size{};
        const auto* end = lane.data() + lane.size();
        const auto value = std::from_chars(lane.data(), end, size);
        return value.ec == std::errc{} && value.ptr == end && (size == 4 || size == 6 || size == 8 || size == 10) ? size : 0;
    };
    const std::array size{parse(model.substr(0, split)), parse(model.substr(split + 1))};
    return size[0] && size[1] ? std::optional{size} : std::nullopt;
}

inline std::optional<uint16_t> home_room_probe_floor_shape(const std::array<uint16_t, 2>& size) {
    const auto supported = [](uint16_t extent) { return extent == 4 || extent == 6 || extent == 8; };
    if (!std::ranges::all_of(size, supported)) return {};
    return uint16_t{std::ranges::max(size) == 8};
}

struct HomeRoomProbeAssetRef {
    HomeRoomProbeName model{}, finish{};
    uint32_t shape{};
    HomeRoomProbeName auxiliary_finish{};
    HomeRoomProbeFloorAo floor_ao{};
    uint32_t environment_binding{};

    bool operator==(const HomeRoomProbeAssetRef&) const = default;
};

struct HomeRoomProbePlacement {
    uint32_t asset{};
    HomeRoomProbeMatrix world_from_model{};
    HomeRoomProbeRow base_uv{}, ao_uv{}, uv_translation{};
    uint32_t palette_offset{UINT32_MAX};
    HomeRoomProbeRow environment_controls{};

    bool operator==(const HomeRoomProbePlacement&) const = default;
};

// A completed evaluation of the original home cube, including the authored
// room layout and the light bank from the end of that same source generation.
struct HomeRoomProbeScene {
    uint64_t room_identity{}, revision{};
    std::array<float, 3> eye{};
    std::array<uint16_t, 2> room_size{};
    std::array<HomeRoomProbeClip, home_room_probe_face_count> faces{};
    IndoorLighting lighting{};
    IndoorSurfaceEnvironment environment{};
    ParkProbeIlluminance illuminance;
    std::vector<HomeRoomProbeAssetRef> assets;
    std::vector<HomeRoomProbePlacement> placements;
    std::vector<HomeRoomProbeMatrix> bone_palette;  // Evaluated world-from-bone rows in original skeleton order.
};

inline std::string_view home_room_probe_name(const HomeRoomProbeName& bytes) {
    return {bytes.data(), static_cast<size_t>(std::ranges::find(bytes, '\0') - bytes.begin())};
}

inline bool valid_home_room_probe_name(const HomeRoomProbeName& field, std::string_view prefix) {
    const auto name = home_room_probe_name(field);
    return name.starts_with(prefix) && name.size() > prefix.size() && name.size() < field.size() &&
        std::ranges::all_of(name, [](char c) {
            return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
        }) && std::all_of(field.begin() + name.size(), field.end(), [](char c) { return c == '\0'; });
}

enum class HomeRoomProbeAssetKind { finish, shell, environment, black, invalid };

inline bool home_room_probe_floor_ao_slot(std::string_view model, uint32_t shape) {
    return model.starts_with("RoomMdlFloor") || model.starts_with("RoomMdlCeling") ||
           (model == "RoomMdlEntranceNml2m" && shape == 0);
}

inline HomeRoomProbeAssetKind home_room_probe_asset_kind(const HomeRoomProbeAssetRef& asset) {
    using Kind = HomeRoomProbeAssetKind;
    const auto model = home_room_probe_name(asset.model);
    const auto shape = asset.shape;
    const bool bare = asset.finish == HomeRoomProbeName{};
    const bool no_auxiliary = asset.auxiliary_finish == HomeRoomProbeName{};
    if (asset.floor_ao > HomeRoomProbeFloorAo::floor_10x6 ||
        (asset.floor_ao != HomeRoomProbeFloorAo::unspecified && !home_room_probe_floor_ao_slot(model, shape)))
        return Kind::invalid;
    if (model == room_environment::archive)
        return !shape && bare && no_auxiliary && valid_home_room_probe_name(asset.model, "RoomMdl") &&
               std::ranges::all_of(room_environment::textures(asset.environment_binding), [](uint8_t slot) {
                   return slot < room_environment::texture_count;
               }) ? Kind::environment : Kind::invalid;
    if (asset.environment_binding) return Kind::invalid;
    if (model == "BlackVR")
        return !shape && bare && no_auxiliary && valid_home_room_probe_name(asset.model, "Black") ? Kind::black : Kind::invalid;
    if (shape > UINT16_MAX || !valid_home_room_probe_name(asset.model, "RoomMdl")) return Kind::invalid;
    if (model.starts_with("RoomMdlCeling") || (model == "RoomMdlEntranceNml2m" && !shape))
        return !shape && valid_home_room_probe_name(asset.finish, "RoomTexWall") &&
               valid_home_room_probe_name(asset.auxiliary_finish, "RoomTexCeling") ? Kind::shell : Kind::invalid;
    if (!no_auxiliary) return Kind::invalid;
    if (model == "RoomMdlCurtainNml")
        return !shape && valid_home_room_probe_name(asset.finish, "RoomTexCurtain") ? Kind::shell : Kind::invalid;
    if (model == "RoomMdlEntranceBothCover" || model == "RoomMdlWindowSquareCrossWood03")
        return bare && shape <= (model == "RoomMdlWindowSquareCrossWood03" ? 1u : 0u) ? Kind::shell : Kind::invalid;
    if (model == "RoomMdlEntranceNml2m" && shape == 1)
        return valid_home_room_probe_name(asset.finish, "RoomTexWall") ? Kind::shell : Kind::invalid;
    if (model == "RoomMdlStairsNml")
        return !shape && valid_home_room_probe_name(asset.finish, "RoomTexStairs") ? Kind::shell : Kind::invalid;
    if (model.starts_with("RoomMdlFloor")) {
        const auto size = home_room_probe_model_size(model, "RoomMdlFloor");
        return size && home_room_probe_floor_shape(*size) == shape &&
               valid_home_room_probe_name(asset.finish, "RoomTexFloor") ? Kind::finish : Kind::invalid;
    }
    return valid_home_room_probe_name(asset.finish, "RoomTex") ? Kind::finish : Kind::invalid;
}

inline bool extended_home_room_probe(const HomeRoomProbeScene& scene) {
    return std::ranges::any_of(scene.assets, [](const auto& asset) {
        return asset.floor_ao != HomeRoomProbeFloorAo::unspecified ||
               home_room_probe_asset_kind(asset) != HomeRoomProbeAssetKind::finish;
    });
}

inline bool home_room_probe_material_state(const HomeRoomProbeScene& scene) {
    return std::ranges::any_of(scene.assets, [](const auto& asset) {
        return asset.floor_ao != HomeRoomProbeFloorAo::unspecified || home_room_probe_name(asset.model) == room_environment::archive;
    });
}

inline bool valid_home_room_probe_scene(const HomeRoomProbeScene& scene) {
    const auto finite = [](const auto& values) {
        return std::ranges::all_of(values, [](float lane) { return std::isfinite(lane); });
    };
    if (!scene.room_identity || !scene.revision || !finite(scene.eye) ||
        !scene.room_size[0] || !scene.room_size[1] ||
        scene.assets.empty() || scene.assets.size() > max_home_room_probe_assets ||
        scene.placements.empty() || scene.placements.size() > max_home_room_probe_placements ||
        scene.bone_palette.size() > max_home_room_probe_bones || !std::ranges::all_of(scene.bone_palette, finite) ||
        !valid_indoor_lighting(scene.lighting) || !valid_indoor_surface_environment(scene.environment) ||
        !valid_park_probe_illuminance(scene.illuminance)) return false;

    for (const auto& face : scene.faces)
        if (!std::ranges::all_of(face, finite)) return false;
    for (const auto& asset : scene.assets) {
        if (home_room_probe_asset_kind(asset) == HomeRoomProbeAssetKind::invalid) return false;
        const auto model = home_room_probe_name(asset.model);
        if (model.starts_with("RoomMdlFloor") && home_room_probe_model_size(model, "RoomMdlFloor") != scene.room_size)
            return false;
        if (model.starts_with("RoomMdlCeling") && home_room_probe_model_size(model, "RoomMdlCeling") != scene.room_size)
            return false;
        if (home_room_probe_floor_ao_slot(model, asset.shape) && scene.room_size != std::array<uint16_t, 2>{6, 6} &&
            asset.floor_ao == HomeRoomProbeFloorAo::unspecified) return false;
    }
    bool skinned = false;
    for (const auto& placement : scene.placements) {
        if (placement.asset >= scene.assets.size() || !finite(placement.world_from_model) ||
            !finite(placement.base_uv) || !finite(placement.ao_uv) || !finite(placement.uv_translation))
            return false;
        const auto model = home_room_probe_name(scene.assets[placement.asset].model);
        if (model == room_environment::archive) {
            const auto& controls = placement.environment_controls;
            if (!finite(controls) || controls[3] < 0.f ||
                !std::all_of(controls.begin(), controls.begin() + 3, [](float value) { return value >= 0.f && value <= 1.f; }))
                return false;
        } else if (placement.environment_controls != HomeRoomProbeRow{}) return false;
        const bool curtain = model == "RoomMdlCurtainNml";
        const auto offset = placement.palette_offset;
        if (curtain) {
            if (offset > scene.bone_palette.size() || scene.bone_palette.size() - offset < home_room_probe_curtain_bones)
                return false;
            skinned = true;
        } else if (offset != UINT32_MAX) return false;
    }
    return skinned || scene.bone_palette.empty();
}

}  // namespace native_scene
