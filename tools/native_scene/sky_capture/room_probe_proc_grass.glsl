#ifndef NATIVE_SCENE_ROOM_PROBE_PROC_GRASS_GLSL
#define NATIVE_SCENE_ROOM_PROBE_PROC_GRASS_GLSL

layout(set = 0, binding = 5, std140) uniform ProcGrassMaterial {
    vec4 normal_uv;
    vec4 surface;
    vec4 palette;
} material;

layout(set = 0, binding = 4, std140) uniform ProcGrassRoom {
    vec4 projection[2];
    vec4 season_edge;
    vec4 hemi_upper, hemi_lower, direct_radiance, light_travel;
    vec4 probe_controls, diffuse_controls, response_controls, atlas_rotation;
    vec4 wave, gust, phase;
} room;

#endif
