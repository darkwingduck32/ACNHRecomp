#pragma once

#include "room_probe_opaque_draw.h"

#include <algorithm>
#include <cmath>
#include <optional>

namespace native_scene {

struct alignas(16) RoomProbeProcGrassWind {
    RoomProbeOpaqueRow wave, gust;
    RoomProbeOpaqueRow phase;  // Evaluated phase, amplitude and high-frequency contribution.

    bool operator==(const RoomProbeProcGrassWind&) const = default;
};

inline bool valid_room_probe_proc_grass_wind(const RoomProbeProcGrassWind& wind) {
    const auto finite = [](const RoomProbeOpaqueRow& row) {
        return row[3] == 0.f && std::ranges::all_of(row, [](float value) { return std::isfinite(value); });
    };
    return finite(wind.wave) && finite(wind.gust) && finite(wind.phase);
}

// Read this alongside lighting in the originating face evaluation, before publishing its revision.
// ACNH 3.0.3 copies these evaluated scene fields to Common[44], [64], [63].xz and [61].w.
template<class Reader>
std::optional<RoomProbeProcGrassWind> read_room_probe_proc_grass_wind(uint64_t scene, const Reader& read) {
    RoomProbeProcGrassWind wind{};
    constexpr size_t xyz = sizeof(float) * 3;
    if (!scene || !read(wind.wave.data(), scene + 0x4f4, xyz) || !read(wind.gust.data(), scene + 0x61c, xyz) ||
        !read(&wind.phase[0], scene + 0x60c, sizeof(float)) || !read(&wind.phase[1], scene + 0x614, sizeof(float)) ||
        !read(&wind.phase[2], scene + 0x5f8, sizeof(float)) || !valid_room_probe_proc_grass_wind(wind)) return {};
    return wind;
}

static_assert(sizeof(RoomProbeProcGrassWind) == 48);

} // namespace native_scene
