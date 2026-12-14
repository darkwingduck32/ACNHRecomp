// Cardinal samples are left, right, up and down.
vec2 wave_height(vec2 history, float injection, vec4 edges, vec3 weights) {
    precise float driven = history.r + injection;
    precise float cardinal = edges.y + ((edges.w + edges.z) + edges.x);
    float height = fma(cardinal, weights.z, fma(history.g, weights.x, driven * weights.y));
    return vec2(height, driven);
}

vec2 wave_normal(vec4 edges, float scale, vec2 span) {
    vec2 diameter = 2.0 * span;
    precise vec2 difference = vec2(edges.y - edges.x, edges.z - edges.w);
    vec2 slope = (difference * scale) * diameter.yx;
    float area = diameter.x * diameter.y;
    float inverse_length = inversesqrt(fma(area, area, fma(slope.y, slope.y, slope.x * slope.x)));
    return -slope * inverse_length;
}

uint half_toward_zero(float value) {
    uint bits = floatBitsToUint(value);
    uint sign_bit = (bits >> 16) & 0x8000u;
    uint exponent = (bits >> 23) & 0xffu;
    uint fraction = bits & 0x7fffffu;
    if (exponent < 103u)
        return sign_bit;
    if (exponent < 113u)
        return sign_bit | ((0x800000u | fraction) >> (126u - exponent));
    if (exponent <= 142u)
        return sign_bit | ((exponent - 112u) << 10) | (fraction >> 13);
    if (exponent < 255u)
        return sign_bit | 0x7bffu;
    return sign_bit | 0x7c00u | (fraction != 0u ? 0x0200u : 0u);
}

uint packed_half_toward_zero(vec2 value) {
    return half_toward_zero(value.x) | (half_toward_zero(value.y) << 16);
}
