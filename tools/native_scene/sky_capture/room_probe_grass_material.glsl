#ifndef NATIVE_SCENE_PARK_GRASS_MATERIAL_GLSL
#define NATIVE_SCENE_PARK_GRASS_MATERIAL_GLSL

#ifndef NATIVE_GRASS_ROOM_ONLY
#ifdef NATIVE_GRASS_ROOM_ATLAS
layout(set = 0, binding = 5, std140) uniform ParkGrassMaterial {
#else
layout(set = 0, binding = 4, std140) uniform ParkGrassMaterial {
#endif
    vec4 uv0;
    vec4 uv1;
    vec4 edge;      // Palette exponent, signed-normal bias, rim exponent, rim color exponent.
    vec4 response;  // Dielectric F0, metalness, environment response, indoor AO multiply.
    vec4 specular;  // Rim intensity in X.
} material;
#endif

#ifdef NATIVE_GRASS_ROOM_ATLAS
layout(set = 0, binding = 4, std140) uniform ParkGrassRoom {
#else
layout(set = 1, binding = 0, std140) uniform ParkGrassRoom {
#endif
    vec4 eye;                   // World eye; W is 1 for perspective or 0 for an orthographic direction.
    vec4 grass_projection[2];   // Original evaluated User0[40/41].
    vec4 grass_controls;        // Season, day/night edge mix, probe saturation, feature amount.
    vec4 light_rgb;             // Evaluated linear directional RGB, including its HDR intensity.
    vec4 light_travel;
    vec4 hemisphere_top;
    vec4 hemisphere_bottom;
    vec4 probe_eye_gain;
    vec4 feature_targets;       // User0[39]: normal blend, F0, roughness, AO gain.
    vec4 reflection_controls;   // User0[17].x, User0[18].z, User0[65].x, unused.
    vec4 shade_projection[3];   // Evaluated Context[35:37].
    vec4 shade_fade;            // Radial center X/Z, fade start, fade length.
    vec4 shade_strength;        // Context[41].x, User0[17].w, unused, unused.
    vec4 screen_ao;             // Inverse raster width/height, unused, unused.
    vec4 depth_projection[4];   // Evaluated Context[42:45], if the stock depth map is bound.
    vec4 depth_texel;           // Context[59].xy.
} room;

#endif
