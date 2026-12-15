#version 450
#extension GL_GOOGLE_include_directive : require

#include "outdoor_lighting.glsl"
#include "park_surface_brdf.glsl"

layout(set = 0, binding = 0) uniform sampler2D river_albedo;
layout(set = 0, binding = 1) uniform sampler2D river_normal;
layout(set = 0, binding = 2) uniform sampler2D river_mix;
layout(set = 0, binding = 3) uniform sampler2D bed_albedo;
layout(set = 0, binding = 4) uniform sampler2D bed_gray;
layout(set = 0, binding = 5, std140) uniform RiverbedMaterial {
    vec4 gray_uv[2];
    vec4 bed_uv[2];
    vec4 tint_roughness;
} bed;

layout(location = 0) in vec2 surface_uv;
layout(location = 1) in vec4 surface_color;
layout(location = 2) in vec3 surface_normal;
layout(location = 3) in vec3 surface_tangent;
layout(location = 4) in vec3 surface_bitangent;
layout(location = 5) in vec3 from_eye;
layout(location = 6) in vec2 field_uv;
layout(location = 0) out vec4 color;

vec2 material_uv(vec4 rows[2]) {
    return vec2(dot(rows[0].xyz, vec3(field_uv, 1.0)), dot(rows[1].xyz, vec3(field_uv, 1.0)));
}

void main() {
    // Park riverbed program 29129d535c93a3c0 uses the original vertex R and G weights.
    vec3 river = texture(river_albedo, surface_uv).rgb;
    vec3 bottom = texture(bed_albedo, material_uv(bed.bed_uv)).rgb;
    float gray = texture(bed_gray, material_uv(bed.gray_uv)).r;
    vec3 base = mix(bottom, river, surface_color.r) * mix(gray * bed.tint_roughness.rgb, vec3(1.0), surface_color.g);
    float occlusion = texture(river_mix, surface_uv).g;
    vec3 normal = park_tangent_normal(texture(river_normal, surface_uv).xy, surface_normal, surface_tangent, surface_bitangent);
    vec3 lit = base;
    if (material.lights.w != 0u) {
        vec3 direction = unpack_light_vector(material.lights.w) - 1.0;
        vec3 sky = legacy_light_color(material.lights.y, false);
        vec3 ground = legacy_light_color(material.lights.z, false);
        vec3 sun = legacy_light_color(material.lights.x, true);
        vec3 diffuse = mix(ground, sky, park_saturate(0.5 + 0.5 * normal.y));
        ParkOcclusion ao = park_occlusion(occlusion, 0.0, base, 0.0, 0.0);
        ParkDirectional direct = park_directional(normal, normal, normalize(-from_eye), direction, sun,
                                                    vec3(0.04), bed.tint_roughness.w, ao);
        lit = base * (diffuse * ao.environment_color + direct.diffuse_weight) + direct.specular;
    }
    color = vec4(linear_to_display(max(lit, vec3(0.0))), 1.0);
}
