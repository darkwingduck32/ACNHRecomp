#version 450
#extension GL_GOOGLE_include_directive : require

#ifndef NATIVE_SCENE_WATERFALL
#define NATIVE_SCENE_WATERFALL
#endif
#include "outdoor_lighting.glsl"
#include "park_surface_brdf.glsl"

layout(set = 0, binding = 0) uniform sampler2D water_albedo;
layout(set = 1, binding = 0) uniform sampler2D water_normal;
layout(set = 1, binding = 1) uniform sampler2D water_specular;
layout(set = 1, binding = 2, std140) uniform Waterfall {
    vec4 uv_transform[3];
    vec4 optics;     // Indirect displacement in U and V, roughness, Fresnel reflectance.
    vec4 tone;       // Foam scale, angular blend offset, scale, and exponent.
    vec4 deep_color;
    vec4 edge_color;
    vec4 foam_color;
} waterfall;

layout(location = 0) in vec2 surface_uv;
layout(location = 1) in vec4 surface_color;
layout(location = 2) in vec3 surface_normal;
layout(location = 3) in vec3 surface_tangent;
layout(location = 4) in vec3 surface_bitangent;
layout(location = 5) in vec3 from_eye;
layout(location = 0) out vec4 color;

vec2 scroll_uv(vec4 transform, vec2 flow) {
    return fma(surface_uv, transform.xy, transform.zw + flow);
}

void main() {
    // The original translucent material takes opacity from the mesh's alpha channel.
    if (surface_color.a <= 0.0)
        discard;

    vec3 view_direction = normalize(from_eye);
    vec3 tangent = normalize(surface_tangent);
    vec3 bitangent = normalize(surface_bitangent);
    vec2 uv = scroll_uv(waterfall.uv_transform[0], material.flow_offset.xy);
    vec2 secondary_uv = scroll_uv(waterfall.uv_transform[1], material.flow_offset.zw);

    // The undistorted albedo drives view-dependent warping in the tangent frame.
    float indirect = texture(water_albedo, uv).r;
    vec2 incident = vec2(-dot(view_direction, tangent), dot(view_direction, bitangent));
    vec2 warped_uv = fma(indirect * waterfall.optics.xy, incident, uv);
    vec2 normal_xy = texture(water_normal, warped_uv).rg * surface_color.g;
    vec3 normal = park_tangent_normal(normal_xy, surface_normal, tangent, bitangent);

    // The same authored grayscale specular mask runs through both scrolling lanes.
    float foam = clamp((texture(water_albedo, warped_uv).r + surface_color.r - 1.0) * waterfall.tone.x, 0.0, 1.0);
    foam += surface_color.b * texture(water_specular, warped_uv).r * texture(water_specular, secondary_uv).r;
    float grazing = 1.0 - clamp(dot(-view_direction, normal), 0.0, 1.0);
    float edge = clamp(fma(pow(grazing, waterfall.tone.w), waterfall.tone.z, waterfall.tone.y), 0.0, 1.0);
    vec3 tint = mix(waterfall.deep_color.rgb, waterfall.edge_color.rgb, min(edge * 2.0, 1.0));
    tint += surface_color.b * waterfall.foam_color.rgb;

    // Use the evaluated exterior lights for the body and the mapped reflection lobe.
    vec3 diffuse = vec3(0.9, 1.0, 1.1);
    vec3 specular = vec3(0.0);
    if (material.lights.w != 0u) {
        vec3 to_light = normalize(unpack_light_vector(material.lights.w) - 1.0);
        vec3 sun = legacy_light_color(material.lights.x, true);
        ParkOcclusion ao = ParkOcclusion(vec3(1.0), vec3(1.0), 1.0);
        ParkDirectional direct = park_directional(normal, normal, -view_direction, to_light, sun,
                                                   vec3(waterfall.optics.w), 0.1 + waterfall.optics.z, ao);
        vec3 sky = legacy_light_color(material.lights.y, false);
        vec3 ground = legacy_light_color(material.lights.z, false);
        diffuse = mix(ground, sky, normal.y * 0.5 + 0.5) + direct.diffuse_weight;
        specular = direct.specular + sky * mix(waterfall.optics.w, 1.0, pow(grazing, 5.0)) * edge;
    }
    vec3 linear = (tint + vec3(foam)) * diffuse + specular;
    color = vec4(linear_to_display(max(linear, vec3(0.0))), surface_color.a);
}
