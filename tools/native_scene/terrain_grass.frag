#version 450
#extension GL_GOOGLE_include_directive : require
#include "terrain_material/grass_frame.glsl"
#include "terrain_material/grass_lookup.glsl"
#include "outdoor_lighting.glsl"
#ifdef NATIVE_SCENE_MATERIAL_SHADOWS
#include "directional_shadow.glsl"
#endif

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
#ifdef NATIVE_SCENE_MATERIAL_SHADOWS
layout(set = 2, binding = 2) uniform sampler2DShadow grass_shadow_depth;
layout(set = 2, binding = 3, std140) uniform GrassShadow {
    vec4 light_camera[4];
    vec4 parameters; // Directional shadow weight, receiver depth bias, reserved, reserved.
} grass_shadow;
layout(location = 3) in vec3 grass_shadow_position;
#endif
layout(location = 0) out vec4 color;

#ifdef NATIVE_SCENE_MATERIAL_SHADOWS
vec3 light_grass_receiver(vec3 linear) {
    float weight = grass_shadow.parameters.x;
    if (material.lights.w == 0u || weight <= 0.0)
        return light_ground(linear);
    float occlusion = directional_shadow_occlusion(grass_shadow_depth, grass_shadow_position,
                                                  grass_shadow.light_camera, grass_shadow.parameters.y);
    float visibility = 1.0 - clamp(weight, 0.0, 1.0) * occlusion;
    vec3 sun = unpack_light_color(material.lights.x);
    vec3 sky = unpack_light_color(material.lights.y);
    float lambert = max(unpack_light_vector(material.lights.w).y - 1.0, 0.0);
    // Keep the +Y hemisphere and any legacy bounce. The map attenuates the direct Lambert term.
    float bounce = stock_scene_light() ? 0.0 : 0.2;
    return scene_output(linear * (sky + sun * (bounce + lambert * visibility)));
}
#endif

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
#ifdef NATIVE_SCENE_MATERIAL_SHADOWS
    color = vec4(linear_to_display(light_grass_receiver(linear)), 1.0);
#else
    color = vec4(linear_to_display(light_ground(linear)), 1.0);
#endif
}
