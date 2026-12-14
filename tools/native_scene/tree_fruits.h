#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <string_view>

namespace native_scene {

struct TreeFruit {
    uint16_t item;
    std::string_view model;
};

inline constexpr std::array tree_fruits{
    TreeFruit{2213, "UnitIconPltFruitApple"},
    TreeFruit{2214, "UnitIconPltFruitOrange"},
    TreeFruit{2285, "UnitIconPltFruitPear"},
    TreeFruit{2286, "UnitIconPltFruitPeach"},
    TreeFruit{2287, "UnitIconPltFruitCherry"},
    TreeFruit{2288, "UnitIconPltFruitCoconut"},
};

inline constexpr const TreeFruit* tree_fruit(uint16_t item) {
    const auto found = std::ranges::find(tree_fruits, item, &TreeFruit::item);
    return found == tree_fruits.end() ? nullptr : &*found;
}

inline constexpr bool tree_fruit_model(std::string_view model) {
    return std::ranges::find(tree_fruits, model, &TreeFruit::model) != tree_fruits.end();
}

} // namespace native_scene
