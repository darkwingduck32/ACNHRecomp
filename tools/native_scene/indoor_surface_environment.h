#pragma once

#include "terrain_material/grass_scene.h"

#include <algorithm>

namespace native_scene {

// The Park room surface programs share these evaluated Common inputs.
struct IndoorSurfaceEnvironment {
    std::array<float, 4> grass_u, grass_v;
    std::array<float, 4> probe_eye_gain;
    float season, grass_edge_ratio, probe_saturation, shadow_weight;
    std::array<float, 4> normal_and_bounce_controls; // Common[37].x, [17].x, [18].z, [65].x.
    std::array<float, 4> diffuse_controls; // Common[39].
    std::array<float, 4> shadow_falloff; // Common[87].xz and [66].yz.
};

inline bool valid_indoor_surface_environment(const IndoorSurfaceEnvironment& room) {
    const auto finite = [](const auto& values) {
        return std::ranges::all_of(values, [](float value) { return std::isfinite(value); });
    };
    const auto unit = [](float value) { return value >= 0.f && value <= 1.f; };
    return finite(room.grass_u) && finite(room.grass_v) && finite(room.probe_eye_gain) &&
           room.probe_eye_gain[3] >= 0.f && unit(room.season) && unit(room.grass_edge_ratio) &&
           unit(room.probe_saturation) && unit(room.shadow_weight) && finite(room.normal_and_bounce_controls) &&
           finite(room.diffuse_controls) && finite(room.shadow_falloff);
}

template<class Reader>
std::optional<IndoorSurfaceEnvironment> read_indoor_surface_environment(uint64_t base, const Reader& read) {
    const auto scene = native_grass::outdoor_scene(base, read);  // The same view slot owns the evaluated indoor scene.
    const auto grass = native_grass::read_projection(scene, read);
    if (!grass) return std::nullopt;
    IndoorSurfaceEnvironment room{};
    std::copy_n(grass->rows.begin(), room.grass_u.size(), room.grass_u.begin());
    std::copy_n(grass->rows.begin() + room.grass_u.size(), room.grass_v.size(), room.grass_v.begin());
    room.season = grass->season;
    // These lanes are copied to Common[16], [17].w, [18].x, and [20].x by the 3.0.3 packer.
    if (!read(room.probe_eye_gain.data(), scene + 0x360, sizeof(room.probe_eye_gain)) ||
        !read(&room.shadow_weight, scene + 0x37c, sizeof(float)) ||
        !read(&room.probe_saturation, scene + 0x380, sizeof(float)) ||
        !read(&room.grass_edge_ratio, scene + 0x39c, sizeof(float)) ||
        !read(&room.normal_and_bounce_controls[0], scene + 0x49c, sizeof(float)) ||
        !read(&room.normal_and_bounce_controls[1], scene + 0x370, sizeof(float)) ||
        !read(&room.normal_and_bounce_controls[2], scene + 0x388, sizeof(float)) ||
        !read(&room.normal_and_bounce_controls[3], scene + 0x62c, sizeof(float)) ||
        !read(room.diffuse_controls.data(), scene + 0x4b0, sizeof(room.diffuse_controls)) ||
        !read(&room.shadow_falloff[0], scene + 0x754, sizeof(float)) ||
        !read(&room.shadow_falloff[1], scene + 0x75c, sizeof(float)) ||
        !read(&room.shadow_falloff[2], scene + 0x640, 2 * sizeof(float)) || !valid_indoor_surface_environment(room))
        return std::nullopt;
    return room;
}

}  // namespace native_scene
