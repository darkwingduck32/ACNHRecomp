#version 450

layout(set = 0, binding = 0) uniform sampler2D opacity;
layout(location = 1) in vec2 uv;

layout(push_constant) uniform Mask {
    layout(offset = 96) float cutoff;
    uint use_red;
} mask;

void main() {
    vec4 sample_value = textureLod(opacity, uv, 0.0);
    if ((mask.use_red != 0u ? sample_value.r : sample_value.a) < mask.cutoff)
        discard;
}
