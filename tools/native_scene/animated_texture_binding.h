#pragma once

#include <array>
#include <cstdint>
#include <string_view>

namespace native_scene {

// The original archive and evaluated FSHP must agree before an animated binding is admitted.
inline constexpr std::array<std::string_view, 3> arcade_monitor_models{
    "FtrArcadegameShooting", "FtrArcadegameMahjong", "FtrArcadegameFight",
};
inline constexpr uint32_t arcade_monitor_shape = 2;
inline constexpr uint32_t arcade_monitor_sampler = 0;
inline constexpr std::string_view arcade_monitor_shape_name = "Monitor_low__mMonitor";
inline constexpr std::string_view arcade_monitor_material = "mMonitor";

inline constexpr bool arcade_monitor_model(std::string_view model) {
    for (auto known : arcade_monitor_models)
        if (model == known) return true;
    return false;
}

struct AnimatedTextureBinding {
    uint32_t shape;
    uint32_t sampler;
    uint64_t fingerprint;

    bool operator==(const AnimatedTextureBinding&) const = default;
};

inline constexpr bool arcade_monitor_binding(std::string_view model, const AnimatedTextureBinding& binding) {
    return arcade_monitor_model(model) && binding.shape == arcade_monitor_shape &&
           binding.sampler == arcade_monitor_sampler && binding.fingerprint;
}

} // namespace native_scene
