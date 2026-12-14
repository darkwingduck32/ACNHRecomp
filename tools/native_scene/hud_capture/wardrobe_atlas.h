#pragma once

#include "layout_atlas.h"

#include <array>
#include <cstdint>

namespace native_scene::wardrobe_atlas {

using layout_atlas::Artwork;
using layout_atlas::Cell;
inline constexpr uint32_t texture = 0x7a000000;
inline constexpr unsigned width = 720, height = 590;
inline constexpr Cell paper{1, 1, 8, 8}, pattern{11, 1, 280, 220}, player_back{293, 1, 174, 234},
    tab_back{469, 1, 98, 138}, empty{569, 1, 64, 64}, check{635, 1, 64, 64}, pocket{569, 67, 64, 64},
    cursor{1, 237, 96, 96}, caption{99, 237, 128, 128},
    scroll_track{469, 141, 32, 32}, scroll_thumb{503, 141, 22, 22};
inline constexpr std::array category_names{
    "IconCatAll^s", "IconCatClothes^s", "IconCatBottom^s", "IconCatOnepiece^s", "IconCatHat^s",
    "IconCatAccessory^s", "IconCatSocks^s", "IconCatShoes^s", "IconCatBag^s", "IconCatEtc^s",
};

constexpr Cell category(unsigned index) noexcept {
    return {uint16_t(1 + index % 5 * 106), uint16_t(371 + index / 5 * 106), 104, 104};
}

inline constexpr std::array artwork = [] {
    constexpr std::array chrome{
        Artwork{"LClosetBtn", "White_00^r", paper},
        Artwork{"LClosetBtn", "Maru64_00^s", empty},
        Artwork{"LClosetBtn", "IconCatCheck_64^s", check},
        Artwork{"LClosetBtn", "InteriorPocketMark^s", pocket},
        Artwork{.archive = "ClosetBG", .name = "ClosetPattern03^_A", .cell = pattern, .intensity_alpha = true},
        Artwork{"ClosetBG", "ClosetPlayerBgMask^s", player_back},
        Artwork{"Closet", "CmnCategoryBase_C^s", tab_back},
        Artwork{"Closet", "WorkBenchScrollBarCorner^s", scroll_track},
        Artwork{"Closet", "WorkBenchScrollBar^s", scroll_thumb},
        Artwork{"LRingMenuToolsBtn", "Cursor_02^w", cursor},
        Artwork{"LPocketBalloon", "ItemBalloonBase^s", caption},
    };
    std::array<Artwork, chrome.size() + category_names.size()> entries;
    for (unsigned i = 0; i < chrome.size(); ++i) entries[i] = chrome[i];
    for (unsigned i = 0; i < category_names.size(); ++i)
        entries[chrome.size() + i] = Artwork{"LClosetCatBtnS_00", category_names[i], category(i)};
    return entries;
}();

constexpr std::array<float, 4> uv(Cell cell) noexcept {
    return {float(cell.x) / width, float(cell.y) / height,
            float(cell.x + cell.width) / width, float(cell.y + cell.height) / height};
}

}  // namespace native_scene::wardrobe_atlas
