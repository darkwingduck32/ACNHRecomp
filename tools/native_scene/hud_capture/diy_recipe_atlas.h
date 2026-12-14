#pragma once

#include <array>
#include <cstdint>
#include <string_view>

namespace native_scene::diy_recipe_atlas {

// The viewer resolves this texture selector before validating the frame sprites.
inline constexpr uint32_t texture = 0x40000000;
inline constexpr uint32_t thumbnail_tag = 0x50000000, thumbnail_tag_mask = 0xf0000000;
enum class Thumbnail : uint8_t { recipe, cooking, material };

constexpr uint32_t thumbnail_key(std::string_view name, Thumbnail type) {
    uint32_t hash = (2166136261u ^ uint32_t(type)) * 16777619u;
    for (const char code : name) hash = (hash ^ uint8_t(code)) * 16777619u;
    return thumbnail_tag | (hash & ~thumbnail_tag_mask);
}

constexpr bool is_thumbnail(uint32_t texture) {
    return (texture & thumbnail_tag_mask) == thumbnail_tag;
}
inline constexpr unsigned width = 1024, height = 768;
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
                      can_cook{727, 639, 64, 64}, solid{529, 653, 1, 1};

constexpr std::array<float, 4> uv(Cell cell) {
    return {float(cell.x) / width, float(cell.y) / height,
            float(cell.x + cell.width) / width, float(cell.y + cell.height) / height};
}

}
