#version 450
#extension GL_GOOGLE_include_directive : require
#include "outdoor_lighting.glsl"

layout(set = 0, binding = 0) uniform sampler2D albedo;
#ifdef NATIVE_SCENE_FURNISHING_MASK
layout(set = 2, binding = 0) uniform sampler2D furnishing_opacity;
#endif
layout(location = 0) flat in vec4 instance_color;
layout(location = 1) in vec2 uv;
layout(location = 3) in vec3 light_position;
layout(location = 4) in float vertex_coverage;
layout(location = 0) out vec4 color;
layout(constant_id = 0) const uint furnishing_uv_motion = 0u;

void main() {
    vec4 tint = furnishing_uv_motion != 0u ? vec4(1.0) : instance_color;
    vec2 sample_uv = uv;
    if (furnishing_uv_motion == 1u)
        sample_uv = uv * instance_color.xy + instance_color.zw;
    else if (furnishing_uv_motion == 2u)
        sample_uv = vec2(dot(uv, instance_color.xy), dot(uv, vec2(-instance_color.y, instance_color.x))) +
                    instance_color.zw;
    vec4 texel = texture(albedo, sample_uv);
    vec3 lit = light_surface(texel.rgb * tint.rgb, light_position);
#ifdef NATIVE_SCENE_MASK_ALPHA
#ifdef NATIVE_SCENE_FURNISHING_MASK
    float opacity = texture(furnishing_opacity, sample_uv).r;
#else
    float opacity = texel.a;
#endif
    float mask = opacity * clamp(vertex_coverage, 0.0, 1.0);
    if ((material.front_faces_only & 2u) != 0u) {
        float coverage = clamp(mask * instance_color.a, 0.0, 1.0);
        vec3 secondary = unpackUnorm4x8(material.water_kind).rgb * 4.0;
        vec3 pigment = (texel.rgb * instance_color.rgb + secondary) * 0.318309886;
        lit = light_surface(linear_to_display(pigment), light_position);
        if (coverage < material.alpha_cutoff || light_position.y > material.water_phase) discard;
        color = vec4(lit, coverage);
        return;
    }
    if (((material.front_faces_only & 1u) != 0u && !gl_FrontFacing) ||
        (material.alpha_cutoff > 0.0 && mask < material.alpha_cutoff))
        discard;
#endif
    color = vec4(lit, texel.a * tint.a);
}
