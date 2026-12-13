#pragma once

#include <cmath>

namespace native_scene {

// Evaluated controls for the stock scene resolve without a color LUT.
struct SceneTone {
    float log_exposure{};
    float saturation{1.0f};

    friend bool operator==(const SceneTone&, const SceneTone&) = default;
};

inline bool valid_scene_tone(const SceneTone& tone) {
    return std::isfinite(tone.log_exposure) && std::abs(tone.log_exposure) <= 16.f &&
           std::isfinite(tone.saturation) && std::abs(tone.saturation) <= 16.f;
}

} // namespace native_scene
