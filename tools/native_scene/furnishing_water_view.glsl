layout(set = 2, binding = 1) uniform sampler2D opaque_depth;
layout(set = 2, binding = 2, std140) uniform WaterView {
    vec4 clip_to_world_w;
    vec2 inverse_extent;
    float orthographic_scale;
    float valid_view;
    vec4 eye;
    vec4 layer_origin;
    vec4 impact;
} view;
