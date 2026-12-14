#version 450

layout(push_constant) uniform Filter {
    vec2 texel_size;
    uint axis;
} params;

layout(location = 0) out vec4 coordinates;
layout(location = 1) out vec4 far_coordinates;

void main() {
    vec2 corner = vec2(gl_VertexIndex & 1, (gl_VertexIndex >> 1) & 1);
    gl_Position = vec4(2.0 * corner.x - 1.0, 1.0 - 2.0 * corner.y, 0.0, 1.0);

    float center = corner[params.axis];
    float step = params.texel_size[params.axis];
    float near_offset = uintBitsToFloat(0x3fb13a93u);
    float far_offset = uintBitsToFloat(0x404ec4f0u);
    float across = corner[1u - params.axis];
    coordinates = vec4(across, fma(step, -near_offset, center), fma(step, near_offset, center), center);
    far_coordinates = vec4(across, fma(step, -far_offset, center), fma(step, far_offset, center), center);
}
