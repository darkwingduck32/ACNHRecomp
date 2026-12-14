#define NATIVE_GRASS_ROOM_ATLAS 1
#define NATIVE_GRASS_ROOM_ONLY 1
#include "room_probe_grass_material.glsl"

layout(set = 0, binding = 5, std140) uniform RoomProbeSoilRoadMaterial {
    vec4 uv_rows[4];
    vec4 dry_edge, wet_edge, reflection, palette, normals;
} material;
