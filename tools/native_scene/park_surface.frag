#version 450
#extension GL_GOOGLE_include_directive : require
#include "display_color.glsl"
#include "scene_tone.glsl"
#include "park_atmosphere.glsl"
#include "park_surface_probe.glsl"

layout(set = 0, binding = 0) uniform sampler2D albedo_texture;
layout(set = 1, binding = 0) uniform sampler2D normal_texture;
layout(set = 1, binding = 1) uniform sampler2D mix_texture;
layout(set = 2, binding = 0) uniform sampler2D probe_atlas;

struct ParkSurfaceGrazing {
    vec4 first_color_exponent;
    vec4 second_color_gain;
};

const uint park_surface_grazing_capacity = 504u;

layout(set = 2, binding = 1, std140) uniform ParkSurfaceScene {
    vec4 camera_position;
    vec4 light_travel;
    vec4 light_rgb;
    vec4 hemisphere_top;
    vec4 hemisphere_bottom;
    vec4 drum_feature;
    vec4 probe_controls;
    vec4 feature_targets;
    vec4 surface_controls;
    vec4 edge_direction;
    vec4 edge_color;
    vec4 edge_view_axis;
    vec4 edge_curve;
    vec4 tone;
    vec4 scatter_color;
    vec4 scatter_range;
    ParkSurfaceGrazing grazing[park_surface_grazing_capacity];
} scene;
layout(push_constant) uniform ParkSurfacePush {
    layout(offset = 112) float dielectric_f0;
    float feature;
    uint grazing_profile;
    float probe_roughness_floor;
} material;

layout(location = 0) in vec2 uv;
layout(location = 1) in vec3 world_position;
layout(location = 2) in float unshifted_world_z;
layout(location = 3) in vec3 tangent;
layout(location = 4) in vec3 bitangent;
layout(location = 5) in vec3 normal;
layout(location = 0) out vec4 color;

void main() {
    // Stock bc449fbb2be39f27 uses CCW front faces, backface culling and unflipped N/T/B.
    vec3 mapped_normal = park_tangent_normal(texture(normal_texture, uv).xy, normal, tangent, bitangent);
    vec3 to_viewer = normalize(scene.camera_position.xyz - world_position);
    vec3 to_light = -scene.light_travel.xyz;
    vec3 source_albedo = texture(albedo_texture, uv).rgb;
    float ndotv = park_saturate(dot(mapped_normal, to_viewer));
    float output_gain = 1.0;
    if (material.grazing_profile < park_surface_grazing_capacity) {
        ParkSurfaceGrazing grazing = scene.grazing[material.grazing_profile];
        vec3 grazing_color = mix(grazing.first_color_exponent.rgb, grazing.second_color_gain.rgb, scene.surface_controls.w);
        float weight = pow(1.0 - ndotv, grazing.first_color_exponent.w);
        source_albedo = clamp(source_albedo + clamp(grazing_color * weight, 0.0, 1.0), 0.0, 1.0);
        output_gain = grazing.second_color_gain.w * grazing.second_color_gain.w;
    }
    vec3 mix_sample = texture(mix_texture, uv).rgb;
    float metalness = mix_sample.r;
    float feature = park_feature_amount(scene.drum_feature.w, material.feature);
    vec3 light_normal = park_light_normal(mapped_normal, normal, feature, scene.feature_targets.x);
    vec3 albedo = park_adjusted_albedo(source_albedo, feature, scene.surface_controls.y, 0.35);
    vec3 fresnel0 = park_fresnel0(source_albedo, metalness, material.dielectric_f0,
                                 feature, scene.feature_targets.y);
    float roughness = park_roughness(mix_sample.b, 0.9, feature, scene.feature_targets.z);

    // This opt-in draw has no projected World AO, stock shadow or clustered lights.
    // Authored AO and the independent feature AO still apply. Until the vertex
    // ground lookup is bound, negative-facing normals retain the diffuse probe.
    const float spatial_occlusion = 0.0;
    const float shadow_strength = 0.0;
    float world_occlusion = park_world_occlusion(feature, 0.95, scene.feature_targets.w, spatial_occlusion);
    ParkOcclusion occlusion = park_occlusion(mix_sample.g, world_occlusion, albedo,
                                             scene.probe_controls.w, shadow_strength);
    ParkDirectional primary = park_directional(mapped_normal, light_normal, to_viewer, to_light,
                                                scene.light_rgb.rgb, fresnel0, roughness, occlusion);

    vec3 probe_diffuse = park_sample_diffuse_probe(probe_atlas, mapped_normal);
    vec3 hemisphere = mix(scene.hemisphere_bottom.rgb, scene.hemisphere_top.rgb, fma(light_normal.y, 0.5, 0.5));
    vec3 environment_diffuse = park_diffuse_environment(light_normal, probe_diffuse, probe_diffuse, hemisphere,
        fresnel0, primary.diffuse_weight, occlusion, scene.probe_controls.z, scene.probe_controls.x,
        scene.surface_controls.x, scene.probe_controls.y);
    vec3 diffuse = park_diffuse_radiance(primary.diffuse_weight, environment_diffuse, albedo, metalness);

    vec3 reflection = park_reflected_probe_direction(mapped_normal, to_viewer, unshifted_world_z, scene.drum_feature.xyz);
    float probe_roughness = material.probe_roughness_floor >= 0.0
        ? max(mix_sample.b, material.probe_roughness_floor) : roughness;
    vec3 probe_specular = park_sample_specular_probe(probe_atlas, reflection, 3.0 * probe_roughness);
    vec3 edge = park_probe_edge_radiance(light_normal, to_viewer, ndotv, scene.edge_direction.xyz,
        scene.edge_view_axis.xyz, scene.edge_curve, scene.surface_controls.z, scene.edge_color.rgb);
    vec3 environment_specular = park_specular_environment(probe_specular, fresnel0, ndotv, roughness,
        dot(light_normal, to_light), metalness, shadow_strength, scene.surface_controls.x,
        scene.probe_controls.z, scene.probe_controls.x, occlusion, edge);

    // The outdoor perspective projection uses clip W = -view Z.
    float view_depth = 1.0 / gl_FragCoord.w;
    vec3 scattering = park_distance_scattering(scene.light_rgb.rgb, dot(-to_viewer, to_light), view_depth,
        scene.scatter_color, scene.scatter_range, vec2(-1.89999997616, 0.05038760975),
        vec2(0.5866109729, 0.1144779995));
    vec3 radiance = (diffuse + primary.specular + environment_specular + scattering) * output_gain;
    if (scene.tone.z != 0.0)
        radiance = apply_scene_tone(radiance, scene.tone.x, scene.tone.y);
    color = vec4(linear_to_display(radiance), 1.0);
}
