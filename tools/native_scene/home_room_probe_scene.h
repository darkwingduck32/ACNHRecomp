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
using HomeRoomProbeRow = std::array<float, 4>;
using HomeRoomProbeClip = std::array<HomeRoomProbeRow, 4>;
using HomeRoomProbeName = std::array<char, 64>;

struct HomeRoomProbeAssetRef {
    HomeRoomProbeName model{}, finish{};
    uint32_t shape{};

    bool operator==(const HomeRoomProbeAssetRef&) const = default;
};

struct HomeRoomProbePlacement {
    uint32_t asset{};
    std::array<float, 12> world_from_model{};
    HomeRoomProbeRow base_uv{}, ao_uv{}, uv_translation{};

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

inline bool valid_home_room_probe_scene(const HomeRoomProbeScene& scene) {
    const auto finite = [](const auto& values) {
        return std::ranges::all_of(values, [](float lane) { return std::isfinite(lane); });
    };
    if (!scene.room_identity || !scene.revision || !finite(scene.eye) ||
        !scene.room_size[0] || !scene.room_size[1] ||
        scene.assets.empty() || scene.assets.size() > max_home_room_probe_assets ||
        scene.placements.empty() || scene.placements.size() > max_home_room_probe_placements ||
        !valid_indoor_lighting(scene.lighting) || !valid_indoor_surface_environment(scene.environment) ||
        !valid_park_probe_illuminance(scene.illuminance)) return false;

    for (const auto& face : scene.faces)
        if (!std::ranges::all_of(face, finite)) return false;
    for (const auto& asset : scene.assets)
        if (!valid_home_room_probe_name(asset.model, "RoomMdl") ||
            !valid_home_room_probe_name(asset.finish, "RoomTex") || asset.shape > UINT16_MAX)
            return false;
    for (const auto& placement : scene.placements)
        if (placement.asset >= scene.assets.size() || !finite(placement.world_from_model) ||
            !finite(placement.base_uv) || !finite(placement.ao_uv) || !finite(placement.uv_translation))
            return false;
    return true;
}

static_assert(sizeof(HomeRoomProbeAssetRef) == 132);
static_assert(sizeof(HomeRoomProbePlacement) == 100);

}  // namespace native_scene
