#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <type_traits>

namespace native_scene {

struct RoomShadowCamera {
    uint64_t source_frame{};
    // Untouched row-major guest matrices. Projection has OpenGL-style depth.
    std::array<float, 12> view{};
    std::array<float, 16> projection{};
    std::array<float, 3> light_direction{};
    uint32_t light_index{};
};

static_assert(std::endian::native == std::endian::little && sizeof(float) == 4);
static_assert(sizeof(RoomShadowCamera) == 136 && std::is_trivially_copyable_v<RoomShadowCamera>);

inline bool valid_room_shadow_camera(const RoomShadowCamera& camera, uint64_t source_frame) {
    if (!source_frame || camera.source_frame != source_frame || camera.light_index > UINT8_MAX)
        return false;
    const auto finite = [](float value) { return std::isfinite(value); };
    if (!std::ranges::all_of(camera.view, finite) || !std::ranges::all_of(camera.projection, finite) ||
        !std::ranges::all_of(camera.light_direction, finite)) return false;

    for (unsigned row = 0; row < 3; ++row) {
        const auto* axis = camera.view.data() + row * 4;
        const float length = axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2];
        if (length < 0.99f || length > 1.01f) return false;
        for (unsigned other = 0; other < row; ++other) {
            const auto* against = camera.view.data() + other * 4;
            const auto dot = axis[0] * against[0] + axis[1] * against[1] + axis[2] * against[2];
            if (std::abs(dot) > 0.01f) return false;
        }
    }
    for (unsigned axis = 0; axis < 3; ++axis)
        if (camera.view[8 + axis] != -camera.light_direction[axis]) return false;

    for (unsigned row = 0; row < 4; ++row) {
        const auto* start = camera.projection.data() + row * 4;
        if (std::none_of(start, start + 4, [](float component) { return component != 0.f; })) return false;
    }
    return true;
}

inline bool room_shadow_matches_direction(const RoomShadowCamera& camera, const std::array<float, 3>& direction) {
    // The light author normalizes again when preparing the shadow camera.
    for (unsigned axis = 0; axis < 3; ++axis)
        if (!(std::abs(camera.light_direction[axis] - direction[axis]) <= 1e-5f)) return false;
    return true;
}

}  // namespace native_scene
