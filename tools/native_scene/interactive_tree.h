#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <string_view>

namespace native_scene {

struct InteractiveTree {
    std::string_view archive;
    std::string_view model;
    std::string_view animations;
    uint32_t bones;
    bool graded = true;
};

inline constexpr std::array interactive_trees{
    InteractiveTree{"PltTreeOak", "PltTreeOak4Node", "PltTreeOakAnim", 6},
    InteractiveTree{"PltTreeOakSakura", "PltTreeOak4SakuraNode", "PltTreeOakAnim", 6, false},
    InteractiveTree{"PltTreeCedar", "PltTreeCedar4Node", "PltTreeCedarAnim", 5},
    InteractiveTree{"PltTreePalm", "PltTreePalm4Node", "PltTreePalmAnim", 6},
    InteractiveTree{"PltTreeBamboo", "PltTreeBamboo4Node", "PltTreeBambooAnim", 6},
};

inline constexpr const InteractiveTree* interactive_tree(std::string_view model) {
    const auto match = std::ranges::find(interactive_trees, model, &InteractiveTree::model);
    return match == interactive_trees.end() ? nullptr : &*match;
}

} // namespace native_scene
