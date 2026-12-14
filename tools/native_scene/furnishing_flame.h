#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace native_scene::furnishing_flame {

enum class Style { fireplace, campfire, bonfire };

struct Effect {
    std::string_view model, name;
    Style style;
    uint32_t ordinal, program;
    size_t emitter;
    std::string_view silhouette;
    uint64_t silhouette_id;
};

inline constexpr std::array effects{
    Effect{"FtrFireplace", "Ftr_Fireplace", Style::fireplace, 373, 0x36e, 0, "fire_silhouettekamado02", 0xf0e60638},
    Effect{"FtrCampfire", "Ftr_Campfire", Style::campfire, 304, 0x358, 2, "fire_silhouette04", 0x412699b7},
    Effect{"FtrBonfire", "Ftr_Bonfire", Style::bonfire, 297, 0x358, 1, "fire_silhouette03", 0x412699b0},
};
inline constexpr uint64_t noise_id = 0xdaf30f86, palette_id = 0x27ca5299;

inline const Effect* named(std::string_view name) {
    const auto match = std::ranges::find(effects, name, &Effect::name);
    return match == effects.end() ? nullptr : &*match;
}

}  // namespace native_scene::furnishing_flame
