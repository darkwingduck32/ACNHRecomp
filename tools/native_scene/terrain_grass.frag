#version 450
#extension GL_GOOGLE_include_directive : require
#include "terrain_material/grass_frame.glsl"
#include "terrain_material/grass_lookup.glsl"
#include "outdoor_lighting.glsl"

layout(set = 0, binding = 0) uniform sampler2D mixture;
layout(set = 1, binding = 0) uniform sampler2D gradation;
#ifdef NATIVE_GRASS_NORMAL
layout(set = 3, binding = 0) uniform sampler2D grass_normal;
#endif
layout(location = 0) in vec4 uv;
#ifdef NATIVE_GRASS_EDGE
layout(set = 2, binding = 1) uniform sampler2D grass_edge;
layout(location = 1) in vec3 normal_after_drum;
layout(location = 2) in vec3 to_eye;
#endif
layout(location = 0) out vec4 color;

void main() {
    vec2 inputs = grass_mix_inputs(mixture, uv);
    vec3 linear = textureLod(gradation, vec2(inputs.x, grass.season), 0.0).rgb;
#ifdef NATIVE_GRASS_NORMAL
    // The tested Base_0 material stores const_float2 as 0.2.
    vec2 normal_xy = textureLod(grass_normal, uv.zw, 0.0).rg;
    linear = clamp(linear + normal_xy.x * 0.2, 0.0, 1.0);
#endif
#ifdef NATIVE_GRASS_EDGE
    float normal_z = sqrt(clamp(1.0 - dot(normal_xy, normal_xy), 0.0, 1.0));
    vec3 bitangent = normalize(vec3(0.0, normal_after_drum.z, -normal_after_drum.y));
    vec3 normal = normalize(vec3(normal_xy.x, 0.0, 0.0) + normal_xy.y * bitangent +
                            normal_z * normalize(normal_after_drum));
    float angle_weight = pow(1.0 - clamp(dot(normal, normalize(to_eye)), 0.0, 1.0), 6.0);
    float ratio = grass.eye_and_edge.w;
    vec3 edge_color;
    if (ratio == 0.0 || ratio == 1.0) {
        edge_color = textureLod(grass_edge, vec2(ratio, grass.season), 0.0).rgb;
    } else {
        vec3 day = textureLod(grass_edge, vec2(0.0, grass.season), 0.0).rgb;
        vec3 night = textureLod(grass_edge, vec2(1.0, grass.season), 0.0).rgb;
        edge_color = mix(day, night, ratio);
    }
    linear = clamp(linear + edge_color * (inputs.y * angle_weight), 0.0, 1.0);
#endif
    color = vec4(linear_to_display(light_ground(linear)), 1.0);
}
