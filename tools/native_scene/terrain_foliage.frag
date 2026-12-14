#version 450
#extension GL_GOOGLE_include_directive : require
#include "outdoor_lighting.glsl"

layout(set = 0, binding = 0) uniform sampler2D grayscale;
layout(set = 1, binding = 0) uniform sampler2D gradation;
layout(set = 2, binding = 0) uniform sampler2D opacity;
layout(location = 0) flat in vec4 instance_color;
layout(location = 1) in vec2 uv;
layout(location = 2) flat in float foliage_v;
layout(location = 0) out vec4 color;

void main() {
    if (material.front_faces_only != 0u && !gl_FrontFacing)
        discard;

    if (material.alpha_cutoff >= 0.0) {
        float coverage = textureLod(opacity, uv, 0.0).r;
        if (coverage < material.alpha_cutoff)
            discard;
    }

    float shade = textureLod(grayscale, uv, 0.0).r;
    vec3 albedo = textureLod(gradation, vec2(shade, foliage_v), 0.0).rgb;
    vec3 display = linear_to_display(light_ground(albedo));
    color = vec4(display * instance_color.rgb, 1.0);
}
