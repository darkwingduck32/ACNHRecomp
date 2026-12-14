#pragma once

#include <string_view>

namespace native_scene {

inline constexpr std::string_view rooted_crop_families[]{
    "PltVgtCarrot", "PltVgtPotato", "PltVgtPumpkin", "PltVgtSugarcane", "PltVgtTomato", "PltVgtWheat",
};
inline constexpr std::string_view rooted_crop_stages[]{"0", "1", "2", "3Lv1", "3Lv2", "3Lv3"};
inline constexpr std::string_view rooted_crop_soil = "PltVgtSoil";

inline constexpr std::string_view rooted_crop_archive(std::string_view model) {
    if (model == rooted_crop_soil) return rooted_crop_soil;
    for (const auto family : rooted_crop_families) {
        if (!model.starts_with(family)) continue;
        const auto stage = model.substr(family.size());
        for (const auto authored : rooted_crop_stages)
            if (stage == authored) return family;
    }
    return {};
}

} // namespace native_scene
