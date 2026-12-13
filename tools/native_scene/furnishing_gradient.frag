#version 450
#extension GL_GOOGLE_include_directive : require
#define NATIVE_SCENE_INDEXED_SURFACE 1
#include "outdoor_lighting.glsl"

layout(set = 0, binding = 0) uniform sampler2D color_ramp;
layout(set = 2, binding = 0) uniform sampler2D mix_map;
layout(set = 2, binding = 1) uniform sampler2D normal_map;

struct GradientParameters {
    vec2 indirect_scale;
    float row;
    float mix_blue_scale;
    float emission_u_scale;
    float emission_exponent;
    float diffuse_probe_gain;
    float emission_intensity;
};

layout(set = 3, binding = 0, std430) readonly buffer GradientMaterials {
    vec4 eye;
    layout(offset = 32) GradientParameters materials[];
};

layout(location = 0) flat in vec4 instance_color;
layout(location = 1) in vec2 uv;
layout(location = 3) in vec3 world_position;
layout(location = 4) in vec3 normal;
layout(location = 5) in vec3 tangent;
layout(location = 6) in vec3 bitangent;
layout(location = 7) in float vertex_coverage;
layout(location = 0) out vec4 color;

void main() {
    GradientParameters parameters = materials[material.surface_index];
    vec3 view = normalize(eye.xyz - eye.w * world_position);
    vec3 t = normalize(tangent);
    vec3 b = normalize(bitangent);
    vec3 n = normalize(normal);
    vec3 channels = texture(mix_map, uv).rgb;
    vec2 offset = vec2(dot(t, view), -dot(b, view)) * channels.r * parameters.indirect_scale;
    float u = texture(mix_map, uv + offset).r + channels.b * parameters.mix_blue_scale;
    vec3 diffuse = texture(color_ramp, vec2(u, parameters.row)).rgb;

    vec2 xy = texture(normal_map, uv).xy;
    vec3 mapped = normalize(t * xy.x + b * xy.y + n * sqrt(clamp(1.0 - dot(xy, xy), 0.0, 1.0)));
    vec3 glow = texture(color_ramp, vec2(u * parameters.emission_u_scale, parameters.row)).rgb;
    float grazing = 1.0 - clamp(dot(mapped, view), 0.0, 1.0);
    float weight = parameters.emission_exponent == 0.0 ? 1.0 : pow(grazing, parameters.emission_exponent);
    vec3 emission = mix(glow * glow, glow, weight) * parameters.emission_intensity;

    if (material.lights.w != 0u) {
        vec3 hemisphere = mix(unpack_light_color(material.lights.z), unpack_light_color(material.lights.y),
                              clamp(0.5 + 0.5 * mapped.y, 0.0, 1.0));
        diffuse = (diffuse + hemisphere * parameters.diffuse_probe_gain) * world_irradiance(mapped);
    }
    vec3 surface = diffuse * display_to_linear(instance_color.rgb) + emission;
    color = vec4(linear_to_display(surface), vertex_coverage);
}
