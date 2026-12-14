#pragma once

#include "../room_probe_visibility.h"
#include "../snapshot.h"

#include <array>
#include <string_view>

namespace native_scene {

inline constexpr uint16_t room_probe_proc_grass_shape = 7;

inline constexpr bool room_probe_proc_grass_section(
    std::string_view archive, std::string_view model, uint32_t ordinal) {
    return archive == "IdrMuseumInsect_0" && model == archive && ordinal == room_probe_proc_grass_shape;
}

struct RoomProbeProcGrassVertex {
    std::array<float, 3> position, normal;
    float pin{};
};

struct alignas(16) RoomProbeProcGrassMaterial {
    std::array<float, 4> normal_uv;  // Scale U/V, offset U/V.
    std::array<float, 4> surface;    // Roughness, dielectric F0, metalness, occlusion.
    std::array<float, 4> palette;    // Gradation row, edge exponent, normal red tint, environment response.
};

struct RoomProbeProcGrassSource {
    std::vector<RoomProbeProcGrassVertex> vertices;
    std::vector<uint32_t> indices;
    RoomProbeSubmeshes submeshes;
    RoomProbeProcGrassMaterial material;
    std::array<Texture, 3> maps;  // Signed normal, base gradation, edge gradation.
};

static_assert(sizeof(RoomProbeProcGrassVertex) == 28);
static_assert(sizeof(RoomProbeProcGrassMaterial) == 48);

} // namespace native_scene
