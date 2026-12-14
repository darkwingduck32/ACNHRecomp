#version 450
#extension GL_GOOGLE_include_directive : require
#include "display_color.glsl"
#include "park_surface_probe.glsl"

#define NATIVE_SCENE_INDOOR_SET 1
#include "park_indoor_scene.glsl"

layout(set = 0, binding = 0) uniform sampler2D first_normal;
layout(set = 2, binding = 0) uniform sampler2D opaque_color;
layout(set = 2, binding = 2, std140) uniform WaterView {
    layout(offset = 16) vec2 inverse_extent;
    layout(offset = 32) vec4 eye;
    layout(offset = 80) vec4 screen_right;
    vec4 screen_down;
} view;
layout(set = 3, binding = 0) uniform sampler2D second_normal;
layout(set = 3, binding = 1, std140) uniform WaterMaterial {
    vec4 uv_rows[4];
    vec4 color0;
    vec4 color1;
    vec4 optics;
    vec4 fresnel;
} material;

layout(location = 0) flat in vec4 instance_color;
layout(location = 1) in vec2 uv;
layout(location = 3) in vec3 world_position;
layout(location = 4) in vec3 normal;
layout(location = 0) out vec4 color;

void main() {
    vec3 affine = vec3(uv, 1.0);
    vec2 first_uv = vec2(dot(material.uv_rows[0].xyz, affine), dot(material.uv_rows[1].xyz, affine));
    vec2 second_uv = vec2(dot(material.uv_rows[2].xyz, affine), dot(material.uv_rows[3].xyz, affine));
    // The live draw packs the two evaluated sub-material SRT translations into its instance data.
    vec2 base = texture(first_normal, first_uv + (instance_color.xy - vec2(1.0))).rg;
    vec2 overlay = texture(second_normal, second_uv + (instance_color.zw - vec2(1.0))).rg;
    vec2 slope = base * material.optics.y + overlay * material.optics.z;
    float normal_z = sqrt(clamp(1.0 - dot(base, base), 0.0, 1.0));
    const vec3 world_x = vec3(1.0, 0.0, 0.0);
    vec3 mesh_normal = normalize(normal);
    vec3 bitangent = normalize(cross(mesh_normal, world_x));
    vec3 surface = normalize(mesh_normal * normal_z + world_x * slope.x + bitangent * slope.y);
    vec3 sight = normalize(view.eye.xyz - view.eye.w * world_position);
    float grazing = 1.0 - clamp(dot(surface, sight), 0.0, 1.0);
    float coverage = material.fresnel.w * pow(grazing, material.fresnel.x) * material.fresnel.y;
    if (coverage <= 0.0)
        discard;

    vec2 screen_uv = gl_FragCoord.xy * view.inverse_extent;
    vec2 distortion = vec2(dot(view.screen_right.xyz, surface), dot(view.screen_down.xyz, surface));
    // Stock scales the vertical refraction offset by the scene aspect ratio.
    distortion.y *= view.inverse_extent.y / view.inverse_extent.x;
    vec3 opaque = display_to_linear(texture(opaque_color, clamp(screen_uv - distortion * material.optics.x, 0.0, 1.0)).rgb);
    vec3 shaded = material.color0.rgb + material.color1.rgb;
    if (scene.probe_controls.z != 0.0) {
        // Water uses the normal's alternate azimuth for the material tint and its ordinary azimuth
        // for diffuse irradiance. Both retain the same polar coordinate and the original mip.
        float horizontal = length(surface.xz);
        float cosine = horizontal > 1e-7 ? surface.z / horizontal : 0.0;
        vec2 diffuse_uv = park_probe_coordinates(vec3(surface.x, surface.y, -surface.z));
        vec2 tint_uv = vec2(park_probe_acos(cosine) *
                            (surface.z < 0.0 ? 0.15915493667 : -0.15915493667), diffuse_uv.y);
        vec3 diffuse = textureLod(room_probe_atlas, tint_uv, 4.0).rgb * material.color0.rgb + material.color1.rgb;
        vec3 environment = textureLod(room_probe_atlas, diffuse_uv, 4.0).rgb * scene.probe_eye_gain.w;
        vec3 hemisphere = mix(scene.hemisphere_bottom.rgb, scene.hemisphere_top.rgb, surface.y * 0.5 + 0.5);
        float ndotv = 1.0 - grazing;
        vec3 reflected = fma(vec3(2.0 * ndotv), surface, -sight);
        vec3 specular = park_sample_specular_probe(room_probe_atlas, reflected, material.fresnel.z) * scene.probe_eye_gain.w;
        float roughness = fma(material.optics.w, 0.9, 0.1);
        float k = roughness * roughness * 0.5;
        float visibility = ndotv / fma(ndotv, 1.0 - k, k);
        // The remaining stock edge, depth and fog lobes need separate live inputs.
        shaded = diffuse * (hemisphere + environment) + specular * (visibility * visibility);
    }
    color = vec4(linear_to_display(mix(opaque, shaded, coverage)), coverage);
}
