#pragma once

#include <string_view>

namespace native_scene {

inline constexpr bool event_field_model(std::string_view name) {
    // The countdown display has a separate animated LED material. The radio
    // position models and VR overlay are helpers rather than outdoor geometry.
    return name.starts_with("Evtobj") && name != "EvtobjCountdownBoard" && name != "EvtobjBlackVR" &&
           !name.starts_with("EvtobjRadioPosition") && name != "EvtobjShareTexture" && !name.ends_with("_pbc");
}

}  // namespace native_scene
