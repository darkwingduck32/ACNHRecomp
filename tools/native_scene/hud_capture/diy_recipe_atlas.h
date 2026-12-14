#pragma once

#include <array>
#include <cstdint>
#include <string_view>

namespace native_scene::diy_recipe_atlas {

// The viewer resolves this texture selector before validating the frame sprites.
inline constexpr uint32_t texture = 0x40000000;
inline constexpr unsigned width = 1024, height = 1208;
struct Cell { unsigned x, y, width, height; };

inline constexpr std::array<std::string_view, 17> category_textures{
    "IconCatAll^s", "IconCatCanMakeBoth^s", "IconCatCanMake^s", "IconCatCeiling^s",
    "IconCatDessert^s", "IconCatFavorite^s", "IconCatFloorWall^s", "IconCatFood^s",
    "IconCatFurniture^s", "IconCatGoodsBag^s", "IconCatGoods^s", "IconCatRequest^s",
    "IconCatRing^s", "IconCatTool^s", "IconCatTradeBox^s", "IconCatWallMount^s", "IconCat_Season^s",
};

constexpr Cell category(unsigned index) {
    return {1 + index % 7 * 132, 1 + index / 7 * 132, 128, 128};
}

enum class Card : uint8_t { diy, cooking, tapestry, nook };
constexpr Cell card(Card kind) {
    return {1 + static_cast<unsigned>(kind) * 132, 397, 128, 192};
}

inline constexpr Cell background{529, 397, 128, 128}, paper{661, 397, 128, 128},
                      tab_bar{793, 397, 196, 138}, tab_label{529, 539, 96, 70},
                      cursor{659, 539, 96, 96}, side_cursor{759, 539, 96, 96},
                      divider{529, 639, 126, 8}, can_make{659, 639, 64, 64},
                      can_cook{727, 639, 64, 64}, solid{529, 653, 1, 1},
                      new_left{797, 639, 32, 64}, new_right{833, 639, 32, 64},
                      favorite{869, 639, 64, 64}, workbench_wood{1, 769, 768, 432},
                      craft_button{773, 769, 142, 120}, craft_quantity{773, 893, 142, 120},
                      craft_confirm{773, 1017, 176, 184}, craft_preview{919, 769, 100, 120},
                      craft_detail{919, 893, 100, 120}, workbench_card{1, 593, 112, 172},
                      quantity_picker{117, 593, 128, 144}, quantity_up{251, 593, 64, 32},
                      quantity_down{251, 631, 64, 32};

constexpr std::array<float, 4> uv(Cell cell) {
    return {float(cell.x) / width, float(cell.y) / height,
            float(cell.x + cell.width) / width, float(cell.y + cell.height) / height};
}

}
