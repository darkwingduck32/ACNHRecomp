#pragma once

#include "entrance_environment.h"
#include "../sky_capture/outdoor_sky_environment.h"

#include <cstdint>
#include <optional>

namespace native_house_entrance {

inline void adjust_camera_fog(native_scene::HouseEntranceEnvironment& environment, bool soften,
                              bool view_relative, bool anchored_scattering, float zoom_offset) {
    if (std::isfinite(zoom_offset) && std::abs(zoom_offset) <= 10000.f) {
        if (view_relative && environment.dark_fog_color[3] > 0.f)
            environment.dark_fog_plane[3] -= zoom_offset * -environment.dark_fog_plane[2] *
                                             environment.fog_controls[0];
        if (anchored_scattering)
            environment.scatter_range[1] += zoom_offset;
    }
    if (soften) {
        environment.dark_fog_color[3] *= .6f;
        if (environment.scatter_controls[2] > 0.f)
            environment.scatter_controls[2] *= .75f;
    }
}

template<class Reader>
inline std::optional<native_scene::HouseEntranceEnvironment> read_environment(uint64_t base, uint64_t scene,
                                                                             const Reader& read) {
    const auto sky = native_sky_source::read_park_sky_environment(base, scene, read);
    if (!sky) return std::nullopt;
    float selector{};
    // This is the Common User0 row 80.w selector. Both day and night draws agree with the source field.
    if (!read(&selector, scene + 0x704, sizeof(selector)) || !(selector >= 0.f && selector <= 1.f))
        return std::nullopt;

    const auto pointer = [&](uint64_t address) {
        uint64_t result{};
        return address && read(&result, address, sizeof(result)) ? result : uint64_t{0};
    };
    const auto services = pointer(pointer(base + 0x4ab2200));
    const auto scene_map = services ? pointer(services + 0x50) : 0;
    if (!scene_map || pointer(scene_map + 0x88) != scene) return std::nullopt;
    const auto group = pointer(scene_map + 0xa0);
    const auto wrapper = group ? pointer(group + 0x280) : 0;
    const auto fog = wrapper ? pointer(wrapper + 8) : 0;
    if (!fog || pointer(fog) != base + 0x48bab50) return std::nullopt;

    // SceneEnvMgr updates the VolumetricEffect properties at 0x153de60..0x153df74.
    // The validated scalar and RGBA property getters return this + 0x24.
    const auto property = [&]<class T>(uint64_t offset, uint64_t table, uint64_t name, T& value) {
        return pointer(fog + offset) == base + table && pointer(fog + offset + 8) == base + name &&
               read(&value, fog + offset + 0x24, sizeof(value));
    };
    native_scene::HouseEntranceEnvironment environment{};
    uint8_t dark_enabled{};
    float near_distance{}, far_distance{}, intensity{};
    if (!property(0x1b8, 0x4802ff8, 0x3f91bb8, dark_enabled) || dark_enabled > 1 ||
        !property(0x320, 0x47fec70, 0x3f5c87a, near_distance) ||
        !property(0x350, 0x47fec70, 0x3fe46fd, far_distance) ||
        !property(0x380, 0x48045c8, 0x3fa0e7f, environment.dark_fog_color) ||
        !property(0x3c0, 0x47fec70, 0x3fbb233, intensity) ||
        !(far_distance > near_distance) || !std::isfinite(intensity) || intensity < 0.f)
        return std::nullopt;

    const float inverse_range = 1.f / (far_distance - near_distance);
    environment.dark_fog_color[3] = dark_enabled ? intensity : 0.f;
    environment.dark_fog_plane = {0.f, 0.f, -1.f, -near_distance * inverse_range};
    environment.fog_controls = {inverse_range, selector, 0.f, 0.f};
    environment.sun_direction = {sky->direction[0], sky->direction[1], sky->direction[2], 0.f};
    environment.sun_color = sky->light;
    environment.scatter_range = {sky->transition[1], sky->transition[2], 0.f, 0.f};
    environment.scatter_color = sky->lobes;
    environment.scatter_controls = {sky->lobes[3], sky->mie_lobe, sky->visibility[1], 0.f};
    return native_scene::valid_house_entrance_environment(environment) ? std::optional{environment} : std::nullopt;
}

}  // namespace native_house_entrance
