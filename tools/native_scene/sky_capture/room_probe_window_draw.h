#pragma once

#include <cmath>

namespace native_scene {

struct RoomProbeWindowControls {
    float gradient_u, gradient_blend, exposure;

    bool operator==(const RoomProbeWindowControls&) const = default;
};

inline bool valid_room_probe_window_controls(const RoomProbeWindowControls& state) {
    return std::isfinite(state.gradient_u) && std::isfinite(state.gradient_blend) &&
        std::isfinite(state.exposure) && state.exposure >= 0.f;
}

}  // namespace native_scene
