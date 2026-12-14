#define NATIVE_GRASS_ROOM_ATLAS 1
#define NATIVE_GRASS_ROOM_ONLY 1
#include "room_probe_grass_material.glsl"

layout(set = 0, binding = 5, std140) uniform RoomProbeGrassXluMaterial {
    vec4 uv[3];
    vec4 reflection, edge, coverage;
} material;
