#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <string_view>

namespace native_scene {

struct HarvestedProduce {
    uint16_t item;
    std::string_view model;
};

inline constexpr std::array harvested_produce{
    HarvestedProduce{2570, "UnitIconPltVgtTomato"},
    HarvestedProduce{3029, "UnitIconPltVgtWheat"},
    HarvestedProduce{3034, "UnitIconPltVgtSugarcane"},
    HarvestedProduce{3039, "UnitIconPltVgtPotato"},
    HarvestedProduce{3044, "UnitIconPltVgtCarrot"},
    HarvestedProduce{3276, "UnitIconPltMushSplendid"},
    HarvestedProduce{3277, "UnitIconPltMushRound"},
    HarvestedProduce{3278, "UnitIconPltMushSlender"},
    HarvestedProduce{3279, "UnitIconPltMushFlat"},
    HarvestedProduce{3280, "UnitIconPltMushRare"},
};

inline constexpr const HarvestedProduce* harvested_produce_item(uint16_t item) {
    const auto found = std::ranges::find(harvested_produce, item, &HarvestedProduce::item);
    return found == harvested_produce.end() ? nullptr : &*found;
}

inline constexpr bool harvested_produce_model(std::string_view model) {
    return std::ranges::find(harvested_produce, model, &HarvestedProduce::model) != harvested_produce.end();
}

} // namespace native_scene
