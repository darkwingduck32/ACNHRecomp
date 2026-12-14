#version 450

layout(push_constant) uniform Filter {
    vec2 texel_size;
    uint axis;
} params;

layout(set = 0, binding = 0) uniform sampler2D source_height;
layout(location = 0) in vec4 coordinates;
layout(location = 1) in vec4 far_coordinates;
layout(location = 0) out vec4 result;

float height_at(float across, float coordinate) {
    vec2 uv = params.axis == 0u ? vec2(coordinate, across) : vec2(across, coordinate);
    return texture(source_height, uv).r;
}

float half_toward_zero(float value) {
    uint bits = floatBitsToUint(value);
    uint half_sign = (bits >> 16u) & 0x8000u;
    uint exponent = (bits >> 23u) & 0xffu;
    uint fraction = bits & 0x7fffffu;
    uint magnitude = 0u;
    if (exponent == 255u)
        magnitude = fraction == 0u ? 0x7c00u : 0x7e00u;
    else if (exponent >= 143u)
        magnitude = 0x7bffu;
    else if (exponent >= 113u)
        magnitude = ((exponent - 112u) << 10u) | (fraction >> 13u);
    else if (exponent >= 103u)
        magnitude = (0x800000u | fraction) >> (126u - exponent);
    return unpackHalf2x16(half_sign | magnitude).x;
}

void main() {
    float near_weight = uintBitsToFloat(0x3ea1e718u);
    float far_weight = uintBitsToFloat(0x3d8fe9dcu);
    float center_weight = uintBitsToFloat(0x3e6879c6u);
    precise float sum = height_at(coordinates.x, coordinates.y) * near_weight;
    sum = fma(height_at(far_coordinates.x, far_coordinates.y), far_weight, sum);
    sum = fma(height_at(coordinates.x, coordinates.w), center_weight, sum);
    sum = fma(height_at(coordinates.x, coordinates.z), near_weight, sum);
    sum = fma(height_at(far_coordinates.x, far_coordinates.z), far_weight, sum);
    result = vec4(vec3(half_toward_zero(sum)), 0.0);
}
