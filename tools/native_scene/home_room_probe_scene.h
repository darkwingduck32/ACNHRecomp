#pragma once

#include "indoor_lighting.h"
#include "indoor_surface_environment.h"
#include "sky_capture/park_probe_illuminance.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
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

struct HomeRoomProbeAssetRef {
    HomeRoomProbeName model{}, finish{};
    uint32_t shape{};
    HomeRoomProbeName auxiliary_finish{};

    bool operator==(const HomeRoomProbeAssetRef&) const = default;
};

struct HomeRoomProbePlacement {
    uint32_t asset{};
    HomeRoomProbeMatrix world_from_model{};
    HomeRoomProbeRow base_uv{}, ao_uv{}, uv_translation{};
    uint32_t palette_offset{UINT32_MAX};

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

enum class HomeRoomProbeAssetKind { finish, shell, black, invalid };

inline HomeRoomProbeAssetKind home_room_probe_asset_kind(const HomeRoomProbeAssetRef& asset) {
    using Kind = HomeRoomProbeAssetKind;
    const auto model = home_room_probe_name(asset.model);
    const auto shape = asset.shape;
    const bool bare = asset.finish == HomeRoomProbeName{};
    const bool no_auxiliary = asset.auxiliary_finish == HomeRoomProbeName{};
    if (model == "BlackVR")
        return !shape && bare && no_auxiliary && valid_home_room_probe_name(asset.model, "Black") ? Kind::black : Kind::invalid;
    if (shape > UINT16_MAX || !valid_home_room_probe_name(asset.model, "RoomMdl")) return Kind::invalid;
    if (model == "RoomMdlCeling6x6" || (model == "RoomMdlEntranceNml2m" && !shape))
        return !shape && valid_home_room_probe_name(asset.finish, "RoomTexWall") &&
               valid_home_room_probe_name(asset.auxiliary_finish, "RoomTexCeling") ? Kind::shell : Kind::invalid;
    if (!no_auxiliary) return Kind::invalid;
    if (model == "RoomMdlCurtainNml")
        return !shape && valid_home_room_probe_name(asset.finish, "RoomTexCurtain") ? Kind::shell : Kind::invalid;
    if (model == "RoomMdlEntranceBothCover" || model == "RoomMdlWindowSquareCrossWood03")
        return bare && shape <= (model == "RoomMdlWindowSquareCrossWood03" ? 1u : 0u) ? Kind::shell : Kind::invalid;
    if (model == "RoomMdlEntranceNml2m" && shape == 1)
        return valid_home_room_probe_name(asset.finish, "RoomTexWall") ? Kind::shell : Kind::invalid;
    return valid_home_room_probe_name(asset.finish, "RoomTex") ? Kind::finish : Kind::invalid;
}

inline bool extended_home_room_probe(const HomeRoomProbeScene& scene) {
    return std::ranges::any_of(scene.assets, [](const auto& asset) {
        return home_room_probe_asset_kind(asset) != HomeRoomProbeAssetKind::finish;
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
    for (const auto& asset : scene.assets)
        if (home_room_probe_asset_kind(asset) == HomeRoomProbeAssetKind::invalid) return false;
    bool skinned = false;
    for (const auto& placement : scene.placements) {
        if (placement.asset >= scene.assets.size() || !finite(placement.world_from_model) ||
            !finite(placement.base_uv) || !finite(placement.ao_uv) || !finite(placement.uv_translation))
            return false;
        const bool curtain = home_room_probe_name(scene.assets[placement.asset].model) == "RoomMdlCurtainNml";
        const auto offset = placement.palette_offset;
        if (curtain) {
            if (offset > scene.bone_palette.size() || scene.bone_palette.size() - offset < home_room_probe_curtain_bones)
                return false;
            skinned = true;
        } else if (offset != UINT32_MAX) return false;
    }
    return skinned || scene.bone_palette.empty();
}

static_assert(sizeof(HomeRoomProbeAssetRef) == 196);
static_assert(sizeof(HomeRoomProbePlacement) == 104);

}  // namespace native_scene
