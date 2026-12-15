#ifndef NATIVE_SCENE_OUTDOOR_LIGHTING_GLSL
#define NATIVE_SCENE_OUTDOOR_LIGHTING_GLSL

#include "display_color.glsl"
#include "scene_tone.glsl"

layout(push_constant) uniform Material {
#ifdef NATIVE_SCENE_WISP
    layout(offset = 96) uint wisp_emission;
    uint wisp_subtract;
    float wisp_rim_power;
    float wisp_intensity;
#elif defined(NATIVE_SCENE_VIEW_GLASS)
    layout(offset = 96) float glass_exponent;
    float glass_gain;
    float glass_alpha_scale;
#elif defined(NATIVE_SCENE_SOFT_DEPTH)
    layout(offset = 96) float fade_range;
    float alpha_reference;
    uint color_mode;
    float effect_control;
#elif defined(NATIVE_SCENE_WATERFALL)
    layout(offset = 96) vec4 flow_offset;
#elif defined(NATIVE_SCENE_UNDERWATER_RING)
    layout(offset = 96) float alpha_cutoff;
    uint secondary_color;
    float secondary_alpha;
    uint texture_offsets;
#else
#ifdef NATIVE_SCENE_INDEXED_SURFACE
    layout(offset = 96) uint surface_index;
#else
    layout(offset = 96) float alpha_cutoff;
#endif
    layout(offset = 100) uint water_kind;
    layout(offset = 104) float water_phase;
    layout(offset = 108) uint front_faces_only;
#endif
    layout(offset = 112) uvec4 lights;
} material;

// Bit 30 of the packed direction marks the stock exposure model: the colors are
// exposed radiance factors (the sun divided by pi, the sky and ground from the
// evaluated reflection probe) and shaded results pass through the stock tone curve.
const uint stock_scene_light_bit = 0x40000000u;

vec3 unpack_light_vector(uint packed) {
    return vec3(packed & 1023u, (packed >> 10) & 1023u, (packed >> 20) & 1023u) * (2.0 / 1023.0);
}

vec3 unpack_light_color(uint packed) {
    vec3 root = unpack_light_vector(packed) * 2.0;
    return root * root;
}

bool stock_scene_light() {
    return (material.lights.w & stock_scene_light_bit) != 0u;
}

// Shaded outdoor radiance passes through the stock outdoor tone curve. The packed
// colors already include the evaluated exposure.
vec3 scene_output(vec3 radiance) {
    return stock_scene_light() ? apply_scene_tone(radiance, 0.0, 1.0) : radiance;
}

vec3 scene_display(vec3 radiance) {
    return linear_to_display(max(scene_output(radiance), vec3(0.0)));
}

// Lit particles divide the legacy irradiance by pi. The stock model packs that factor already.
float particle_light_scale() {
    return stock_scene_light() ? 1.0 : 0.318309886;
}

vec3 world_irradiance(vec3 normal) {
    vec3 direction = unpack_light_vector(material.lights.w) - 1.0;
    vec3 sun = unpack_light_color(material.lights.x);
    vec3 sky = unpack_light_color(material.lights.y);
    vec3 ground = unpack_light_color(material.lights.z);
    // The legacy model approximates the missing indirect light with a fixed bounce.
    float bounce = stock_scene_light() ? 0.0 : 0.2;
    return mix(ground, sky, clamp(0.5 + 0.5 * normal.y, 0.0, 1.0)) +
           sun * (bounce + max(dot(normal, direction), 0.0));
}

// Stock effect programs floor the sun incidence with the emitter's lighting block
// (c13[0].y, authored per emitter). The legacy model keeps no floor.
vec3 effect_irradiance(vec3 normal, float incidence_floor) {
    if (!stock_scene_light()) return world_irradiance(normal);
    vec3 direction = unpack_light_vector(material.lights.w) - 1.0;
    vec3 sun = unpack_light_color(material.lights.x);
    vec3 sky = unpack_light_color(material.lights.y);
    vec3 ground = unpack_light_color(material.lights.z);
    return mix(ground, sky, clamp(0.5 + 0.5 * normal.y, 0.0, 1.0)) + sun * max(dot(normal, direction), incidence_floor);
}

// Water materials keep the legacy light (fixed 0.1 exposure, no hemisphere) until
// their own stock comparison. Under the stock model the sun is packed divided by pi.
vec3 legacy_light_color(uint packed, bool sun) {
    vec3 color = unpack_light_color(packed);
    if (!stock_scene_light()) return color;
    return sun ? color * 0.314159265 : vec3(0.0);
}

vec3 legacy_world_irradiance(vec3 normal) {
    if (!stock_scene_light()) return world_irradiance(normal);
    vec3 direction = unpack_light_vector(material.lights.w) - 1.0;
    return legacy_light_color(material.lights.x, true) * (0.2 + max(dot(normal, direction), 0.0));
}

vec3 light_surface(vec3 display, vec3 world) {
    if (material.lights.w == 0u) return display;
    vec3 normal = cross(dFdy(world), dFdx(world));
    normal *= inversesqrt(max(dot(normal, normal), 1e-20));
    return scene_display(display_to_linear(display) * world_irradiance(normal));
}

vec3 light_ground(vec3 linear) {
    if (material.lights.w == 0u) return linear;
    return scene_output(linear * world_irradiance(vec3(0.0, 1.0, 0.0)));
}

#endif
