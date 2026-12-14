#pragma once

#include "../sky_capture/room_probe_window_draw.h"

#include <cmath>
#include <cstdint>
#include <optional>

namespace native_scene {

// The greenhouse window path admits this specialization only when both fog gates are zero.
struct RoomProbeWindowLighting {
    float gradient_u, gradient_blend, exposure;
    float depth_fog_intensity, distance_scatter_intensity;

    RoomProbeWindowControls controls() const { return {gradient_u, gradient_blend, exposure}; }
};

inline bool valid_room_probe_window_lighting(const RoomProbeWindowLighting& lighting) {
    return valid_room_probe_window_controls(lighting.controls()) &&
        lighting.depth_fog_intensity == 0.f && lighting.distance_scatter_intensity == 0.f;
}

// The caller supplies the same-frame evaluated Env fog strength. The verified 3.0.3 Common
// packer supplies the other fields from this scene's own data before any shader dispatch.
template<class Reader>
std::optional<RoomProbeWindowLighting> read_room_probe_window_lighting(uint64_t scene, float depth_fog_intensity,
                                                                      const Reader& read) {
    RoomProbeWindowLighting lighting{.depth_fog_intensity = depth_fog_intensity};
    if (!scene || !read(&lighting.gradient_u, scene + 0x39c, sizeof(float)) ||
        !read(&lighting.gradient_blend, scene + 0x6e8, sizeof(float)) ||
        !read(&lighting.exposure, scene + 0x378, sizeof(float)) ||
        !read(&lighting.distance_scatter_intensity, scene + 0x3c0, sizeof(float)) ||
        !valid_room_probe_window_lighting(lighting)) return {};
    return lighting;
}

}  // namespace native_scene
