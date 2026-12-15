layout(set = 2, binding = 1) uniform sampler2D opaque_depth;
layout(set = 2, binding = 2, std140) uniform WaterView {
    vec4 clip_to_world_w;
    vec2 inverse_extent;
    float orthographic_scale;
    float valid_view;
    vec4 eye;
    vec4 layer_origin;
    vec4 impact;
#ifdef NATIVE_SCENE_OCEAN_REFRACTION
    vec4 screen_right;
    vec4 screen_down;
    vec4 ocean_waves[4]; // Two rows per layer: origin/scale, then rotation/strength.
    vec4 ocean_base_uv;
    vec4 ocean_base_controls;
#ifdef NATIVE_SCENE_STOCK_WATER
    vec4 stock_water[9];
    vec4 stock_water_scene;
#endif
#endif
} view;

float water_scene_thickness(vec2 uv, float depth) {
    if (view.valid_view == 0.0)
        return 0.0;
    if (view.orthographic_scale > 0.0)
        return (depth - gl_FragCoord.z) * view.orthographic_scale;
    float background_w = dot(view.clip_to_world_w, vec4(2.0 * uv - 1.0, depth, 1.0));
    return background_w > 0.0 ? 1.0 / background_w - 1.0 / gl_FragCoord.w : 0.0;
}
