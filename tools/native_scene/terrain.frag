#version 450
#extension GL_GOOGLE_include_directive : require
#include "outdoor_lighting.glsl"

layout(location = 0) flat in vec4 instance_color;
layout(location = 3) in vec3 light_position;
layout(location = 0) out vec4 color;

void main() {
    color = vec4(light_surface(instance_color.rgb, light_position), instance_color.a);
}
