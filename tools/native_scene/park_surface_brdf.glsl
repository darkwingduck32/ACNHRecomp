#ifndef NATIVE_SCENE_PARK_SURFACE_BRDF_GLSL
#define NATIVE_SCENE_PARK_SURFACE_BRDF_GLSL

const float park_pi = 3.1415927410125732421875;
const vec3 park_archive_luma = vec3(0.2989119887, 0.5866109729, 0.1144779995);

float park_saturate(float value) { return clamp(value, 0.0, 1.0); }

vec3 park_tangent_normal(vec2 xy, vec3 n, vec3 t, vec3 b) {
    float z = sqrt(park_saturate(1.0 - dot(xy, xy)));
    return normalize(normalize(t) * xy.x + normalize(b) * xy.y + normalize(n) * z);
}

float park_feature_amount(float user0_37_x, float mat_23_w) {
    float raw = mat_23_w >= 0.0 ? user0_37_x * mat_23_w : user0_37_x - mat_23_w;
    return 0.6 * park_saturate(raw);
}

vec3 park_light_normal(vec3 mapped, vec3 unflipped_geometry, float feature, float user0_39_x) {
    return mix(mapped, normalize(unflipped_geometry), feature * user0_39_x);
}

vec3 park_adjusted_albedo(vec3 albedo, float feature, float user0_65_x, float archive_cap) {
    return mix(albedo, albedo * albedo, park_saturate(min(feature * user0_65_x, archive_cap)));
}

vec3 park_fresnel0(vec3 original_albedo, float metalness, float mat_7_w, float feature, float user0_39_y) {
    vec3 base = mix(vec3(mat_7_w), original_albedo, metalness);
    return mix(base, vec3(user0_39_y), min(feature, 0.5));
}

float park_roughness(float sample_value, float archive_scale, float feature, float target_roughness) {
    float base = fma(sample_value, archive_scale, 0.1);
    return fma(target_roughness - base, feature, base);
}

struct ParkOcclusion {
    vec3 direct_color;
    vec3 environment_color;
    float direct_visibility;
};

float park_world_occlusion(float feature, float archive_feature_cap, float user0_39_w, float ground_occlusion) {
    return park_saturate(fma(park_saturate(min(feature, archive_feature_cap)), user0_39_w, ground_occlusion));
}

ParkOcclusion park_occlusion(float raw_ao, float world_occlusion, vec3 adjusted_albedo,
                              float world_shadow_mix, float shadow_strength) {
    float base = 1.0 - park_saturate(1.0 - raw_ao);
    float combined = 1.0 - park_saturate(max(world_occlusion, 1.0 - raw_ao));
    vec3 pigment = raw_ao * adjusted_albedo * adjusted_albedo;
    return ParkOcclusion(pigment + base * (1.0 - pigment), pigment + combined * (1.0 - pigment),
                         (1.0 - shadow_strength) * fma(combined - base, world_shadow_mix, 1.0));
}

struct ParkDirectional {
    vec3 diffuse_weight;
    vec3 specular;
};

ParkDirectional park_directional(vec3 mapped_n, vec3 light_n, vec3 to_viewer, vec3 to_light,
                                  vec3 irradiance, vec3 fresnel0, float roughness, ParkOcclusion ao
#ifdef NATIVE_SCENE_INDOOR_LIGHT_MASK
                                  , float fresnel_weight
#endif
                                  ) {
    vec3 h = normalize(to_viewer + to_light);
    float ndotv = park_saturate(dot(mapped_n, to_viewer));
    float ndotl = park_saturate(dot(light_n, to_light));
    float ndoth = park_saturate(dot(light_n, h));
    float f = pow(1.0 - park_saturate(dot(h, to_light)), 5.0);
    vec3 fresnel = clamp(f + fresnel0 * (1.0 - f), 0.0, 1.0);
#ifdef NATIVE_SCENE_INDOOR_LIGHT_MASK
    fresnel *= fresnel_weight;
#endif
    float k = 0.5 * roughness * roughness;
    float a4 = roughness * roughness * roughness * roughness;
    float distribution_base = fma(ndoth * ndoth, a4 - 1.0, 1.0);
    float distribution = a4 / (distribution_base * distribution_base);
    float visibility = 0.25 / ((k + ndotv * (1.0 - k)) * (k + ndotl * (1.0 - k)));
    vec3 incoming = irradiance * ao.direct_color * (ao.direct_visibility * ndotl);
    return ParkDirectional(incoming * (1.0 - fresnel), incoming * fresnel * (visibility * distribution / park_pi));
}

vec3 park_diffuse_environment(vec3 light_n, vec3 probe_mip4, vec3 ground_bounce, vec3 hemisphere,
                               vec3 fresnel0, vec3 direct_diffuse_weight, ParkOcclusion ao,
                               float probe_saturation, float probe_gain, float ground_rejection,
                               float direct_luma_compensation) {
    const float archive_probe_gain = 0.9523809552;
    vec3 probe = probe_mip4 + park_saturate(-light_n.y) * (1.0 - ground_rejection) * (ground_bounce - probe_mip4);
    probe = mix(vec3(dot(probe, park_archive_luma)), probe, probe_saturation) * probe_gain;
    vec3 irradiance = (1.0 - fresnel0) * (hemisphere + probe * (park_pi * archive_probe_gain));
    float compensation = (1.0 - park_saturate(dot(direct_diffuse_weight, park_archive_luma))) * direct_luma_compensation;
    return irradiance * (1.0 + compensation) * ao.environment_color;
}

vec3 park_diffuse_radiance(vec3 directional_weight, vec3 environment_weight, vec3 diffuse_albedo,
                           float metalness) {
    return (directional_weight + environment_weight) *
           diffuse_albedo * ((1.0 - metalness) / park_pi);
}

#endif
