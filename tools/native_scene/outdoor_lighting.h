#pragma once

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
    if (!base) return std::nullopt;
    const auto value = [&read]<class T>(uint64_t address) -> T {
        T result{};
        return address && read(&result, address, sizeof(result)) ? result : T{};
    };
    const auto pointer = [&](uint64_t address) { return value.template operator()<uint64_t>(address); };
    const auto outer = pointer(base + 0x4ab2200);
    const auto services = outer ? pointer(outer) : 0;
    const auto environment = services ? pointer(services + 0x58) : 0;
    const auto bank = environment ? pointer(environment + 0xe88) : 0;
    if (!bank) return std::nullopt;
    const auto count = value.template operator()<uint32_t>(bank + 0x4f20);
    const auto entries = pointer(bank + 0x4f28);
    const auto objects = pointer(bank + 0x4f38);
    if (!count || count > 4096 || !entries || !objects) return std::nullopt;
    const auto light = [&](uint64_t id_slot) {
        const auto slot = pointer(base + id_slot);
        const auto id_address = slot ? pointer(slot) : 0;
        int16_t id{};
        if (!id_address || !read(&id, id_address, sizeof(id)) || id < 0 || uint32_t(id) >= count)
            return uint64_t{0};
        const auto entry = value.template operator()<std::array<uint16_t, 2>>(entries + 4 * id);
        // The ID table and sparse object table have different capacities.
        return entry[1] && entry[0] < 4096 ? pointer(objects + 8 * entry[0]) : 0;
    };
    const auto direct = light(0x4abdc40);
    const auto hemisphere = light(0x4abd930);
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
