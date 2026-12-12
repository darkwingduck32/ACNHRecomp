#version 450
#extension GL_GOOGLE_include_directive : require
#include "display_color.glsl"

layout(set = 0, binding = 0) uniform sampler2D emission_atlas;
layout(set = 1, binding = 0) uniform sampler2D emission_mask;
layout(location = 0) flat in vec4 instance_parameters;
layout(location = 1) in vec2 uv;
layout(location = 0) out vec4 color;

layout(push_constant) uniform Emission {
    layout(offset = 96) vec4 static_uv;
    layout(offset = 112) vec3 glow;
    layout(offset = 124) uint animated_mask;
} emission;

void main() {
    vec4 atlas_uv = instance_parameters;
    vec4 mask_uv = emission.static_uv;
    vec3 glow = emission.glow;
    if (emission.animated_mask != 0u) {
        atlas_uv = emission.static_uv;
        mask_uv = vec4(1.0, 1.0, instance_parameters.x, 0.0);
        glow = instance_parameters.yzw;
    }
    float atlas = texture(emission_atlas, uv * atlas_uv.xy + atlas_uv.zw).r;
    float mask = texture(emission_mask, uv * mask_uv.xy + mask_uv.zw).r;
    color = vec4(linear_to_display(glow * atlas), mask * atlas);
}
