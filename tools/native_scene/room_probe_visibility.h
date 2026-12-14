#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace native_scene {

using RoomProbePoint = std::array<float, 3>;
using RoomProbeClip = std::array<std::array<float, 4>, 4>;
using RoomProbeTransform = std::array<float, 12>;

struct RoomProbeBounds {
    RoomProbePoint center{}, extent{};
};

struct RoomProbeVolume {
    std::array<std::array<float, 4>, 6> planes{};
    uint32_t plane_count{};
    std::optional<RoomProbeBounds> bounds;
};

struct RoomProbeFaceVolume {
    RoomProbeClip clip_from_world{};
    RoomProbeVolume culling;
};

struct RoomProbeVolumeFrame {
    uint64_t first_source_frame{}, last_source_frame{};
    RoomProbePoint eye{};
    std::array<RoomProbeFaceVolume, 6> faces{};
    std::array<uint64_t, 6> face_source_frames{};
};

struct RoomProbeSubmesh {
    RoomProbeBounds local_bounds;
    uint32_t first_index{}, index_count{};
};

struct RoomProbeSubmeshes {
    uint32_t index_count{};
    std::vector<RoomProbeSubmesh> submeshes;
};

struct RoomProbeIndexRange {
    uint32_t first_submesh{}, submesh_count{}, first_index{}, index_count{};
    bool operator==(const RoomProbeIndexRange&) const = default;
};

inline std::optional<RoomProbeIndexRange> authored_room_probe_range(
    const RoomProbeSubmeshes& asset, uint16_t first, uint16_t count) {
    if (!asset.index_count || (!count && first)) return {};
    if (!count) return RoomProbeIndexRange{0, 0, 0, asset.index_count};
    const auto end = uint32_t{first} + count;
    if (end > asset.submeshes.size()) return {};
    const auto first_index = asset.submeshes[first].first_index;
    const auto& last = asset.submeshes[end - 1];
    return RoomProbeIndexRange{first, count, first_index, last.first_index + last.index_count - first_index};
}

inline bool finite_probe_coordinates(const auto& coordinates) {
    return std::ranges::all_of(coordinates, [](float value) { return std::isfinite(value); });
}

inline bool valid_probe_bounds(const RoomProbeBounds& bounds) {
    return finite_probe_coordinates(bounds.center) && finite_probe_coordinates(bounds.extent) &&
        std::ranges::all_of(bounds.extent, [](float value) { return value >= 0.f; });
}

inline bool valid_probe_volume(const RoomProbeVolume& volume) {
    return volume.plane_count <= volume.planes.size() &&
        std::ranges::all_of(std::span(volume.planes).first(volume.plane_count), [](const auto& plane) {
            return finite_probe_coordinates(plane);
        }) && (!volume.bounds || valid_probe_bounds(*volume.bounds));
}

inline RoomProbeBounds room_probe_world_bounds(const RoomProbeBounds& local, const RoomProbeTransform& transform) {
    RoomProbeBounds world;
    for (size_t axis = 0; axis < 3; ++axis) {
        const float* row = transform.data() + axis * 4;
        float center = local.center[0] * row[0];
        center = std::fma(local.center[1], row[1], center);
        world.center[axis] = std::fma(local.center[2], row[2], center) + row[3];
        world.extent[axis] = local.extent[0] * std::abs(row[0]) + local.extent[1] * std::abs(row[1]) +
                             local.extent[2] * std::abs(row[2]);
    }
    return world;
}

inline bool room_probe_in_volume(const RoomProbeBounds& bounds, const RoomProbeVolume& volume) {
    RoomProbePoint minimum{}, maximum{};
    for (size_t axis = 0; axis < 3; ++axis) {
        minimum[axis] = bounds.center[axis] - bounds.extent[axis];
        maximum[axis] = bounds.center[axis] + bounds.extent[axis];
        if (volume.bounds && (minimum[axis] > volume.bounds->center[axis] + volume.bounds->extent[axis] ||
                              maximum[axis] < volume.bounds->center[axis] - volume.bounds->extent[axis]))
            return false;
    }
    for (uint32_t i = 0; i < volume.plane_count; ++i) {
        const auto& plane = volume.planes[i];
        const float x = plane[0] * (plane[0] < 0.f ? maximum[0] : minimum[0]);
        const float y = plane[1] * (plane[1] < 0.f ? maximum[1] : minimum[1]);
        const float z = plane[2] * (plane[2] < 0.f ? maximum[2] : minimum[2]);
        if ((x + z) + y + plane[3] > 0.f) return false;
    }
    return true;
}

// The caller supplies shapes admitted by the original room actor roster.
// Greenhouse cube writers submit a whole single-submesh LOD or the first accepted contiguous run.
inline std::optional<RoomProbeIndexRange> select_greenhouse_probe_range(
    const RoomProbeSubmeshes& asset, const RoomProbeTransform& transform, const RoomProbeVolume& volume) {
    if (!asset.index_count || asset.submeshes.size() > UINT32_MAX ||
        !finite_probe_coordinates(transform) || !valid_probe_volume(volume)) return {};
    if (asset.submeshes.size() < 2)
        return RoomProbeIndexRange{0, static_cast<uint32_t>(asset.submeshes.size()), 0, asset.index_count};
    const auto admitted = [&](const RoomProbeSubmesh& submesh) {
        return room_probe_in_volume(room_probe_world_bounds(submesh.local_bounds, transform), volume);
    };
    const auto first = std::ranges::find_if(asset.submeshes, admitted);
    if (first == asset.submeshes.end()) return {};
    const auto after = std::find_if_not(first + 1, asset.submeshes.end(), admitted);
    const auto& last = *(after - 1);
    return RoomProbeIndexRange{static_cast<uint32_t>(first - asset.submeshes.begin()),
        static_cast<uint32_t>(after - first), first->first_index, last.first_index + last.index_count - first->first_index};
}

}  // namespace native_scene
