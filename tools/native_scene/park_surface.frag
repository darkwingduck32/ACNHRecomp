#version 450
#extension GL_GOOGLE_include_directive : require
#include "display_color.glsl"
#include "scene_tone.glsl"
#include "park_atmosphere.glsl"
#include "park_surface_probe.glsl"
#ifdef NATIVE_SCENE_PARK_WEARABLE
#include "park_wearable_edge.glsl"
#endif

layout(set = 0, binding = 0) uniform sampler2D albedo_texture;
layout(set = 1, binding = 0) uniform sampler2D normal_texture;
layout(set = 1, binding = 1) uniform sampler2D mix_texture;
#ifdef NATIVE_SCENE_PARK_WEARABLE
layout(set = 1, binding = 2, std140) uniform ParkWearableEdge {
    vec4 controls; // edge width, coordinate brightness, specular width, specular intensity.
} wearable;
#endif
#ifdef NATIVE_SCENE_PARK_MASKED_WEARABLE
layout(set = 1, binding = 3) uniform sampler2D opacity_texture;
#endif
#ifdef NATIVE_SCENE_PARK_MASKED_HAIR
// Stock hair discards below its vertex alpha reference c6[12].w (0.5) and draws front faces only.
layout(location = 10) in float vertex_coverage;
#endif
#ifdef NATIVE_SCENE_PARK_EMISSIVE
layout(set = 1, binding = 2) uniform sampler2D emission_texture;
#endif
#ifdef NATIVE_SCENE_PARK_INDEXED_EMISSION
// The surface emission entry of this draw, animated by the producer's emission motion (surface_emission.frag).
struct EmissionParameters {
    vec4 uv_transform;
    float intensity;
    float edge_sharpness;
    float edge_intensity;
    float alpha_cutoff;
    vec4 alpha_mask_color;
};
layout(set = 4, binding = 0, std430) readonly buffer EmissionMaterials {
    vec4 eye;
    layout(offset = 48)
    EmissionParameters emission_materials[];
};
#endif
#ifdef NATIVE_SCENE_PARK_TINT
// Stock 8fd3c4f2e0249eda and 80026a8fbed1b81a multiply albedo by clamp(mix(c14, c13, mask)). The
// instance color is the live slot (c13 when fixed_color.w is 1, else c14); fixed_color is the other.
layout(set = 1, binding = 2) uniform ParkTint {
    vec4 fixed_color;
} tint;
layout(location = 9) flat in vec3 live_tint;
#ifdef NATIVE_SCENE_PARK_VERTEX_TINT
layout(location = 10) in float vertex_tint_mask;
#else
layout(set = 1, binding = 3) uniform sampler2D tint_mask;
#endif
#endif
layout(set = 2, binding = 0) uniform sampler2D probe_atlas;
#ifdef NATIVE_SCENE_MATERIAL_SHADOWS
#include "directional_shadow.glsl"
layout(set = 2, binding = 4) uniform sampler2DShadow light_depth;
layout(set = 2, binding = 5, std140) uniform DirectionalShadowReceiver {
    vec4 light_camera[4];
    vec4 parameters; // Strength and receiver depth bias.
    vec4 overhead_camera[4];
    vec4 overhead_parameters; // Enabled, receiver bias, top height and height span.
} receiver_shadow;
// Straight-down depth of the structures that stand in the sea (stock tcb_24 covers them).
layout(set = 2, binding = 7) uniform sampler2D overhead_height;

// Stock _418: Park opaque programs darken a surface by the height of what stands above it in the top-down map.
// Common c7[4] = (0.4, 0) and c7[5] = (0.5, 0.2) give 0.4 * sqrt(1 - exp(-0.2 * (above - y))).
float park_spatial_occlusion(vec3 unbent_world) {
    if (receiver_shadow.overhead_parameters.x <= 0.0) return 0.0;
    vec4 world = vec4(unbent_world, 1.0);
    vec2 uv = vec2(dot(receiver_shadow.overhead_camera[0], world), dot(receiver_shadow.overhead_camera[1], world)) * 0.5 + 0.5;
    if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0)))) return 0.0;
    float depth = textureLod(overhead_height, uv, 0.0).r;
    if (depth >= 1.0) return 0.0;
    float above = receiver_shadow.overhead_parameters.z - depth * receiver_shadow.overhead_parameters.w;
    return 0.4 * sqrt(park_saturate(1.0 - exp(-0.2 * (above - unbent_world.y))));
}
#define PARK_SHADOWED_DIRECT(radiance) ((radiance) * shadow_visibility)
#else
#define PARK_SHADOWED_DIRECT(radiance) radiance
#endif

struct ParkSurfaceGrazing {
    vec4 first_color_exponent;
    vec4 second_color_gain;
};

const uint park_surface_grazing_capacity = 503u;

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
    vec4 ground_bounce;
    ParkSurfaceGrazing grazing[park_surface_grazing_capacity];
} scene;
layout(push_constant) uniform ParkSurfacePush {
    layout(offset = 112) float dielectric_f0;
#ifdef NATIVE_SCENE_PARK_WEARABLE
    float view_axis_x;
    float view_axis_y;
    float view_axis_z;
#elif defined(NATIVE_SCENE_PARK_INDEXED_EMISSION)
    // The indexed emissive variant carries its surface emission entry in the feature slot.
    uint emission_material;
    uint grazing_profile;
    float probe_roughness_floor;
#elif defined(NATIVE_SCENE_PARK_EMISSIVE)
    // Exterior Park draws always push feature 1; the emissive variant carries the emission intensity there.
    float emission_intensity;
    uint grazing_profile;
    float probe_roughness_floor;
#else
    float feature;
    uint grazing_profile;
    float probe_roughness_floor;
#endif
} material;

layout(location = 0) in vec2 uv;
layout(location = 1) in vec3 world_position;
layout(location = 2) in float unshifted_world_z;
layout(location = 3) in vec3 tangent;
layout(location = 4) in vec3 bitangent;
layout(location = 5) in vec3 normal;
layout(location = 8) in float unshifted_world_y;
layout(location = 0) out vec4 color;

void main() {
#ifdef NATIVE_SCENE_PARK_MASKED_WEARABLE
    // The original _op0 alpha swizzle is preserved in R by the BC4 decoder.
    float opacity = texture(opacity_texture, uv).r;
    if (opacity < 0.5)
        discard;
    // The two-sided profile reverses only the normal axis of the authored basis.
    vec3 shading_normal = gl_FrontFacing ? normal : -normal;
    vec3 mapped_normal = park_tangent_normal(texture(normal_texture, uv).xy, shading_normal, tangent, bitangent);
#elif defined(NATIVE_SCENE_PARK_MASKED_HAIR)
    if (!gl_FrontFacing || vertex_coverage < 0.5)
        discard;
    vec3 mapped_normal = park_tangent_normal(texture(normal_texture, uv).xy, normal, tangent, bitangent);
#else
    // Stock bc449fbb2be39f27 uses CCW front faces, backface culling and unflipped N/T/B.
    vec3 mapped_normal = park_tangent_normal(texture(normal_texture, uv).xy, normal, tangent, bitangent);
#endif
    vec3 to_viewer = normalize(scene.camera_position.xyz - world_position);
    vec3 to_light = -scene.light_travel.xyz;
#ifdef NATIVE_SCENE_PARK_WEARABLE
    vec4 source = texture(albedo_texture, uv);
    vec3 source_albedo = source.rgb;
#else
    vec3 source_albedo = texture(albedo_texture, uv).rgb;
#endif
#ifdef NATIVE_SCENE_PARK_TINT
#ifdef NATIVE_SCENE_PARK_VERTEX_TINT
    float tint_amount = vertex_tint_mask;
#else
    float tint_amount = texture(tint_mask, uv).r;
#endif
    bool live_c13 = tint.fixed_color.w != 0.0;
    vec3 tint_c13 = live_c13 ? live_tint : tint.fixed_color.rgb;
    vec3 tint_c14 = live_c13 ? tint.fixed_color.rgb : live_tint;
    source_albedo *= clamp(mix(tint_c14, tint_c13, tint_amount), 0.0, 1.0);
#endif
    float ndotv = park_saturate(dot(mapped_normal, to_viewer));
    float output_gain = 1.0;
#ifdef NATIVE_SCENE_PARK_WEARABLE
    vec4 mix_sample = texture(mix_texture, uv);
#else
    // The top bit of the grazing profile marks an RGBA mix with roughness in alpha.
    uint grazing_profile = material.grazing_profile & 0x7fffffffu;
    bool alpha_roughness = (material.grazing_profile & 0x80000000u) != 0u;
    if (grazing_profile < park_surface_grazing_capacity) {
        ParkSurfaceGrazing grazing = scene.grazing[grazing_profile];
        vec3 grazing_color = mix(grazing.first_color_exponent.rgb, grazing.second_color_gain.rgb, scene.surface_controls.w);
        float weight = pow(1.0 - ndotv, grazing.first_color_exponent.w);
        source_albedo = clamp(source_albedo + clamp(grazing_color * weight, 0.0, 1.0), 0.0, 1.0);
        output_gain = grazing.second_color_gain.w * grazing.second_color_gain.w;
    }
    vec4 mix_sample = texture(mix_texture, uv);
#endif
#ifdef NATIVE_SCENE_PARK_MASKED_HAIR
    // The hair program selects no metalness map (material_select_metalness 1000); its mix red is the hair mask.
    float metalness = 0.0;
#else
    float metalness = mix_sample.r;
#endif
#if defined(NATIVE_SCENE_PARK_WEARABLE) || defined(NATIVE_SCENE_PARK_EMISSIVE)
    float feature = park_feature_amount(scene.drum_feature.w, 1.0);
#else
    float feature = park_feature_amount(scene.drum_feature.w, material.feature);
#endif
    vec3 light_normal = park_light_normal(mapped_normal, normal, feature, scene.feature_targets.x);
    vec3 albedo = park_adjusted_albedo(source_albedo, feature, scene.surface_controls.y, 0.35);
    vec3 fresnel0 = park_fresnel0(source_albedo, metalness, material.dielectric_f0,
                                 feature, scene.feature_targets.y);
#ifdef NATIVE_SCENE_PARK_WEARABLE
    float roughness = park_roughness(mix_sample.a, 0.9, feature, scene.feature_targets.z);
#else
    float roughness = park_roughness(alpha_roughness ? mix_sample.a : mix_sample.b, 0.9, feature, scene.feature_targets.z);
#endif

    // Authored AO and the independent feature AO still apply without projected World AO.
#ifdef NATIVE_SCENE_MATERIAL_SHADOWS
    float spatial_occlusion = park_spatial_occlusion(vec3(world_position.x, unshifted_world_y, unshifted_world_z));
#else
    const float spatial_occlusion = 0.0;
#endif
    const float shadow_strength = 0.0;
    float world_occlusion = park_world_occlusion(feature, 0.95, scene.feature_targets.w, spatial_occlusion);
    ParkOcclusion occlusion = park_occlusion(mix_sample.g, world_occlusion, albedo,
                                             scene.probe_controls.w, shadow_strength);
    ParkDirectional primary = park_directional(mapped_normal, light_normal, to_viewer, to_light,
                                                scene.light_rgb.rgb, fresnel0, roughness, occlusion);
#ifdef NATIVE_SCENE_MATERIAL_SHADOWS
    float shadow_visibility = 1.0;
    if (receiver_shadow.parameters.x > 0.0) {
        float coverage = directional_shadow_occlusion(light_depth, world_position, receiver_shadow.light_camera,
                                                      receiver_shadow.parameters.y);
        shadow_visibility -= park_saturate(receiver_shadow.parameters.x) * coverage;
    }
#endif
#ifdef NATIVE_SCENE_MATERIAL_SHADOWS
    // Stock _440 is the same shadowed fraction; _474 scales it by 0.7 to 0.85 and removes that share of
    // the probe reflection, so shadowed surfaces lose most of their sky reflection, not only direct light.
    float probe_shadow = 1.0 - shadow_visibility;
#else
    const float probe_shadow = 0.0;
#endif

    vec3 probe_diffuse = park_sample_diffuse_probe(probe_atlas, mapped_normal);
    vec3 hemisphere = mix(scene.hemisphere_bottom.rgb, scene.hemisphere_top.rgb, fma(light_normal.y, 0.5, 0.5));
#ifdef NATIVE_SCENE_PARK_WEARABLE
    // The rim uses the ambient light before AO. Apply the same AO to the diffuse and reflection outputs.
    ParkOcclusion environment_without_ao = ParkOcclusion(occlusion.direct_color, vec3(1.0), occlusion.direct_visibility);
    vec3 ground = scene.ground_bounce.w != 0.0 ? scene.ground_bounce.rgb : probe_diffuse;
    vec3 ambient = park_diffuse_environment(light_normal, probe_diffuse, ground, hemisphere,
        fresnel0, primary.diffuse_weight, environment_without_ao, scene.probe_controls.z, scene.probe_controls.x,
        scene.surface_controls.x, scene.probe_controls.y);
    vec3 environment_diffuse = ambient * occlusion.environment_color;
    float grazing = 1.0 - ndotv;
    float edge_mask = park_wearable_edge_mask(grazing, source.a, wearable.controls.x);
    vec3 diffuse_albedo = park_wearable_diffuse_albedo(albedo, mix_sample.b, edge_mask, wearable.controls.y);
    vec3 diffuse = park_diffuse_radiance(PARK_SHADOWED_DIRECT(primary.diffuse_weight), environment_diffuse,
                                        diffuse_albedo, metalness);
#else
    vec3 environment_diffuse = park_diffuse_environment(light_normal, probe_diffuse, probe_diffuse, hemisphere,
        fresnel0, primary.diffuse_weight, occlusion, scene.probe_controls.z, scene.probe_controls.x,
        scene.surface_controls.x, scene.probe_controls.y);
    vec3 diffuse = park_diffuse_radiance(PARK_SHADOWED_DIRECT(primary.diffuse_weight), environment_diffuse,
                                        albedo, metalness);
#endif

    vec3 reflection = park_reflected_probe_direction(mapped_normal, to_viewer, unshifted_world_z, scene.drum_feature.xyz);
#ifdef NATIVE_SCENE_PARK_WEARABLE
    float probe_roughness = roughness;
#else
    float probe_roughness = material.probe_roughness_floor >= 0.0
        ? max(alpha_roughness ? mix_sample.a : mix_sample.b, material.probe_roughness_floor) : roughness;
#endif
    vec3 probe_specular = park_sample_specular_probe(probe_atlas, reflection, 3.0 * probe_roughness);
    vec3 edge = park_probe_edge_radiance(light_normal, to_viewer, ndotv, scene.edge_direction.xyz,
        scene.edge_view_axis.xyz, scene.edge_curve, scene.surface_controls.z, scene.edge_color.rgb);
#ifdef NATIVE_SCENE_PARK_WEARABLE
    // The perspective clip W row aligns with the normal of the camera's XY plane.
    vec3 view_normal = vec3(material.view_axis_x, material.view_axis_y, material.view_axis_z);
    float view_length_squared = dot(view_normal, view_normal);
    vec3 view_axis = view_length_squared > 1e-20 ? view_normal * inversesqrt(view_length_squared) : to_viewer;
    float direct_edge_luma = park_wearable_screen_facing(light_normal, to_light, view_axis) *
        dot(scene.light_rgb.rgb, park_archive_luma) * (1.0 - scene.surface_controls.x);
    edge += park_wearable_edge_specular(ambient, diffuse_albedo, direct_edge_luma, edge_mask, grazing,
                                       wearable.controls.z, wearable.controls.w);
#endif
    vec3 environment_specular = park_specular_environment(probe_specular, fresnel0, ndotv, roughness,
        dot(light_normal, to_light), metalness, probe_shadow, scene.surface_controls.x,
        scene.probe_controls.z, scene.probe_controls.x, occlusion, edge);

    // The outdoor perspective projection uses clip W = -view Z.
    float view_depth = 1.0 / gl_FragCoord.w;
    vec3 scattering = park_distance_scattering(scene.light_rgb.rgb, dot(-to_viewer, to_light), view_depth,
        scene.scatter_color, scene.scatter_range, vec2(-1.89999997616, 0.05038760975),
        vec2(0.5866109729, 0.1144779995));
    vec3 radiance = (diffuse + PARK_SHADOWED_DIRECT(primary.specular) + environment_specular + scattering) * output_gain;
#ifdef NATIVE_SCENE_PARK_INDEXED_EMISSION
    // Stock c91d4451a6f97857 adds tcb_E x c6[17].w x (1 - min(pow(1 - N.V, c6[10].z), c6[10].w)) x c6[8].w;
    // the entry's intensity already carries const_color4.a and the producer's motion.
    EmissionParameters emission = emission_materials[material.emission_material];
    float edge_curve = emission.edge_sharpness == 0.0 ? 1.0 : pow(1.0 - ndotv, emission.edge_sharpness);
    radiance += texture(emission_texture, uv * emission.uv_transform.xy + emission.uv_transform.zw).rgb *
                emission.intensity * (1.0 - clamp(edge_curve, 0.0, emission.edge_intensity));
#elif defined(NATIVE_SCENE_PARK_EMISSIVE)
    // Stock bc449fbb2be39f27 adds tcb_E times material_emission_intensity (c6[8].w) to the lit color.
    radiance += texture(emission_texture, uv).rgb * material.emission_intensity;
#endif
    if (scene.tone.z != 0.0)
        radiance = apply_scene_tone(radiance, scene.tone.x, scene.tone.y);
#ifdef NATIVE_SCENE_PARK_MASKED_WEARABLE
    color = vec4(linear_to_display(radiance), opacity);
#else
    color = vec4(linear_to_display(radiance), 1.0);
#endif
}
