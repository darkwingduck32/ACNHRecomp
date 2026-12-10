#version 450
#extension GL_GOOGLE_include_directive : require
#include "outdoor_lighting.glsl"

layout(set = 0, binding = 0) uniform sampler2D albedo;
layout(location = 0) flat in vec4 instance_color;
layout(location = 1) in vec2 uv;
layout(location = 3) in vec3 light_position;
layout(location = 0) out vec4 color;

void main() {
    vec4 texel = texture(albedo, uv);
    vec3 lit = light_surface(texel.rgb * instance_color.rgb, light_position);
#ifdef NATIVE_SCENE_MASK_ALPHA
    if (texel.a < material.alpha_cutoff)
        discard;
#endif
    color = vec4(lit, texel.a * instance_color.a);
}
