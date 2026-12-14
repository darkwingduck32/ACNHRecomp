#version 450

layout(location = 0) flat in vec4 instance_color;
layout(location = 0) out vec4 color;

void main() {
    color = instance_color;
}
