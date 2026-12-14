#version 450
#extension GL_GOOGLE_include_directive : require
#define NATIVE_SCENE_UNDERWATER_RING
#include "outdoor_lighting.glsl"

layout(set = 0, binding = 0) uniform sampler2D pattern;
layout(set = 1, binding = 0) uniform sampler2D detail_map;
layout(location = 0) flat in vec4 instance_color;
layout(location = 1) in vec2 uv;
layout(location = 3) in vec3 light_position;
layout(location = 4) in float vertex_coverage;
layout(location = 0) out vec4 color;

void main() {
    vec4 offsets = unpackSnorm4x8(material.texture_offsets);
    vec3 secondary = unpackUnorm4x8(material.secondary_color).rgb * 4.0;
    vec3 pigment;
    float coverage;
    const uint shore_cutout_flag = 1u << 24;
    if ((material.secondary_color & shore_cutout_flag) != 0u) {
        vec4 texel = texture(pattern, uv + offsets.xy);
        vec2 detail_uv = (uv - 0.5) * vec2(1.0, 1.5) + 0.5 + offsets.zw;
        float mask = texel.a - texture(detail_map, detail_uv).a;
        coverage = clamp((mask * vertex_coverage - instance_color.a) * material.secondary_alpha, 0.0, 1.0);
        pigment = mix(secondary, instance_color.rgb, texel.rgb);
    } else {
        vec2 distortion = (2.0 * texture(detail_map, uv + offsets.xy).rg - 1.0) * 0.03;
        vec4 mask = texture(pattern, uv + offsets.zw + distortion);
        coverage = clamp(clamp((mask.a - instance_color.a) * 4.0, 0.0, 1.0)
                        * material.secondary_alpha, 0.0, 1.0);
        pigment = mask.rgb * mask.rgb * instance_color.rgb + secondary;
    }
    vec3 lit = light_surface(linear_to_display(pigment * 0.318309886), light_position);
    if (coverage <= material.alpha_cutoff) discard;
    color = vec4(lit, coverage);
}
