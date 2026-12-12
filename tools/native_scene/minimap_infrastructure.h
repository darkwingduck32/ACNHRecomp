#ifndef NATIVE_SCENE_MINIMAP_INFRASTRUCTURE_H
#define NATIVE_SCENE_MINIMAP_INFRASTRUCTURE_H

#include <array>
#include <cstdint>
#include <optional>

namespace native_scene::minimap {

struct WindowProfile {
    int width;
    int capture_x;
};

// MapMini's MapPos keys select the standard layout and the two hotel layouts.
inline constexpr std::array<WindowProfile, 3> window_profiles{{{380, 0}, {405, -25}, {405, 0}}};
inline constexpr int window_height = 320;
inline constexpr int atlas_width = window_profiles.back().width + 2;
inline constexpr int atlas_stride = window_height + 2;
inline constexpr int atlas_height = window_profiles.size() * atlas_stride;

constexpr std::array<float, 4> window_uv(uint32_t map_pos) {
    const auto y = map_pos * atlas_stride + 1;
    return {1.f / atlas_width, float(y) / atlas_height,
            float(1 + window_profiles[map_pos].width) / atlas_width, float(y + window_height) / atlas_height};
}

inline std::optional<std::array<float, 4>> window_rectangle(uint32_t map_pos, std::array<float, 2> outer,
        std::array<float, 2> anchor, std::array<float, 2> size, std::array<float, 2> capture) {
    if (map_pos >= window_profiles.size()) return std::nullopt;
    const auto [width, capture_x] = window_profiles[map_pos];
    const auto [right, center_y] = anchor;
    if (size[0] != width || size[1] != window_height || right != outer[0] + 190 || center_y != outer[1] - 5 ||
        capture[0] != outer[0] + capture_x || capture[1] != outer[1]) return std::nullopt;

    const auto left = .5f + (right - width) / 1920, top = .5f - (center_y + window_height / 2) / 1080;
    const auto screen_right = .5f + right / 1920, bottom = .5f - (center_y - window_height / 2) / 1080;
    if (!(0 <= left && left < screen_right && screen_right <= 1 && 0 <= top && top < bottom && bottom <= 1))
        return std::nullopt;
    return std::array{left, top, screen_right, bottom};
}

enum class Structure : uint32_t { empty, plaza, incline, incline_frame, bridge, bridge_frame };

struct Decoration {
    Structure structure{};
    std::array<float, 2> size{}, center{};
    std::array<float, 4> transform{};
    float opacity{};
    bool operator==(const Decoration&) const = default;
};

// One plaza and up to ten bridges and ten inclines, each with an optional frame.
using Infrastructure = std::array<Decoration, 41>;
static_assert(sizeof(Decoration) == 40);

}  // namespace native_scene::minimap

#endif
