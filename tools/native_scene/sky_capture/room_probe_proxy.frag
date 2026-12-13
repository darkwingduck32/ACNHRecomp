#version 450

layout(push_constant) uniform RoomProbeDraw {
    layout(offset = 112) vec4 tint;
} draw;
layout(location = 0) out vec4 color;

void main() {
    color = draw.tint;
}
