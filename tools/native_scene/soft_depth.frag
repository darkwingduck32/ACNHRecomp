#version 450
#extension GL_GOOGLE_include_directive : require
#define NATIVE_SCENE_SOFT_DEPTH 1
#include "outdoor_lighting.glsl"

layout(set = 0, binding = 0) uniform sampler2D albedo;
layout(input_attachment_index = 0, set = 2, binding = 0) uniform subpassInput scene_depth;
layout(set = 2, binding = 1, std140) uniform DepthView {
    vec4 clip_to_world_w;
    vec2 inverse_extent;
    float orthographic_scale;
    uint valid;
} depth_view;

layout(location = 0) flat in vec4 instance_color;
layout(location = 1) in vec2 uv;
layout(location = 3) in vec3 light_position;
layout(location = 0) out vec4 color;

float intersection_fade() {
    float background = subpassLoad(scene_depth).r;
    if (background >= 1.0 || depth_view.valid == 0u)
        return 1.0;
    float distance_behind;
    if (depth_view.orthographic_scale > 0.0) {
        distance_behind = (background - gl_FragCoord.z) * depth_view.orthographic_scale;
    } else {
        vec2 ndc = gl_FragCoord.xy * depth_view.inverse_extent * 2.0 - 1.0;
        float back_w = dot(depth_view.clip_to_world_w, vec4(ndc, background, 1.0));
        if (back_w <= 0.0 || gl_FragCoord.w <= 0.0)
            return 1.0;
        // Reciprocal clip W is interpolated for the particle and recovered from the opaque depth.
        distance_behind = 1.0 / back_w - 1.0 / gl_FragCoord.w;
    }
    return clamp(distance_behind / material.fade_range, 0.0, 1.0);
}

void main() {
    vec4 surface = texture(albedo, uv) * instance_color;
    vec3 display;
    if (material.optical_density != 0u) {
        // Clamp the logarithmic optical density as in the particle fragment program.
        vec3 density = clamp(-log(max(vec3(1.0) - surface.rgb, vec3(exp(-5.0)))), 0.0, 5.0);
        display = linear_to_display(density);
    } else {
        display = light_surface(surface.rgb, light_position);
    }
    float alpha = clamp(surface.a, 0.0, 1.0) * intersection_fade();
    if (alpha <= material.alpha_reference)
        discard;
    color = vec4(display, alpha);
}
