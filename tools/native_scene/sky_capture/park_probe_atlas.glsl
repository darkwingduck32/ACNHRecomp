layout(set = 0, binding = 1, std430) writeonly buffer AtlasPixels {
    uvec2 half_pixels[];
} atlas;

layout(push_constant) uniform Parameters {
    uvec4 output_state;  // Width, height, lobe count, reserved.
    vec4 direction_roughness[3];
    vec4 light_color[3];
} params;

const float pi = 3.141592653589793;

vec3 spherical_ray(vec2 angles) {
    float latitude = sin(angles.y);
    return vec3(cos(angles.x) * latitude, cos(angles.y), sin(angles.x) * latitude);
}

vec2 spherical_angles(vec2 pixel) {
    return pixel / vec2(params.output_state.xy) * vec2(2.0 * pi, pi);
}

vec3 probe_lobe(vec3 ray, vec4 direction_roughness, vec3 color) {
    vec3 light = -direction_roughness.xyz;
    float ndotl = clamp(dot(ray, light), 0.0, 1.0);
    if (ndotl == 0.0) return vec3(0.0);
    float ndoth = clamp(dot(ray, normalize(ray + light)), 0.0, 1.0);
    float roughness_squared = direction_roughness.w * direction_roughness.w;
    float alpha_squared = roughness_squared * roughness_squared;
    float denominator = fma(alpha_squared, ndoth * ndoth, 1.0 - ndoth * ndoth);
    return color * ((alpha_squared / (denominator * denominator)) * ndotl / pi);
}

vec3 round_to_half(vec3 value) {
    return vec3(unpackHalf2x16(packHalf2x16(value.xy)), unpackHalf2x16(packHalf2x16(vec2(value.z, 0.0))).x);
}

void store_probe(uvec2 index, vec3 ray, vec3 source) {
    vec3 value = round_to_half(source);
    for (uint i = 0; i < params.output_state.z; ++i) {
        value = round_to_half(value + probe_lobe(ray, params.direction_roughness[i], params.light_color[i].rgb));
    }
    atlas.half_pixels[index.y * params.output_state.x + index.x] =
        uvec2(packHalf2x16(value.xy), packHalf2x16(vec2(value.z, 1.0)));
}
