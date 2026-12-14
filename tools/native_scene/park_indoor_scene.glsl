#ifndef NATIVE_SCENE_PARK_INDOOR_SCENE_GLSL
#define NATIVE_SCENE_PARK_INDOOR_SCENE_GLSL

layout(set = NATIVE_SCENE_INDOOR_SET, binding = 0, std140) uniform ParkIndoorSurfaceScene {
    vec4 eye;
    vec4 hemisphere_top;
    vec4 hemisphere_bottom;
    vec4 light_rgb;
    vec4 light_travel;
    // Common[18].z, directional visibility, Common[17].x, and log exposure.
    vec4 room_controls;
    vec4 probe_eye_gain;
    vec4 probe_controls; // Atlas availability and authored saturation.
    vec4 shade_rows[3];
    vec4 shade_falloff; // Common[87].xz and Common[66].yz.
    vec4 shade_controls; // Evaluated projection gate and Common[17].w.
    vec4 grass_projection[2];
    vec4 grass_controls;
    vec4 feature_targets;
    vec4 grass_reflection_controls;
} scene;
layout(set = NATIVE_SCENE_INDOOR_SET, binding = 1) uniform sampler2D room_probe_atlas;
layout(set = NATIVE_SCENE_INDOOR_SET, binding = 2) uniform sampler2D projected_shade;

#endif
