#pragma once

#include "layout_atlas.h"

#include <array>
#include <cstdint>

namespace native_scene::tool_ring_atlas {

using layout_atlas::Artwork;
using layout_atlas::Cell;
inline constexpr uint32_t texture = 0x78000000;
inline constexpr unsigned width = 740, height = 354;
inline constexpr Cell cloud{1, 1, 192, 192}, halo{195, 1, 220, 220}, empty{417, 1, 106, 106},
    arrow{525, 1, 48, 48}, equipped{575, 1, 64, 64}, cursor{641, 1, 96, 96},
    title{1, 223, 128, 128};
inline constexpr std::array artwork{
    Artwork{"LRingMenuToolsBtn", "ClosetBalloon^s", cloud},
    Artwork{"LRingMenuTools", "RingMenuSignsEf_03^s", halo},
    Artwork{"LRingMenuToolsBtn", "RingMenuToolsIconInv^s", empty},
    Artwork{"LRingMenuToolsBtn", "RingMenuToolBaseKuchibashi^s", arrow},
    Artwork{"LRingMenuToolsBtn", "PocketMenuEquipIcon^_A", equipped},
    Artwork{"LRingMenuToolsBtn", "Cursor_02^w", cursor},
    Artwork{"LRingMenuItemName", "ItemBalloonBase^s", title},
};

constexpr std::array<float, 4> uv(Cell cell) noexcept {
    return {float(cell.x) / width, float(cell.y) / height,
            float(cell.x + cell.width) / width, float(cell.y + cell.height) / height};
}

}  // namespace native_scene::tool_ring_atlas
