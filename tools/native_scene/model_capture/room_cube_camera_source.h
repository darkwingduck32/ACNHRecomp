#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>

namespace native_scene {

struct RoomCubeCamera {
    std::array<float, 12> view;
    std::array<float, 2> depth_range;

    std::array<float, 3> eye() const {
        return {
            -(view[0] * view[3] + view[4] * view[7] + view[8] * view[11]),
            -(view[1] * view[3] + view[5] * view[7] + view[9] * view[11]),
            -(view[2] * view[3] + view[6] * view[7] + view[10] * view[11]),
        };
    }

    std::array<std::array<float, 4>, 4> clip_from_world() const {
        std::array<std::array<float, 4>, 4> clip{};
        const auto [near_plane, far_plane] = depth_range;
        const float depth = far_plane / (far_plane - near_plane);
        for (size_t column = 0; column < 4; ++column) {
            clip[0][column] = view[column];
            clip[1][column] = -view[4 + column];
            clip[3][column] = -view[8 + column];
            clip[2][column] = depth * (clip[3][column] - (column == 3 ? near_plane : 0.f));
        }
        return clip;
    }
};

// The cube evaluator owns a bank of prepared rigid views. The per-face
// raster camera supplies near and far independently of the culling volume.
template<class Reader>
std::optional<RoomCubeCamera> read_room_cube_camera(const Reader& read, uint64_t owner,
                                                    uint32_t slot, uint64_t raster_camera, uint64_t* evaluated_block = nullptr) {
    if (!owner || !raster_camera || slot > 63) return {};
    uint32_t count{};
    uint64_t blocks{};
    if (!read(&count, owner + 0x10, sizeof(count)) || slot >= count ||
        !read(&blocks, owner + 0x18, sizeof(blocks)) || !blocks) return {};
    const uint64_t block = blocks + 0x410 * uint64_t{slot};
    RoomCubeCamera camera{};
    if (!read(camera.view.data(), block, sizeof(camera.view)) ||
        !read(camera.depth_range.data(), raster_camera + 0x98, sizeof(camera.depth_range)) ||
        !std::ranges::all_of(camera.view, [](float value) { return std::isfinite(value); })) return {};
    const auto [near_plane, far_plane] = camera.depth_range;
    if (!std::isfinite(far_plane) || !(near_plane > 0.f && far_plane > near_plane)) return {};
    if (evaluated_block) *evaluated_block = block;
    return camera;
}

}  // namespace native_scene
