#version 450
#extension GL_GOOGLE_include_directive : require
#include "outdoor_lighting.glsl"

layout(set = 0, binding = 0) uniform sampler2D edge_mask;
layout(location = 1) in vec2 uv;
layout(location = 0) out vec4 color;

void main() {
    if (!gl_FrontFacing)
        discard;

    // The stock seaside material colors the alpha mask with the atmosphere
    // sampled by the seabed pass. Its dark borders retain const_color2.
    const vec3 tint = vec3(0.3, 0.19, 0.124);
    const vec3 scattering = vec3(0.0, 0.0155248, 0.0203023);
    const vec3 edge = vec3(0.15, 0.1, 0.15);
    vec3 atmosphere = material.lights.w != 0u ? legacy_light_color(material.lights.y, false) : vec3(0.07, 0.12, 0.18);
    vec3 bed = clamp(atmosphere * tint + scattering, 0.0, 1.0);
    color = vec4(linear_to_display(bed * mix(edge, vec3(1.0), texture(edge_mask, uv).r)), 1.0);
}
