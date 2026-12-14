#pragma once

#include <array>

namespace native_scene::pocket_atlas {

struct Cell { unsigned x, y, width, height; };

// Half-open cells in the spare strip of the runtime dialogue atlas.
inline constexpr unsigned extent = 1024;
inline constexpr Cell panel_20{224, 282, 190, 64}, panel_30{416, 282, 190, 64},
                      panel_40{608, 282, 190, 64}, slot{800, 282, 48, 48}, equipped{850, 282, 48, 48},
                      cursor{902, 282, 48, 48}, action_panel{952, 282, 66, 64};
inline constexpr Cell wallet_base{938, 8, 82, 48}, wallet_icon{938, 58, 64, 64};
inline constexpr Cell clothing_base{938, 124, 62, 62}, clothing_icon{938, 188, 48, 48},
                      clothing_panel{988, 188, 32, 48}, item_balloon{938, 238, 82, 40};
inline constexpr std::array panels{panel_20, panel_30, panel_40};

constexpr std::array<float, 4> uv(Cell cell) {
    return {float(cell.x) / extent, float(cell.y) / extent,
            float(cell.x + cell.width) / extent, float(cell.y + cell.height) / extent};
}

}  // namespace native_scene::pocket_atlas
