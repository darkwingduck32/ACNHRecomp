#pragma once

#include "../room_probe_visibility.h"
#include "../snapshot.h"
#include "room_probe_opaque_draw.h"

#include <string_view>

namespace native_scene {

inline constexpr std::string_view room_probe_grass_xlu_archive = "IdrMuseumInsect_0";
inline constexpr std::string_view room_probe_grass_xlu_name = "shape0__mGrassXlu";
inline constexpr uint32_t room_probe_grass_xlu_ordinal = 27;

inline constexpr bool room_probe_grass_xlu_shape(std::string_view archive, std::string_view model, uint32_t shape) {
    return archive == room_probe_grass_xlu_archive && model == room_probe_grass_xlu_archive &&
        shape == room_probe_grass_xlu_ordinal;
}

struct RoomProbeGrassXluVertex {
    std::array<float, 3> position, normal;
    std::array<float, 2> uv;
    std::array<float, 3> tint;
};

struct alignas(16) RoomProbeGrassXluMaterial {
    // Scale UV and offset UV for the two projected domains and the authored UV.
    std::array<RoomProbeOpaqueRow, 3> uv;
    RoomProbeOpaqueRow reflection; // Fresnel offset, metalness, environment response, normal-to-pigment bias.
    RoomProbeOpaqueRow edge;       // Edge width, specular width, specular intensity, palette exponent.
    RoomProbeOpaqueRow coverage;   // Force/prepass alpha and detail/base normal gains.
};

struct RoomProbeGrassXluSource {
    Mesh geometry;
    RoomProbeSubmeshes submeshes;
    RoomProbeGrassXluMaterial material;
    std::vector<std::array<float, 3>> vertex_tints;
    // Base and detail normals, Mix, opacity, grass gradation, grass edge gradation.
    std::array<Texture, 6> textures;
};

static_assert(sizeof(RoomProbeGrassXluVertex) == 44 && offsetof(RoomProbeGrassXluVertex, tint) == 32);
static_assert(sizeof(RoomProbeGrassXluMaterial) == 96 && offsetof(RoomProbeGrassXluMaterial, coverage) == 80);

} // namespace native_scene
