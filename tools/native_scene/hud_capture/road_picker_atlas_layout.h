#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace native_scene::road_picker_atlas {

struct Cell { uint16_t x, y, width, height; };
inline constexpr uint16_t width = 1024, height = 1024;
inline constexpr Cell panel{0, 0, 720, 236};
inline constexpr Cell locked{780, 244, 64, 64};
inline constexpr Cell locked_focused{852, 244, 64, 64};
inline constexpr Cell cursor{780, 316, 96, 96};
inline constexpr size_t controls = 12, season_bands = 8;

constexpr Cell option(size_t index, size_t band) {
    const auto cell = index < 2 && band ? controls + 2 * (band - 1) + index : index;
    return {uint16_t(2 + cell % 6 * 128), uint16_t(244 + cell / 6 * 128), 120, 120};
}

constexpr std::array<float, 4> uv(Cell cell) {
    return {float(cell.x) / width, float(cell.y) / height,
            float(cell.x + cell.width) / width, float(cell.y + cell.height) / height};
}

}  // namespace native_scene::road_picker_atlas
