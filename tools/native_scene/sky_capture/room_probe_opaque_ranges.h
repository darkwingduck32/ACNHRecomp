#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <string_view>

namespace native_scene {

using RoomProbeOpaqueHandle = uint32_t;
inline constexpr auto invalid_room_probe_opaque_handle = std::numeric_limits<RoomProbeOpaqueHandle>::max();

struct RoomProbeOpaqueAssetKey {
    std::string_view archive, model;
    uint32_t shape;
};

struct RoomProbeOpaqueRange {
    RoomProbeOpaqueHandle handle = invalid_room_probe_opaque_handle;
    uint32_t first_index{}, index_count{};
    std::array<float, 12> world_from_model{};

    bool operator==(const RoomProbeOpaqueRange&) const = default;
};

inline bool valid_room_probe_opaque_range(const RoomProbeOpaqueRange& range, uint32_t original_index_count) {
    return range.handle != invalid_room_probe_opaque_handle && range.index_count &&
        range.first_index % 3 == 0 && range.index_count % 3 == 0 &&
        range.first_index <= original_index_count && range.index_count <= original_index_count - range.first_index &&
        std::ranges::all_of(range.world_from_model, [](float lane) { return std::isfinite(lane); });
}

}  // namespace native_scene
