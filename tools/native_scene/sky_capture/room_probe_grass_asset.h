#pragma once

#include "../room_probe_visibility.h"
#include "../snapshot.h"

#include <array>
#include <cstdint>
#include <string_view>

namespace native_scene {

// Exact original LOD-zero mesh identities of the greenhouse grass cube writer.
inline constexpr uint32_t room_probe_grass_shape_mask(std::string_view archive, std::string_view model) {
    if (archive != "IdrMuseumInsect_0") return 0;
    if (model == archive) return (1u << 5) | (1u << 17);
    if (model == "IdrMuseumInsect0DV01") return (1u << 2) | (1u << 6);
    return 0;
}

inline constexpr bool room_probe_grass_section(std::string_view archive, std::string_view model, uint32_t shape) {
    return shape < 32 && (room_probe_grass_shape_mask(archive, model) & (1u << shape));
}

struct RoomProbeGrassSource {
    Mesh geometry;
    RoomProbeSubmeshes submeshes;
    std::array<Texture, 4> maps;
};

} // namespace native_scene
