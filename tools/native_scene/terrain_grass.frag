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

#ifdef NATIVE_GRASS_EDGE
vec3 sample_grass_edge(float season_v, float ratio) {
    if (ratio == 0.0 || ratio == 1.0)
        return grass_atlas_color(grass_edge, ratio, season_v);

    vec3 day = grass_atlas_color(grass_edge, 0.0, season_v);
    vec3 night = grass_atlas_color(grass_edge, 1.0, season_v);
    return mix(day, night, ratio);
}
#endif

void main() {
    GrassMix inputs = grass_mix_inputs(mixture, uv);
    vec3 linear_color = grass_atlas_color(gradation, inputs.grade_u, grass.season);
#ifdef NATIVE_GRASS_NORMAL
    // The tested Base_0 material stores const_float2 as 0.2.
    vec2 normal_xy = textureLod(grass_normal, uv.zw, 0.0).rg;
    linear_color = clamp(linear_color + normal_xy.x * 0.2, 0.0, 1.0);
#endif
#ifdef NATIVE_GRASS_EDGE
    float normal_z = sqrt(clamp(1.0 - dot(normal_xy, normal_xy), 0.0, 1.0));
    vec3 bitangent = normalize(vec3(0.0, normal_after_drum.z, -normal_after_drum.y));
    vec3 normal = normalize(vec3(normal_xy.x, 0.0, 0.0) + normal_xy.y * bitangent +
                            normal_z * normalize(normal_after_drum));
    float angle_weight = pow(1.0 - clamp(dot(normal, normalize(to_eye)), 0.0, 1.0), 6.0);
    vec3 edge_color = sample_grass_edge(grass.season, grass.eye_and_edge.w);
    linear_color = clamp(linear_color + edge_color * (inputs.edge_mask * angle_weight), 0.0, 1.0);
#endif
    color = vec4(linear_to_display(light_ground(linear_color)), 1.0);
}
