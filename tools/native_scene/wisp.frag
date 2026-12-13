#version 450
#extension GL_GOOGLE_include_directive : require
#define NATIVE_SCENE_WISP 1
#include "outdoor_lighting.glsl"
#include "house_capture/soft_depth_view.glsl"

layout(set = 0, binding = 0) uniform sampler2D albedo;
layout(set = 3, binding = 0) uniform sampler2D normal_map;
layout(set = 3, binding = 1) uniform sampler2D occlusion_map;
#ifdef NATIVE_SCENE_WISP_DEPTH
layout(input_attachment_index = 0, set = 2, binding = 0) uniform subpassInput scene_depth;
#endif
layout(location = 1) in vec2 uv;
layout(location = 3) in vec3 world_position;
layout(location = 4) in vec3 normal;
layout(location = 5) in vec3 tangent;
layout(location = 6) in vec3 bitangent;
layout(location = 0) out vec4 color;

float spirit_alpha() {
#ifdef NATIVE_SCENE_WISP_DEPTH
    float behind = subpassLoad(scene_depth).r;
    if (behind >= 1.0 || depth_view.valid == 0u) return 1.0;
    if (depth_view.orthographic_scale > 0.0)
        return clamp((behind - gl_FragCoord.z) * depth_view.orthographic_scale, 0.0, 1.0);
    vec2 ndc = gl_FragCoord.xy * depth_view.inverse_extent * 2.0 - 1.0;
    float back_w = dot(depth_view.clip_to_world_w, vec4(ndc, behind, 1.0));
    if (back_w > 0.0 && gl_FragCoord.w > 0.0)
        return clamp(1.0 / back_w - 1.0 / gl_FragCoord.w, 0.0, 1.0);
#endif
    return 1.0;
}

vec3 unpack_wisp_color(uint value) {
    return vec3(value & 1023u, (value >> 10u) & 1023u, (value >> 20u) & 1023u) / 1023.0;
}

void main() {
    vec2 xy = texture(normal_map, uv).xy;
    float z = sqrt(clamp(1.0 - dot(xy, xy), 0.0, 1.0));
    vec3 surface = normalize(normalize(tangent) * xy.x + normalize(bitangent) * xy.y + normalize(normal) * z);
    vec3 sight = normalize(depth_view.eye.xyz - depth_view.eye.w * world_position);
    float rim = 1.0 - clamp(dot(surface, sight), 0.0, 1.0);
    vec3 base = texture(albedo, uv).rgb - unpack_wisp_color(material.wisp_subtract);
    vec3 glow = mix(base, unpack_wisp_color(material.wisp_emission), rim) * pow(rim, material.wisp_rim_power);
    bool outside = (material.wisp_subtract & 0x80000000u) != 0u;
    float occlusion = outside ? texture(occlusion_map, uv).r : 1.0;
    vec3 lighting = material.lights.w != 0u ? world_irradiance(surface) : vec3(1.0);
    color = vec4(linear_to_display(max(base, vec3(0.0)) * lighting * occlusion + glow * material.wisp_intensity),
                 outside ? 1.0 : spirit_alpha());
}
