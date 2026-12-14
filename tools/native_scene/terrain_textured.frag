#version 450
#extension GL_GOOGLE_include_directive : require
#include "outdoor_lighting.glsl"

layout(set = 0, binding = 0) uniform sampler2D albedo;
layout(location = 0) flat in vec4 instance_color;
layout(location = 1) in vec2 uv;
layout(location = 3) in vec3 light_position;
layout(location = 4) in float vertex_coverage;
layout(location = 0) out vec4 color;

void main() {
    vec4 texel = texture(albedo, uv);
    vec3 lit = light_surface(texel.rgb * instance_color.rgb, light_position);
#ifdef NATIVE_SCENE_MASK_ALPHA
    if ((material.front_faces_only != 0u && !gl_FrontFacing) ||
        (material.alpha_cutoff > 0.0 && texel.a * clamp(vertex_coverage, 0.0, 1.0) < material.alpha_cutoff))
        discard;
#endif
    color = vec4(lit, texel.a * instance_color.a);
}
