#pragma once

#include "../room_probe_visibility.h"
#include "../snapshot.h"
#include "room_probe_opaque_draw.h"

#include <string_view>

namespace native_scene {

inline constexpr std::string_view room_probe_soil_road_archive = "IdrMuseumInsect_0";
inline constexpr std::string_view room_probe_soil_road_shape_name = "Edge45_1__mRoadSoil";
inline constexpr uint32_t room_probe_soil_road_shape = 10;

inline constexpr bool room_probe_soil_road_key(std::string_view archive, std::string_view model, uint32_t shape) {
    return archive == room_probe_soil_road_archive && model == room_probe_soil_road_archive &&
        shape == room_probe_soil_road_shape;
}

struct alignas(16) RoomProbeSoilRoadMaterial {
    std::array<RoomProbeOpaqueRow, 4> uv_rows;
    RoomProbeOpaqueRow dry_edge, wet_edge;
    RoomProbeOpaqueRow reflection; // Fresnel offset, metalness, environment response, inside AO.
    RoomProbeOpaqueRow palette;    // Row, grazing exponent, normal-to-color bias.
    RoomProbeOpaqueRow normals;   // Detail and base blend weights.
};

struct RoomProbeSoilRoadSource {
    Mesh geometry;
    RoomProbeSubmeshes submeshes;
    RoomProbeSoilRoadMaterial material;
    // Base normal, detail normal, Mix, and gradation. The stock Albedo slot also samples Mix.
    std::array<Texture, 4> textures;
};

static_assert(sizeof(RoomProbeSoilRoadMaterial) == 144 && offsetof(RoomProbeSoilRoadMaterial, palette) == 112);

} // namespace native_scene
