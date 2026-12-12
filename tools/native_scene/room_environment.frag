#version 450
#extension GL_GOOGLE_include_directive : require
#include "display_color.glsl"

layout(set = 0, binding = 0) uniform sampler2D backdrop;
layout(location = 0) flat in vec4 blend_state;
layout(location = 1) in vec2 uv;
layout(location = 0) out vec4 color;

vec3 sample_image(vec2 tile) {
    // Keep the selected image inside its atlas cell during linear filtering.
    vec2 margin = 0.5 / vec2(textureSize(backdrop, 0));
    vec2 position = tile * 0.5 + clamp(uv * 0.5, margin, 0.5 - margin);
    return texture(backdrop, position).rgb;
}

void main() {
    vec3 first = mix(sample_image(vec2(0.0, 0.0)), sample_image(vec2(1.0, 0.0)), blend_state.x);
    vec3 second = mix(sample_image(vec2(0.0, 1.0)), sample_image(vec2(1.0, 1.0)), blend_state.y);
    vec3 emission = mix(first, second, blend_state.z) * blend_state.w;
    color = vec4(linear_to_display(emission), 1.0);
}
