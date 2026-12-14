#ifndef NATIVE_SCENE_SOFT_DEPTH_VIEW_GLSL
#define NATIVE_SCENE_SOFT_DEPTH_VIEW_GLSL

layout(set = 2, binding = 1, std140) uniform DepthView {
    vec4 clip_to_world_w;
    vec2 inverse_extent;
    float orthographic_scale;
    uint valid;
    vec4 eye;
    vec4 dark_fog_color;
    vec4 dark_fog_plane;
    vec4 fog_controls;
    vec4 sun_direction;
    vec4 sun_color;
    vec4 scatter_range;
    vec4 scatter_color;
    vec4 scatter_controls;
    vec4 entrance_colors[5];
    vec4 entrance_fill_color;
    vec4 entrance_controls;
    vec4 clip_to_world_rows[3];
    vec4 drum;
} depth_view;

#endif
