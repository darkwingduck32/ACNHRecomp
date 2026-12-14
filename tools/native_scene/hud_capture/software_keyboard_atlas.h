#pragma once

#include "layout_atlas.h"

#include <array>
#include <cstdint>

namespace native_scene::software_keyboard_atlas {

using layout_atlas::Artwork;
using layout_atlas::Cell;
inline constexpr uint32_t texture = 0x74000000;
inline constexpr unsigned width = 512, height = 256;
inline constexpr Cell board_tl{1, 1, 48, 48}, board_tr{53, 1, 48, 48},
                      board_bl{105, 1, 48, 48}, board_br{157, 1, 48, 48},
                      key_tl{209, 1, 48, 48}, key_tr{261, 1, 48, 48},
                      key_bl{313, 1, 48, 48}, key_br{365, 1, 48, 48},
                      profile{1, 55, 128, 128}, shift{133, 55, 64, 64},
                      shift_active{201, 55, 64, 64}, erase{269, 55, 64, 64},
                      underline{337, 55, 25, 16}, switch_keys{369, 55, 64, 64},
                      white{437, 55, 4, 4};
inline constexpr std::array board{board_tl, board_tr, board_bl, board_br};
inline constexpr std::array key{key_tl, key_tr, key_bl, key_br};
inline constexpr std::array artwork{
    Artwork{"SwkbdBgKeytop", "SwkbdCornerKeytop^s", board_tl},
    Artwork{"SwkbdBgKeytop", "SwkbdCornerKeytop^s", board_tr, true},
    Artwork{"SwkbdBgKeytop", "SwkbdCornerKeytop^s", board_bl},
    Artwork{"SwkbdBgKeytop", "SwkbdCornerKeytop^s", board_br, true},
    Artwork{"SwkbdBtnEnter", "SwkbdCornerNmlLU^s", key_tl},
    Artwork{"SwkbdBtnEnter", "SwkbdCornerNmlLU^s", key_tr, true},
    Artwork{"SwkbdBtnEnter", "SwkbdCornerNmlLU^s", key_bl},
    Artwork{"SwkbdBtnEnter", "SwkbdCornerNmlLU^s", key_br, true},
    Artwork{"SwkbdTextAreaProfile", "DeviceIconProfile^w", profile},
    Artwork{"SwkbdBtnShift", "IcoShift_64^s", shift},
    Artwork{"SwkbdBtnShift", "IcoShiftRev_64^s", shift_active},
    Artwork{"SwkbdBtnBS", "IcoBS_64^s", erase},
    Artwork{"SwkbdTextAreaProfile", "SwkbdTextAreaUnderLine^s", underline},
    Artwork{"SwkbdBaseKeytopQwerty", "IcoArray_64^s", switch_keys},
    Artwork{"SwkbdBtn_Root", "White1x1^r", white},
};

inline constexpr std::array<float, 4> uv(Cell cell) {
    return {float(cell.x) / width, float(cell.y) / height,
            float(cell.x + cell.width) / width, float(cell.y + cell.height) / height};
}

} // namespace native_scene::software_keyboard_atlas
