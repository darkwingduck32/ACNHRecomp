#pragma once

#include "../room_probe.h"

namespace native_scene {

inline std::optional<RoomProbePlacement> fish2_probe_placement(
    std::string_view active_room, std::string_view model, uint32_t bones, uint32_t visible_shapes,
    bool belongs_to_active_room, const std::array<float, 12>& world) {
    if (active_room != fish2_probe_room || !belongs_to_active_room || bones != 1 || !finite_room_probe_values(world))
        return std::nullopt;
    const auto candidate = std::ranges::find(room_probe_proxies, model, &RoomProbeProxySpec::model);
    if (candidate == room_probe_proxies.end() || !(visible_shapes & (1u << candidate->ordinal))) return std::nullopt;
    return RoomProbePlacement{candidate->id, world};
}

// ACNH 3.0.3: the evaluated scene's Common rows supply the active cube eye
// and the scattering strength used by both authored Fish2 proxy materials.
template<class Reader>
std::optional<std::array<float, 3>> fish2_probe_eye(uint64_t scene, const Reader& read) {
    std::array<float, 4> eye_and_gain{};
    float scattering{};
    if (!scene || !read(eye_and_gain.data(), scene + 0x360, sizeof(eye_and_gain)) ||
        !read(&scattering, scene + 0x3c0, sizeof(scattering)) || scattering != 0.f ||
        !finite_room_probe_values(eye_and_gain) || !(eye_and_gain[3] > 0.f))
        return std::nullopt;
    return std::array{eye_and_gain[0], eye_and_gain[1], eye_and_gain[2]};
}

}  // namespace native_scene
