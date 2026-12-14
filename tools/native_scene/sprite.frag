#version 450

layout(set = 0, binding = 0) uniform sampler2D atlas;
layout(location = 0) in vec2 uv;
layout(location = 1) flat in vec4 tint;
layout(location = 0) out vec4 color;

void main() {
    // The blend state applies the resulting straight alpha to the tinted RGB.
    color = texture(atlas, uv) * tint;
}
