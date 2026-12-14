#pragma once

#include "interactive_tree.h"
#include "museum_rooms.h"

#include <string_view>

namespace native_scene {

inline std::string_view winter_plant_family(std::string_view model) {
    if (model == "PltTreeCedarDecoASnow" || model == "PltTreeCedarDecoBSnow") return "PltTreeCedarDeco";
    if (!model.starts_with("PltTree") && !model.starts_with("PltBush")) return {};
    const auto stage = model.find_first_of("01234", 7);
    if (stage == std::string_view::npos) return {};
    const auto suffix = model.substr(stage + 1);
    return suffix == "Snow" || suffix == "StumpSnow" ? model.substr(0, stage) : std::string_view{};
}


inline constexpr std::string_view countdown_board = "EvtobjCountdownBoard";
inline constexpr unsigned countdown_sections = 10;
inline constexpr bool countdown_animated_mask(unsigned shape) { return shape == 0; }

inline constexpr bool event_field_model(std::string_view name) {
    // The LED display registers its own sections with live texture transforms.
    return name.starts_with("Evtobj") && name != countdown_board && name != "EvtobjBlackVR" &&
           !name.starts_with("EvtobjRadioPosition") && name != "EvtobjShareTexture" && !name.ends_with("_pbc");
}

inline constexpr bool bulletin_bird_model(std::string_view name) {
    return name == "BbsBirdDay" || name == "BbsBirdDayWherearen" ||
           name == "BbsBirdNight" || name == "BbsBirdNightWherearen";
}

inline constexpr bool wild_insect_model(std::string_view name) {
    return name.starts_with("Insect") && name.size() > 6 && !name.ends_with("Museum") &&
           name != "InsectShareTexture" && name != "InsectAutumnLeaf" && !name.starts_with("InsectFeather") &&
           name != "InsectSakurapetal" && !name.starts_with("InsectSnowCrystal") && name != "InsectYutaroWisp";
}

inline constexpr std::string_view field_feather_model = "InsectFeather";
inline constexpr std::string_view field_wisp_model = "InsectYutaroWisp";

inline constexpr bool field_feather_palette_row(float row) {
    return row == 0.03125f || row == 0.09375f || row == 0.15625f || row == 0.21875f;
}

inline constexpr bool seasonal_collectible_model(std::string_view name) {
    return name == "InsectAutumnLeaf" || name == field_feather_model || name == "InsectFeatherRainbow" || name == "InsectSakurapetal" ||
           name == "InsectSnowCrystal" || name == "InsectSnowCrystalLarge";
}

inline constexpr bool snowball_field_model(std::string_view name) {
    return name == "SnowBall" || name == "SnowBallFaceC" || name == "SnowBall1Day" ||
           name == "SnowBall2Day" || name == "SnowBall3Day";
}

inline constexpr bool swimming_fish_model(std::string_view name) {
    constexpr std::string_view prefix = "FishShadow";
    if (!name.starts_with(prefix)) return false;
    const auto size = name.substr(prefix.size());
    return size == "J" || size == "K" || size == "L" || size == "LL" || size == "LLL" ||
           size == "M" || size == "S" || size == "SS" || size == "U" || size == "LSea" ||
           size == "LLSea" || size == "LLLSea" || size == "MSea" || size == "SSea" || size == "SSSea";
}

inline constexpr bool caught_fish_model(std::string_view name) {
    constexpr std::string_view prefix = "Fish";
    return name.starts_with(prefix) && name.size() > prefix.size() && !name.starts_with("FishShadow") &&
           !name.ends_with("Museum");
}

inline constexpr bool diving_creature_model(std::string_view name) {
    constexpr std::string_view prefix = "DiveFish";
    return name.starts_with(prefix) && name.size() > prefix.size() && name != "DiveFishShadow" &&
           !name.ends_with("Museum");
}

inline constexpr bool field_model_visibility(std::string_view name) {
    return event_field_model(name) || bulletin_bird_model(name) || wild_insect_model(name) || swimming_fish_model(name) ||
           caught_fish_model(name) || diving_creature_model(name) || seasonal_collectible_model(name) || snowball_field_model(name) ||
           name == field_wisp_model || interactive_tree(name);
}

inline constexpr bool construction_model(std::string_view name) {
    return name.starts_with("Strc") || name.starts_with("Bridge") || name.starts_with("Slope");
}

inline constexpr bool field_section_mask_model(std::string_view name) {
    return field_model_visibility(name) || construction_model(name) || !museum_rooms::archive(name).empty();
}

inline constexpr bool countdown_locale(std::string_view name) {
    if (!name.starts_with(countdown_board) || name.size() != countdown_board.size() + 5) return false;
    const auto suffix = name.substr(countdown_board.size());
    return suffix[0] == '_' && suffix[1] >= 'A' && suffix[1] <= 'Z' && suffix[2] >= 'A' && suffix[2] <= 'Z' &&
           suffix[3] >= 'a' && suffix[3] <= 'z' && suffix[4] >= 'a' && suffix[4] <= 'z';
}

}  // namespace native_scene
