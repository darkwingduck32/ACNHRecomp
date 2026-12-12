#version 450
#extension GL_GOOGLE_include_directive : require
#include "outdoor_lighting.glsl"

layout(location = 0) flat in vec4 instance_color;
layout(location = 3) in vec3 light_position;
layout(location = 4) flat in vec3 water_view;
layout(location = 0) out vec4 color;

#ifdef NATIVE_SCENE_WATER_FISH
layout(set = 0, binding = 0) uniform sampler2D fish_depth;

float fish_coverage() {
    // The fish pass contains the animated mesh at its evaluated depth. The
    // water reads that mask in screen space, so the fish cannot cover land.
    float depth = texelFetch(fish_depth, ivec2(gl_FragCoord.xy), 0).r;
    return depth < 1.0 && depth >= gl_FragCoord.z - 0.001 ? 0.72 : 0.0;
}
#endif

const vec3 luma_weights = vec3(0.2126, 0.7152, 0.0722);

// World-space phase keeps independently published tiles continuous. Fade
// each wave when its projected period is too small to resolve.
vec3 ripple(vec2 position, vec2 frequency, float shift, float amplitude) {
    float phase = dot(position, frequency) + shift;
    float resolved = 1.0 - smoothstep(0.8, 2.8, fwidth(phase));
    return amplitude * resolved * vec3(frequency * cos(phase), sin(phase));
}

vec3 waterfall_light(float time) {
    vec3 face = cross(dFdx(light_position), dFdy(light_position));
    float area = dot(face, face);
    vec3 normal = area > 1e-10 ? face * inversesqrt(area) : vec3(0.0, 1.0, 0.0);
    if (dot(normal, water_view) < 0.0)
        normal = -normal;

    // Width runs along the authored face. The vertical phase descends in world
    // space and stays continuous across neighboring waterfall tiles.
    vec2 across = vec2(normal.z, -normal.x);
    float width = dot(across, across);
    across = width > 0.01 ? across * inversesqrt(width) : vec2(1.0, 0.0);
    vec2 surface = vec2(dot(light_position.xz, across), light_position.y);
    float ribbons = ripple(surface, vec2(1.8, 0.24), 7.0 * time, 0.32).z +
                    ripple(surface, vec2(-0.53, 1.31), 41.0 * time, 0.13).z;
    float foam = smoothstep(0.09, 0.39, ribbons);
    vec3 water = display_to_linear(instance_color.rgb) * (0.88 + ribbons * 0.6);
    vec3 diffusion = material.lights.w == 0u ? vec3(0.9, 1.0, 1.1) : world_irradiance(normal);
    return mix(water, vec3(0.62, 0.82, 0.9), foam * 0.8) * diffusion;
}

void main() {
    if (material.water_kind == 3u) {
        color = vec4(linear_to_display(max(waterfall_light(material.water_phase), vec3(0.0))), instance_color.a);
        return;
    }
    bool ocean = material.water_kind == 2u;
    vec2 position = light_position.xz;
    float time = material.water_phase;
    vec3 wave;
    if (ocean) {
        wave = ripple(position, vec2(0.22, 0.43), -71.0 * time, 0.22) +
               ripple(position, vec2(-0.46, 0.12), 53.0 * time, 0.13);
    } else {
        wave = ripple(position, vec2(0.89, 0.37), -83.0 * time, 0.11) +
               ripple(position, vec2(-0.38, 1.12), 103.0 * time, 0.07);
    }
    vec3 normal = normalize(vec3(-wave.x, 1.0, -wave.y));
    vec3 up = vec3(0.0, 1.0, 0.0);
    bool lit = material.lights.w != 0u;
    vec3 illumination = lit ? world_irradiance(up) : vec3(0.9, 1.0, 1.1);
    float diffuse = dot(illumination, luma_weights);
    vec3 light = lit ? unpack_light_vector(material.lights.w) - 1.0 : normalize(vec3(-0.4, 0.8, 0.4));
    vec3 sky = lit ? unpack_light_color(material.lights.y) : vec3(0.07, 0.12, 0.18);

    // The water body scatters light with its own tint. The reflected lobe
    // carries the outdoor palette at a lower chroma than opaque lighting.
    vec3 body = display_to_linear(instance_color.rgb);
    body = mix(body, dot(body, luma_weights) * vec3(0.60, 0.92, 1.10), 0.50);
    vec3 reflected = diffuse * vec3(0.15, 0.23, 0.28) + sky * 0.25;
    float grazing = 1.0 - clamp(dot(normal, water_view), 0.0, 1.0);
    float fresnel = 0.06 + 0.48 * pow(grazing, 3.0);
    float glint = pow(max(dot(normal, normalize(light + water_view + 1e-6 * up)), 0.0), 40.0);
    float ripple_light = 1.0 + 0.45 * wave.z + 0.42 * dot(normal.xz, normalize(vec2(0.7, -0.3)));
    vec3 linear = mix(body * diffuse * ripple_light, reflected, fresnel) +
                  diffuse * vec3(0.16, 0.19, 0.21) * glint;
#ifdef NATIVE_SCENE_WATER_FISH
    // The stock mask absorbs green and adds a slight blue tint relative to the lit water.
    linear = mix(linear, linear * vec3(0.75, 0.39, 1.11), fish_coverage());
#endif
    color = vec4(linear_to_display(max(linear, vec3(0.0))), instance_color.a);
}
