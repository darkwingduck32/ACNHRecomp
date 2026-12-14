#version 450

// Park cube fragments 234edc46960c4db4 (room surface) and 5ff30302d9fe9eff (room detail).
layout(constant_id = 0) const uint room_detail = 0u;

layout(set = 0, binding = 0) uniform sampler2D albedo_map;
layout(set = 0, binding = 1) uniform sampler2D normal_map;
layout(set = 0, binding = 2) uniform sampler2D mix_map;
layout(set = 0, binding = 3) uniform sampler2D prior_probe;

layout(set = 0, binding = 4, std140) uniform ProbeEnvironment {
    vec4 hemi_upper;
    vec4 hemi_lower;
    vec4 direct_radiance;
    vec4 light_travel;
    vec4 probe_controls;
    vec4 diffuse_controls;
    vec4 response_controls;
    vec4 atlas_rotation;
} env;

layout(set = 0, binding = 5, std140) uniform ProbeMaterial {
    vec4 material_response;
    vec4 fill_color;
    vec4 fill_and_alpha;
} material;

layout(location = 0) in vec2 uv;
layout(location = 1) in vec3 world_normal;
layout(location = 2) in vec3 world_tangent;
layout(location = 3) in vec3 world_bitangent;
layout(location = 4) in vec4 eye_to_vertex_and_world_z;
layout(location = 0) out vec4 color;

// Original Park BNSH constants. The atlas processor uses these polar
// coordinates with repeat U, mirrored repeat V and linear mip filtering.
const float pi = 3.1415927410125732421875;
const float inv_pi = 0.3183098733425140380859375;
const float norm_floor = 1.0000000116860974e-7;
const vec3 luminance_weights = vec3(0.298911988735198974609375,
                                     0.586610972881317138671875, 0.114477999508380889892578125);

float polar_angle(float value) {
    float magnitude = abs(value);
    float angle = fma(fma(fma(magnitude, -0.0187292993068695068359375, 0.074261002242565155029296875),
                           magnitude, -0.212114393711090087890625),
                      magnitude, 1.570728778839111328125) * sqrt(max(1.0 - magnitude, 0.0));
    return value < 0.0 ? pi - angle : angle;
}

float surface_cosine(vec3 a, vec3 b) {
    return clamp(fma(a.z, b.z, fma(a.x, b.x, a.y * b.y)), 0.0, 1.0);
}

vec2 probe_uv(vec3 direction, bool reflected_lookup) {
    float horizontal = length(direction.xz);
    float cosine = horizontal > norm_floor ? direction.x / horizontal : 0.0;
    bool positive_u = reflected_lookup ? direction.z > 0.0 : direction.z < 0.0;
    return vec2((positive_u ? 0.5 : -0.5) * polar_angle(cosine), polar_angle(direction.y)) * inv_pi;
}

vec3 probe_radiance(vec3 sampled) {
    float luminance = dot(sampled, luminance_weights);
    return fma(sampled - luminance, vec3(env.probe_controls.y), vec3(luminance)) * env.probe_controls.x;
}

vec3 fresnel(float cosine, vec3 at_normal) {
    float edge = pow(1.0 - cosine, 5.0);
    return clamp(edge + fma(at_normal, vec3(-edge), at_normal), 0.0, 1.0);
}

vec3 orient_reflection(vec3 direction, float world_z) {
    float angle = ((fma(env.atlas_rotation.y, -env.atlas_rotation.z, world_z) + env.atlas_rotation.y) *
                   0.0062500000931322574615478515625) * env.atlas_rotation.x * 0.01745329238474369049072265625;
    float c = cos(angle), s = sin(angle);
    vec2 rotated = vec2(fma(c, direction.y, s * direction.z), fma(-s, direction.y, c * direction.z));
    return vec3(direction.x, fma(rotated - direction.yz, vec2(env.atlas_rotation.z), direction.yz));
}

void main() {
    bool detail = room_detail == 1u;
    vec3 pigment = texture(albedo_map, uv).rgb;
    vec2 normal_xy = texture(normal_map, uv).rg;
    vec3 maps = texture(mix_map, uv).rgb;
    float metal = maps.r;
    float map_occlusion = clamp(maps.g, 0.0, 1.0);
    vec3 authored_normal = normalize(world_normal);
    vec3 incoming_eye = normalize(eye_to_vertex_and_world_z.xyz);
    vec3 from_light = env.light_travel.xyz;
    float normal_z = sqrt(clamp(1.0 - fma(normal_xy.x, normal_xy.x, normal_xy.y * normal_xy.y), 0.0, 1.0));
    vec3 mapped_normal = normalize(fma(authored_normal, vec3(normal_z),
                                       fma(normalize(world_tangent), vec3(normal_xy.x), normalize(world_bitangent) * normal_xy.y)));
    float response = material.material_response.z;
    float shading_amount = clamp(response >= 0.0 ? env.probe_controls.w * response : env.probe_controls.w - response,
                                 0.0, 1.0) * 0.6;
    float roughness_source = fma(maps.b, 0.9, 0.1);
    float roughness = fma(env.diffuse_controls.z - roughness_source, shading_amount, roughness_source);
    vec3 light_normal = fma(authored_normal - mapped_normal, vec3(shading_amount * env.diffuse_controls.x), mapped_normal);
    float eye_cosine = surface_cosine(mapped_normal, -incoming_eye);
    vec3 reflected = fma(mapped_normal, vec3(2.0 * eye_cosine), incoming_eye);
    reflected = orient_reflection(reflected, eye_to_vertex_and_world_z.w);
    vec2 specular_uv = probe_uv(reflected, true);
    vec2 diffuse_uv = detail ? probe_uv(mapped_normal, false) : specular_uv;
    vec3 diffuse_probe = probe_radiance(textureLod(prior_probe, diffuse_uv, 4.0).rgb);
    vec3 specular_probe = probe_radiance(textureLod(prior_probe, specular_uv, roughness * 3.0).rgb);

    // Both measured cube variants have a neutral white screen AO read.
    float ao_floor = clamp(min(shading_amount, 0.95), 0.0, 1.0) * env.diffuse_controls.w;
    float occlusion = max(1.0 - maps.g, clamp(ao_floor, 0.0, 1.0));
    if (!detail)
        occlusion = mix(clamp(occlusion, 0.0, 1.0), max(1.0 - maps.g, 0.0) + ao_floor, material.material_response.w);
    float ambient_ao = 1.0 - clamp(occlusion, 0.0, 1.0);
    float direct_ao = fma(ambient_ao - map_occlusion, env.response_controls.y, 1.0);

    vec3 base = pigment;
    if (!detail) {
        float brightest = max(max(pigment.r, pigment.g), pigment.b);
        base *= brightest > 0.0 ? material.material_response.y / brightest : 0.0;
    }
    float albedo_power = clamp(min(shading_amount * env.response_controls.x, 0.35), 0.0, 1.0);
    vec3 diffuse_color = fma(fma(base, base, -base), vec3(albedo_power), base);
    vec3 albedo_ao = maps.g * (diffuse_color * diffuse_color);
    vec3 direct_modulation = fma(-albedo_ao, vec3(map_occlusion), albedo_ao + map_occlusion);
    vec3 diffuse_modulation = fma(-albedo_ao, vec3(ambient_ao), albedo_ao + ambient_ao);
    vec3 fresnel_color = fma(base - material.material_response.x, vec3(metal), vec3(material.material_response.x));
    fresnel_color = fma(env.diffuse_controls.y - fresnel_color, vec3(min(shading_amount, 0.5)), fresnel_color);

    // The captured cube binds ALWAYS comparison and a disabled projector. Local cluster
    // colors, projected-ground bounce, optional edge glow and scene fog are zero.
    vec3 half_direction = normalize(-incoming_eye - from_light);
    float light_cosine = surface_cosine(light_normal, -from_light);
    float normal_half = surface_cosine(light_normal, half_direction);
    float light_half = surface_cosine(half_direction, -from_light);
    vec3 direct_fresnel = fresnel(light_half, fresnel_color);
    vec3 direct_light = direct_modulation * (direct_ao * env.direct_radiance.rgb);
    vec3 direct_diffuse = (1.0 - direct_fresnel) * (light_cosine * direct_light);
    float roughness2 = roughness * roughness;
    float roughness4 = roughness2 * roughness2;
    float half_square = normal_half * normal_half;
    float direct_distribution = fma(half_square, roughness4, -half_square) + 1.0;
    float half_roughness2 = roughness2 * 0.5;
    float probe_denominator = 1.0 / (half_roughness2 + fma(eye_cosine, -half_roughness2, eye_cosine));
    float light_denominator = 1.0 / (half_roughness2 + fma(light_cosine, -half_roughness2, light_cosine));
    float direct_visibility = (probe_denominator * 0.25) * light_denominator;
    float direct_factor = light_cosine * (direct_visibility * (roughness4 * (1.0 / (direct_distribution * direct_distribution))));
    vec3 direct_specular = ((direct_fresnel * direct_light) * direct_factor) * inv_pi;

    vec3 hemisphere = fma(env.hemi_upper.rgb - env.hemi_lower.rgb, vec3(fma(light_normal.y, 0.5, 0.5)), env.hemi_lower.rgb);
    vec3 ambient_diffuse = fma(diffuse_probe * fma(-fresnel_color, vec3(pi), vec3(pi)),
                               vec3(0.952380955219268798828125), hemisphere * (1.0 - fresnel_color));
    vec3 diffuse = (diffuse_color * (1.0 - metal)) *
        fma(diffuse_modulation, ambient_diffuse, direct_diffuse) * inv_pi;
    vec3 specular = (eye_cosine * eye_cosine) * (fresnel(eye_cosine, fresnel_color) *
                                               (probe_denominator * probe_denominator)) * specular_probe;
    vec3 total = fma(diffuse_modulation, specular, direct_specular) + diffuse;
    color = vec4(mix(total, material.fill_color.rgb, material.fill_and_alpha.x) * env.probe_controls.z,
                 material.fill_and_alpha.y);
}
