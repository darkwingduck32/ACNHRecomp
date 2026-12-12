#version 450
#extension GL_GOOGLE_include_directive : require
#define NATIVE_SCENE_INDEXED_SURFACE 1
#include "../outdoor_lighting.glsl"

layout(set = 0, binding = 0) uniform sampler2D mix_map;

struct WindowMaterial {
    vec4 emission_colors[4];
    vec4 emission_uv;
    vec4 controls;
};
layout(set = 1, binding = 0, std430) readonly buffer WindowMaterials {
    vec4 eye;
    vec4 environment;
    layout(offset = 96) WindowMaterial windows[];
};

layout(location = 1) in vec2 uv;
layout(location = 3) in vec3 light_position;
layout(location = 0) out vec4 color;

void main() {
    WindowMaterial pane = windows[material.surface_index];
    vec3 view = normalize(eye.xyz - eye.w * light_position);
    // Park_UBER TexCoord2 offsets U and V along the camera ray before Maya SRT.
    vec2 shift = vec2(-view.x, view.y) * (0.5 * pane.controls.y);
    vec2 emiss_uv = (uv + shift) * pane.emission_uv.xy + pane.emission_uv.zw;
    // The authored sampler repeats U and clamps V. Clamp V at the texel centers.
    float half_texel = 0.5 / float(textureSize(mix_map, 0).y);
    emiss_uv.y = clamp(emiss_uv.y, half_texel, 1.0 - half_texel);
    float weight = texture(mix_map, emiss_uv).g;
    vec3 day = mix(pane.emission_colors[0].rgb, pane.emission_colors[1].rgb, weight);
    vec3 night = mix(pane.emission_colors[2].rgb, pane.emission_colors[3].rgb, weight);
    float intensity = pane.controls.w != 0.0 || environment.y < 0.0 ? pane.controls.x : environment.y;
    vec3 surface = mix(day, night, environment.x) * intensity;

    if (material.lights.w != 0u) {
        vec3 normal = cross(dFdy(light_position), dFdx(light_position));
        normal *= inversesqrt(max(dot(normal, normal), 1e-20));
        vec3 reflection = reflect(-view, normal);
        vec3 sky = unpack_light_color(material.lights.y);
        vec3 ground = unpack_light_color(material.lights.z);
        float grazing = 1.0 - clamp(dot(normal, view), 0.0, 1.0);
        float fresnel = mix(pane.controls.z, 1.0, pow(grazing, 5.0));
        surface += fresnel * mix(ground, sky, clamp(0.5 + 0.5 * reflection.y, 0.0, 1.0));
    }
    color = vec4(linear_to_display(surface), 1.0);
}
