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
inline constexpr Cell label_cap{780, 420, 128, 128};
inline constexpr Cell label_cap_right{780, 662, 128, 128};
inline constexpr Cell label_beak{780, 552, 170, 32};
inline constexpr Cell guide_cap{780, 588, 48, 70};
inline constexpr Cell guide_cap_right{920, 588, 48, 70};
inline constexpr std::array<Cell, 6> guide_icons{{{832, 588, 40, 40}, {876, 588, 40, 40},
                                                {832, 800, 40, 40}, {876, 800, 40, 40},
                                                {920, 800, 40, 40}, {964, 800, 40, 40}}};
inline constexpr char16_t first_guide_icon = u'\ue0e0';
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
