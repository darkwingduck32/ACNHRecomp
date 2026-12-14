#pragma once

#include "../sky_capture/room_probe_proc_grass_wind.h"

namespace native_scene {

struct FieldGrassWind {
    RoomProbeProcGrassWind wind;
    std::array<float, 2> height_limits;  // Common[71].zw, full and retracted blade heights by world Z.
};
static_assert(sizeof(FieldGrassWind) == 64);

inline bool valid_field_grass_wind(const FieldGrassWind& field) {
    return valid_room_probe_proc_grass_wind(field.wind) &&
        std::ranges::all_of(field.height_limits, [](float value) { return std::isfinite(value); });
}

template<class Reader>
std::optional<FieldGrassWind> read_field_grass_wind(uint64_t scene, const Reader& read) {
    if (!scene) return {};
    const auto wind = read_room_probe_proc_grass_wind(scene, read);
    if (!wind) return {};
    FieldGrassWind field{*wind, {}};
    if (!read(field.height_limits.data(), scene + 0x68c, sizeof(field.height_limits)) ||
        !valid_field_grass_wind(field)) return {};
    return field;
}

}  // namespace native_scene
