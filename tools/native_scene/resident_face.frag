#version 450
#extension GL_GOOGLE_include_directive : require
#define NATIVE_SCENE_INDEXED_SURFACE 1
#include "outdoor_lighting.glsl"

layout(set = 0, binding = 0) uniform sampler2D albedo;
layout(set = 2, binding = 0) uniform sampler2D mix_map;
layout(set = 2, binding = 1) uniform sampler2D normal_map;

struct FaceParameters {
    vec4 skin_and_eye;
    vec4 rim;
    vec4 iris;
};
layout(set = 3, binding = 0, std430) readonly buffer FaceMaterials {
    vec4 eye;
    layout(offset = 48) FaceParameters faces[];
};

layout(location = 0) flat in vec4 instance_color;
layout(location = 1) in vec2 uv;
layout(location = 3) in vec3 light_position;
layout(location = 4) in vec3 normal;
layout(location = 5) in vec3 tangent;
layout(location = 6) in vec3 bitangent;
layout(location = 0) out vec4 color;

void main() {
    FaceParameters face = faces[material.surface_index];
    vec4 texel = texture(albedo, uv);
    float mix_weight = texture(mix_map, uv).r;
    vec2 xy = texture(normal_map, uv).xy;
    float z = sqrt(clamp(1.0 - dot(xy, xy), 0.0, 1.0));
    vec3 mapped = normalize(normalize(tangent) * xy.x + normalize(bitangent) * xy.y + normalize(normal) * z);

    vec3 view = eye.xyz - eye.w * light_position;
    float grazing = 0.0;
    if (dot(view, view) > 0.0)
        grazing = 1.0 - clamp(dot(mapped, normalize(view)), 0.0, 1.0);
    vec3 rim = mix_weight * grazing * face.rim.rgb;
    vec3 skin = face.skin_and_eye.rgb;
    vec3 base;
    if (face.skin_and_eye.w != 0.0)
        base = clamp(texel.rgb + texel.a * face.iris.rgb, 0.0, 1.0) + mix_weight * skin;
    else
        base = mix(texel.rgb, skin, mix_weight);
    vec3 surface = clamp(base + rim, 0.0, 1.0) * instance_color.rgb;
    if (material.lights.w != 0u)
        surface *= world_irradiance(mapped);
    color = vec4(linear_to_display(surface), 1.0);
}
