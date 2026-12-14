#version 450
#extension GL_GOOGLE_include_directive : require
#include "display_color.glsl"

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
    vec3 opaque = display_to_linear(texture(opaque_color, clamp(screen_uv - distortion * material.optics.x, 0.0, 1.0)).rgb);
    // A unit diffuse probe preserves the two authored colors until the room's environment,
    // projected light and scene fog are available as direct inputs.
    vec3 shaded = material.color0.rgb + material.color1.rgb;
    color = vec4(linear_to_display(mix(opaque, shaded, coverage)), coverage);
}
