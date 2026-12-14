#version 450
#extension GL_GOOGLE_include_directive : require
#define NATIVE_SCENE_VIEW_GLASS 1
#include "outdoor_lighting.glsl"
#include "house_capture/soft_depth_view.glsl"

layout(set = 0, binding = 0) uniform sampler2D albedo;
layout(set = 3, binding = 0) uniform sampler2D normal_map;
layout(location = 0) flat in vec4 instance_color;
layout(location = 1) in vec2 uv;
layout(location = 3) in vec3 light_position;
layout(location = 4) in vec3 normal;
layout(location = 5) in vec3 tangent;
layout(location = 6) in vec3 bitangent;
layout(location = 7) in float vertex_coverage;
layout(location = 0) out vec4 color;

void main() {
    vec4 base = texture(albedo, uv);
    vec2 xy = texture(normal_map, uv).xy;
    float z = sqrt(clamp(1.0 - dot(xy, xy), 0.0, 1.0));
    vec3 mapped = normalize(normalize(tangent) * xy.x + normalize(bitangent) * xy.y + normalize(normal) * z);
    vec3 view = normalize(depth_view.eye.xyz - depth_view.eye.w * light_position);
    float grazing = 1.0 - clamp(dot(mapped, view), 0.0, 1.0);
    float rim = 0.0;
    if (material.glass_gain > 0.0) {
        float weight = material.glass_exponent == 0.0 ? 1.0 : pow(grazing, material.glass_exponent);
        rim = clamp(weight * material.glass_gain, 0.0, 1.0);
    }
    float alpha = material.glass_alpha_scale * clamp(base.a + rim, 0.0, 1.0) *
                  instance_color.a * vertex_coverage;
    if (alpha <= 0.0)
        discard;

    vec3 diffuse = light_surface(base.rgb * instance_color.rgb, light_position);
    color = vec4(diffuse, alpha);
}
