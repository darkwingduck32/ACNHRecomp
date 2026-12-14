#pragma once

#include "../room_probe_visibility.h"

#include <map>
#include <string_view>

namespace native_scene {

inline constexpr std::array<std::string_view, 2> greenhouse_nameboard_models{
    "IdrObjNameBoardMuseumInsect0MetalPlate01", "IdrObjNameBoardMuseumInsect0MetalPlate02",
};

inline std::optional<size_t> greenhouse_nameboard_model(std::string_view model) {
    const auto found = std::ranges::find(greenhouse_nameboard_models, model);
    if (found == greenhouse_nameboard_models.end()) return {};
    return static_cast<size_t>(found - greenhouse_nameboard_models.begin());
}

struct RoomProbeNameboardSphere {
    RoomProbePoint center;
    float radius;
};

inline bool valid_room_probe_nameboard_sphere(const RoomProbeNameboardSphere& sphere) {
    return finite_probe_coordinates(sphere.center) && std::isfinite(sphere.radius) && sphere.radius > 0.f;
}

// The live FMDL contains the relocated original FSHP pointers. Read the center of the whole
// shape and its authored LOD-zero radius, after proving the one-shape, one-range layout.
template<class Reader>
std::optional<RoomProbeNameboardSphere> read_room_probe_nameboard_sphere(uint64_t model, const Reader& read) {
    const auto load = [&](auto& value, uint64_t address) { return read(&value, address, sizeof(value)); };
    uint64_t shape{}, mesh{}, boxes{}, radii{};
    uint32_t model_magic{}, shape_magic{};
    uint16_t shape_count{}, submeshes{};
    uint8_t bone_influences{}, lod_count{};
    if (!model || !load(model_magic, model) || model_magic != 0x4c444d46 ||
        !load(shape_count, model + 106) || shape_count != 1 || !load(shape, model + 40) || !shape ||
        !load(shape_magic, shape) || shape_magic != 0x50485346 ||
        !load(bone_influences, shape + 90) || bone_influences || !load(lod_count, shape + 91) || lod_count != 1 ||
        !load(mesh, shape + 24) || !mesh || !load(submeshes, mesh + 52) || submeshes != 1 ||
        !load(boxes, shape + 56) || !boxes || !load(radii, shape + 64) || !radii) return {};
    RoomProbeNameboardSphere sphere{};
    if (!load(sphere.center, boxes + 24) || !load(sphere.radius, radii) ||
        !valid_room_probe_nameboard_sphere(sphere)) return {};
    return sphere;
}

struct EvaluatedGreenhouseNameboard {
    size_t model;
    bool visible;
    RoomProbeTransform world_from_model;
    RoomProbeNameboardSphere sphere;
};

struct GreenhouseNameboardPose {
    uint64_t scene_heap{}, scene_parent{};
    EvaluatedGreenhouseNameboard evaluated;
};

struct GreenhouseNameboardFrame {
    uint64_t id = UINT64_MAX;
    uint64_t room_heap{}, room_parent{};
    std::map<uint64_t, GreenhouseNameboardPose> boards;
    bool fixed_writers{};

    bool owns(uint64_t frame, uint64_t active_heap) const {
        return room_heap && id == frame && room_heap == active_heap;
    }
};

// One frame is needed per scheduled cube face. Keep two sweeps plus the current frame
// without extending the main room's geometry, palettes or other frame state.
class GreenhouseNameboardHistory {
public:
    static constexpr size_t retained_frames = 2 * std::tuple_size_v<decltype(RoomProbeVolumeFrame::faces)> + 1;

    GreenhouseNameboardFrame* capture(uint64_t id) {
        auto& frame = slots_[id % retained_frames];
        if (frame.id != UINT64_MAX && frame.id > id) return nullptr;
        if (frame.id != id) frame = GreenhouseNameboardFrame{.id = id};
        return &frame;
    }

    const GreenhouseNameboardFrame& lookup(uint64_t id) const { return slots_[id % retained_frames]; }

private:
    std::array<GreenhouseNameboardFrame, retained_frames> slots_{};
};

inline std::optional<bool> greenhouse_nameboard_in_volume(const EvaluatedGreenhouseNameboard& board,
                                                         const RoomProbeVolume& volume) {
    if (board.model >= greenhouse_nameboard_models.size() || !valid_room_probe_nameboard_sphere(board.sphere) ||
        !finite_probe_coordinates(board.world_from_model) || !valid_probe_volume(volume) ||
        volume.plane_count != 6 || volume.bounds) return {};
    const auto& m = board.world_from_model;
    const auto dot = [](RoomProbePoint a, RoomProbePoint b) {
        return std::fma(a[2], b[2], std::fma(a[1], b[1], a[0] * b[0]));
    };
    const RoomProbePoint x{m[0], m[4], m[8]}, y{m[1], m[5], m[9]}, z{m[2], m[6], m[10]};
    const float scale_squared = dot(x, x);
    const float tolerance = scale_squared * 1e-4f;
    if (!std::isfinite(scale_squared) || scale_squared <= 0.f ||
        std::abs(dot(y, y) - scale_squared) > tolerance || std::abs(dot(z, z) - scale_squared) > tolerance ||
        std::abs(dot(x, y)) > tolerance || std::abs(dot(x, z)) > tolerance || std::abs(dot(y, z)) > tolerance) return {};
    const auto center = room_probe_world_bounds({board.sphere.center, {}}, m).center;
    const float radius = board.sphere.radius * std::sqrt(scale_squared);
    if (!finite_probe_coordinates(center) || !std::isfinite(radius)) return {};
    return board.visible && std::ranges::all_of(volume.planes, [&](const auto& plane) {
        const RoomProbePoint normal{plane[0], plane[1], plane[2]};
        return dot(center, normal) + plane[3] <= radius * std::sqrt(dot(normal, normal));
    });
}

} // namespace native_scene
