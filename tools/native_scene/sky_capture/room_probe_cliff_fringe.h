#pragma once

#include "../room_probe_visibility.h"
#include "../snapshot.h"
#include "room_probe_opaque_draw.h"

#include <string_view>

namespace native_scene {

inline constexpr std::string_view room_probe_cliff_fringe_archive = "IdrMuseumInsect_0";

inline constexpr std::string_view room_probe_cliff_fringe_shape(
    std::string_view archive, std::string_view model, uint32_t shape) {
    if (archive == room_probe_cliff_fringe_archive) {
        if (model == "IdrMuseumInsect_0" && shape == 11) return "GrassOPA_1__mGrassCliffXlu";
        if (model == "IdrMuseumInsect0DV01" && shape == 3) return "CliffWaterFall44__mGrassCliffXlu";
    }
    return {};
}

struct RoomProbeCliffFringeVertex {
    std::array<float, 3> position, normal;
    std::array<float, 2> uv;
    float opacity;
};

struct alignas(16) RoomProbeCliffFringeMaterial {
    RoomProbeOpaqueRow reflection; // Fresnel offset, metalness, environment response, inside AO.
    RoomProbeOpaqueRow edge;       // Edge width, specular width, specular intensity, palette exponent.
    RoomProbeOpaqueRow alpha;      // Force alpha and z-prepass alpha.
};

struct RoomProbeCliffFringeSource {
    Mesh geometry;
    RoomProbeSubmeshes submeshes;
    RoomProbeCliffFringeMaterial material;
    // Grayscale, signed normal, Mix, opacity, grass gradation, grass edge gradation.
    std::array<Texture, 6> textures;
};

static_assert(sizeof(RoomProbeCliffFringeVertex) == 36 &&
    offsetof(RoomProbeCliffFringeVertex, uv) == 24 && offsetof(RoomProbeCliffFringeVertex, opacity) == 32);
static_assert(sizeof(RoomProbeCliffFringeMaterial) == 48 && offsetof(RoomProbeCliffFringeMaterial, alpha) == 32);

} // namespace native_scene
