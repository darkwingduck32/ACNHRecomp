#pragma once

#include "layout_atlas.h"

#include <array>
#include <cstdint>

namespace native_scene::home_storage_atlas {

using layout_atlas::Artwork;
using layout_atlas::Cell;
inline constexpr uint32_t texture = 0x79000000;
inline constexpr unsigned width = 750, height = 580;
inline constexpr Cell paper{1, 1, 8, 8}, header{11, 1, 316, 256},
    category_center{329, 1, 98, 138},
    scroll_track{549, 1, 32, 32}, scroll_thumb{583, 1, 22, 22},
    empty{329, 141, 64, 64}, separator{395, 141, 16, 16},
    counter{549, 35, 128, 128},
    label{549, 165, 128, 128}, cursor{1, 259, 96, 96};
inline constexpr std::array category_names{
    "IconCatAll^s", "IconCatCeiling^s", "IconCatClothes^s", "IconCatEtc^s", "IconCatFishInsectDiveFish^s",
    "IconCatFloor^s", "IconCatFurniture^s", "IconCatGoods^s", "IconCatPlant^s", "IconCatRug^s",
    "IconCatWallMount^s", "IconCatWall^s",
};

constexpr Cell category(unsigned index) noexcept {
    return {uint16_t(1 + index % 6 * 102), uint16_t(357 + index / 6 * 102), 100, 100};
}

inline constexpr std::array artwork = [] {
    constexpr std::array chrome{
        Artwork{"Storage", "White_00^r", paper},
        Artwork{"Storage", "StorageHeader^w", header},
        Artwork{"Storage", "CmnCategoryBase_C^s", category_center},
        Artwork{"Storage", "WorkBenchScrollBarCorner^s", scroll_track},
        Artwork{"Storage", "WorkBenchScrollBar^s", scroll_thumb},
        Artwork{"LStorageBtn", "Maru64_00^s", empty},
        Artwork{"LStorageBtn", "Line^s", separator},
        Artwork{"Storage", "Maru256_00^s", counter},
        Artwork{"LPocketBalloon", "ItemBalloonBase^s", label},
        Artwork{"LRingMenuToolsBtn", "Cursor_02^w", cursor},
    };
    std::array<Artwork, chrome.size() + category_names.size()> entries;
    for (unsigned i = 0; i < chrome.size(); ++i) entries[i] = chrome[i];
    for (unsigned i = 0; i < category_names.size(); ++i)
        entries[chrome.size() + i] = Artwork{"LStorageCategory", category_names[i], category(i)};
    return entries;
}();

constexpr std::array<float, 4> uv(Cell cell) noexcept {
    return {float(cell.x) / width, float(cell.y) / height,
            float(cell.x + cell.width) / width, float(cell.y + cell.height) / height};
}

}  // namespace native_scene::home_storage_atlas
