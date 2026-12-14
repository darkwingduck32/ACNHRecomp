#version 450

layout(set = 0, binding = 0) uniform sampler2D opacity;
layout(location = 1) in vec2 uv;
layout(location = 4) in float vertex_coverage;

layout(push_constant) uniform Mask {
    layout(offset = 96) float cutoff;
    uint use_red;
    uint front_faces_only;
    uint use_opacity_mips;
} mask;

void main() {
    vec4 sample_value = mask.use_opacity_mips != 0u ? texture(opacity, uv) : textureLod(opacity, uv, 0.0);
    if ((mask.front_faces_only != 0u && !gl_FrontFacing) ||
        (mask.cutoff > 0.0 &&
         (mask.use_red != 0u ? sample_value.r : sample_value.a) * clamp(vertex_coverage, 0.0, 1.0) < mask.cutoff))
        discard;
}
