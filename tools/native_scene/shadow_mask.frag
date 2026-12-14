#version 450

layout(set = 0, binding = 0) uniform sampler2D opacity_texture;
layout(location = 1) in vec2 uv;
layout(location = 4) in float vertex_coverage;

layout(push_constant) uniform Mask {
    layout(offset = 96) float cutoff;
    uint use_red;
    uint front_faces_only;
} mask;

void main() {
    if (mask.front_faces_only != 0u && !gl_FrontFacing)
        discard;

    vec4 texel = textureLod(opacity_texture, uv, 0.0);
    float opacity = mask.use_red != 0u ? texel.r : texel.a;
    float coverage = opacity * clamp(vertex_coverage, 0.0, 1.0);
    if (coverage < mask.cutoff)
        discard;
}
