#pragma once

#include "evaluated_environment_bank.h"

#include <array>
#include <cstdint>
#include <limits>
#include <optional>

namespace native_scene {

struct OutdoorLighting {
    std::array<float, 4> direct_color, sky_color, ground_color;
    std::array<float, 3> direction;
    float direct_intensity, hemisphere_intensity;
};

inline bool valid_environment_lighting(const OutdoorLighting& light) {
    const auto valid_color = [](const auto& color) {
        for (float component : color)
            if (!(component >= 0 && component <= 16)) return false;
        return true;
    };
    float direction_length_squared = 0;
    for (float component : light.direction) direction_length_squared += component * component;
    return valid_color(light.direct_color) && valid_color(light.sky_color) && valid_color(light.ground_color) &&
           light.direct_intensity >= 0 && light.direct_intensity <= std::numeric_limits<float>::max() / 16.f &&
           light.hemisphere_intensity >= 0 && light.hemisphere_intensity <= std::numeric_limits<float>::max() / 16.f &&
           direction_length_squared > 0.95f && direction_length_squared < 1.05f;
}

inline bool valid_outdoor_lighting(const OutdoorLighting& light) {
    return valid_environment_lighting(light) && light.direct_intensity <= 16 && light.hemisphere_intensity <= 16;
}

// ACNH 3.0.3 SceneEnvMgr resolves these two lights in the first environment
// bank at main+0x153d944 and main+0x153daf8. The light objects hold the
// evaluated palette, after clock, weather and override blending.
template<class Reader>
std::optional<OutdoorLighting> read_environment_lighting(uint64_t base, const Reader& read) {
    const auto bank = read_evaluated_environment_bank(base, read);
    if (!bank) return {};
    const auto direct = bank->object(base + 0x4abdc40, read);
    const auto hemisphere = bank->object(base + 0x4abd930, read);
    if (!direct || !hemisphere) return std::nullopt;

    OutdoorLighting result{};
    // The directional writer stores RGBA, power and direction at
    // 0x153d9ec..0x153d9fc and 0x153d7b0..0x153d7b8.
    // The hemisphere writer stores sky, ground and power at 0x153dbb4,
    // 0x153dbd0 and 0x153dbf4.
    if (!read(result.direct_color.data(), direct + 0x128, sizeof(result.direct_color)) ||
        !read(&result.direct_intensity, direct + 0x1a0, sizeof(float)) ||
        !read(result.direction.data(), direct + 0x1c0, sizeof(result.direction)) ||
        !read(result.sky_color.data(), hemisphere + 0x128, sizeof(result.sky_color)) ||
        !read(result.ground_color.data(), hemisphere + 0x150, sizeof(result.ground_color)) ||
        !read(&result.hemisphere_intensity, hemisphere + 0x178, sizeof(float)))
        return std::nullopt;

    return valid_environment_lighting(result) ? std::optional{result} : std::nullopt;
}

template<class Reader>
std::optional<OutdoorLighting> read_outdoor_lighting(uint64_t base, const Reader& read) {
    auto light = read_environment_lighting(base, read);
    if (light && !valid_outdoor_lighting(*light)) light.reset();
    return light;
}

}  // namespace native_scene
