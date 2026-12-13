#pragma once

#include "sky_capture/park_probe_illuminance.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace native_scene {

enum class RoomProbeProxyId : uint32_t {
    fish2_env_only = 1,
    fish2_wall = 2,
};

struct RoomProbeProxySpec {
    RoomProbeProxyId id;
    std::string_view archive, model, shape;
    uint32_t ordinal;
};

inline constexpr std::string_view fish2_probe_room = "IdrMuseumFish_2";
inline constexpr auto room_probe_proxies = std::to_array<RoomProbeProxySpec>({
    {RoomProbeProxyId::fish2_env_only, fish2_probe_room, "IdrMuseumFish2Structure01", "EnvOnly__mEnvWall", 2},
    {RoomProbeProxyId::fish2_wall, fish2_probe_room, "IdrMuseumFish2Structure02", "Wall__mEnvWall", 3},
});
inline constexpr uint32_t max_room_probe_placements = static_cast<uint32_t>(room_probe_proxies.size());

inline constexpr const RoomProbeProxySpec* room_probe_proxy_spec(RoomProbeProxyId id) {
    const auto proxy = std::ranges::find(room_probe_proxies, id, &RoomProbeProxySpec::id);
    return proxy == room_probe_proxies.end() ? nullptr : &*proxy;
}

struct RoomProbePlacement {
    RoomProbeProxyId id;
    std::array<float, 12> transform;

    bool operator==(const RoomProbePlacement&) const = default;
};

struct RoomProbeFrame {
    uint64_t room_identity{};
    std::array<float, 3> eye{};
    std::vector<RoomProbePlacement> placements;
    ParkProbeIlluminance illuminance{};

    bool operator==(const RoomProbeFrame&) const = default;
};

struct RoomProbeProxySource {
    std::vector<std::array<float, 3>> positions;
    std::vector<uint32_t> indices;
    std::array<float, 4> color;
};

inline bool finite_room_probe_values(const auto& values) {
    return std::ranges::all_of(values, [](float value) { return std::isfinite(value); });
}

inline bool valid_room_probe_frame(const RoomProbeFrame& frame) {
    if (!frame.room_identity || !finite_room_probe_values(frame.eye) ||
        frame.placements.size() != max_room_probe_placements || !valid_park_probe_illuminance(frame.illuminance)) return false;
    for (size_t index = 0; index < frame.placements.size(); ++index) {
        const auto& placement = frame.placements[index];
        if (placement.id != room_probe_proxies[index].id || !finite_room_probe_values(placement.transform)) return false;
    }
    return true;
}

inline bool valid_room_probe_source(const RoomProbeProxySource& source) {
    return !source.positions.empty() && source.positions.size() <= UINT32_MAX &&
        !source.indices.empty() && source.indices.size() <= UINT32_MAX && source.indices.size() % 3 == 0 &&
        std::ranges::all_of(source.positions, [](const auto& point) { return finite_room_probe_values(point); }) &&
        std::ranges::all_of(source.indices, [&](uint32_t index) { return index < source.positions.size(); }) &&
        std::ranges::all_of(source.color, [](float value) { return value >= 0.f && value <= 1.f; }) &&
        source.color[3] == 1.f;
}

}  // namespace native_scene
