#version 450
#extension GL_GOOGLE_include_directive : require
#define NATIVE_SCENE_UNDERWATER_RING
#include "outdoor_lighting.glsl"

layout(set = 0, binding = 0) uniform sampler2D damp_mask;
layout(set = 1, binding = 0) uniform sampler2D noise;
layout(location = 0) flat in vec4 instance_color;
layout(location = 1) in vec2 uv;
layout(location = 3) in vec3 light_position;
layout(location = 0) out vec4 color;

void main() {
    vec4 offsets = unpackSnorm4x8(material.texture_offsets);
    vec2 distortion = (2.0 * texture(noise, uv + offsets.xy).rg - 1.0) * 0.03;
    vec4 mask = texture(damp_mask, uv + offsets.zw + distortion);
    vec3 secondary = unpackUnorm4x8(material.secondary_color).rgb * 4.0;
    vec3 pigment = (mask.rgb * mask.rgb * instance_color.rgb + secondary) * 0.318309886;
    vec3 lit = light_surface(linear_to_display(pigment), light_position);
    float coverage = clamp(clamp((mask.a - instance_color.a) * 4.0, 0.0, 1.0)
                            * material.secondary_alpha, 0.0, 1.0);
    if (coverage <= material.alpha_cutoff) discard;
    color = vec4(lit, coverage);
}
