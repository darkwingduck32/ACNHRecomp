#version 450
#extension GL_GOOGLE_include_directive : require
#include "display_color.glsl"
#include "furnishing_water_view.glsl"

layout(set = 0, binding = 0) uniform sampler2D first_normal;
layout(set = 2, binding = 0) uniform sampler2D opaque_color;
layout(set = 2, binding = 3) uniform sampler2D impact_height;
layout(set = 3, binding = 0) uniform sampler2D second_normal;
layout(set = 3, binding = 1) uniform sampler2D fog_ramp;
layout(push_constant) uniform WaterParameters {
    layout(offset = 96) uint transmission;
    uint fog_color;
    float fog_start;
    float fog_end;
    float fog_alpha;
    float fog_ramp_position;
} material;

layout(location = 3) in vec3 world_position;
layout(location = 4) in vec3 normal;
layout(location = 5) in vec3 tangent;
layout(location = 6) in vec3 bitangent;
layout(location = 0) out vec4 color;

vec3 unpack_rgb(uint bits) {
    return vec3(uvec3(bits, bits >> 10, bits >> 20) & 1023u) / 1023.0;
}

vec2 rotate_water(vec2 value, vec2 direction) {
    return mat2(direction.x, direction.y, -direction.y, direction.x) * value;
}

float thickness(vec2 uv, float depth) {
    if (view.valid_view == 0.0)
        return 0.0;
    if (view.orthographic_scale > 0.0)
        return (depth - gl_FragCoord.z) * view.orthographic_scale;
    float background_w = dot(view.clip_to_world_w, vec4(2.0 * uv - 1.0, depth, 1.0));
    return background_w > 0.0 ? 1.0 / background_w - 1.0 / gl_FragCoord.w : 0.0;
}

void main() {
    const vec2 first_direction = vec2(-0.3746066, -0.9271839);
    const vec2 second_direction = vec2(-0.2588190, -0.9659258);
    vec2 first_uv = rotate_water(world_position.xz, first_direction) / vec2(60.0, 65.0) + view.layer_origin.xy;
    vec2 second_uv = rotate_water(world_position.xz, second_direction) / vec2(50.0, 70.0) + view.layer_origin.zw;
    vec2 waves = rotate_water(texture(first_normal, first_uv).rg, first_direction) * 0.05 +
                 rotate_water(texture(second_normal, second_uv).rg, second_direction) * 0.01;
    vec2 uv = gl_FragCoord.xy * view.inverse_extent;
    if (view.impact.z > 0.0) {
        vec2 x = vec2(view.impact.x, 0.0), y = vec2(0.0, view.impact.y);
        vec2 slope = vec2(texture(impact_height, uv - x).r - texture(impact_height, uv + x).r,
                          texture(impact_height, uv + y).r - texture(impact_height, uv - y).r);
        waves += slope * inversesqrt(dot(slope, slope) + 4.0);
    }
    vec3 sight = normalize(view.eye.xyz - view.eye.w * world_position);
    vec3 surface = normalize(normal + normalize(tangent) * waves.x + normalize(bitangent) * waves.y);
    surface = faceforward(surface, -sight, surface);
    float depth = thickness(uv, texture(opaque_depth, uv).r);
    vec2 offset = vec2(surface.x, -surface.z) * (min(max(depth, 0.0), 20.0) * 7.0) * view.inverse_extent;
    vec2 warped = clamp(uv + offset, 0.0, 1.0);
    float warped_depth = thickness(warped, texture(opaque_depth, warped).r);
    float falloff = clamp(warped_depth / max(depth, 1e-5), 0.5, 1.0);
    vec2 refracted_uv = warped_depth >= 0.0 ? clamp(uv + offset * falloff, 0.0, 1.0) : uv;
    float refraction_depth = thickness(refracted_uv, texture(opaque_depth, refracted_uv).r);

    float grazing = 1.0 - clamp(dot(surface, sight), 0.0, 1.0);
    float fresnel = 0.06 + 0.94 * grazing * grazing * grazing * grazing * grazing;
    vec3 under = display_to_linear(texture(opaque_color, refracted_uv).rgb) * unpack_rgb(material.transmission);
    vec4 fog = vec4(unpack_rgb(material.fog_color), 1.0);
    if (material.fog_ramp_position >= 0.0)
        fog = texture(fog_ramp, vec2(material.fog_ramp_position, 0.5));
    float fog_weight = clamp((refraction_depth - material.fog_start) / (material.fog_end - material.fog_start), 0.0, 1.0);
    fog_weight *= material.fog_alpha;
    vec3 refracted = mix(under, fog.rgb * 0.35, fog_weight * fog_weight * fog.a);
    vec3 highlight = vec3(0.64, 0.54, 0.38);
    float glitter = pow(clamp(dot(surface, normalize(sight + vec3(0.2, 0.72, 0.65))), 0.0, 1.0), 36.0);
    color = vec4(linear_to_display(mix(refracted, highlight, fresnel) + highlight * glitter * 0.17), 1.0);
}
