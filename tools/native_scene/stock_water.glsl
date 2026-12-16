#ifndef NATIVE_SCENE_STOCK_WATER_GLSL
#define NATIVE_SCENE_STOCK_WATER_GLSL

// Lighting of the original Park_UBER water programs (open sea fa26b7e08e326558, river
// mouth 613329b58bbd1870 and inland river 587e1cd12261624a). The material rows are the
// authored const_color0..4 and const_float0..7 (Material[13..19]), roughness and Fresnel
// offset (Material[7].zw), and water fog depths (Material[22].zw, [23].x). The scene rows
// come from the Park surface scene: light, probe gain and saturation, drum, edge light,
// distance scattering and the outdoor tone curve.

#include "display_color.glsl"
#include "scene_tone.glsl"
#include "park_atmosphere.glsl"
#include "park_surface_probe.glsl"

layout(set = 3, binding = 0) uniform sampler2D stock_probe_atlas;
layout(set = 3, binding = 1, std140) uniform StockWaterScene {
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
} stock_scene;

struct StockWaterMaterial {
    vec4 color0;      // Material[13]: probe scatter tint
    vec4 color1;      // Material[14]: grazing scatter tint
    vec4 color2;      // Material[15]: deep water probe tint
    vec4 color3;      // Material[16]: deep water offset
    vec4 color4;      // Material[17]: transmission
    vec4 floats0;     // Material[18]: grazing offset, scatter exponent, unused, grazing scale
    vec4 floats1;     // Material[19]: scatter scale
    vec4 surface;     // roughness, Fresnel F0, fog start depth, fog limit depth
    vec4 fog;         // fog limit alpha, available, model (0 open sea, 1 inland river), unused
};

// The open-sea programs saturate the probe with Common[69].x; the river uses Common[18].x like
// the other Park materials. Common[69] is not streamed; this is its captured outdoor value.
const float stock_sea_probe_saturation = 0.71875;

bool stock_water_river(StockWaterMaterial water) { return water.fog.z > 0.5; }

// The stock programs combine linear radiance before the outdoor tone curve. The native
// opaque color is already toned, so restore approximate radiance for transmission.
vec3 stock_water_untone(vec3 display) {
    if (stock_scene.tone.z == 0.0)
        return display_to_linear(display);
    // apply_scene_tone scales the exposed color by its luminance curve (1 - exp(-y)) / y, and only blends to
    // per-channel 1 - exp(-x) by luminance squared. Inverting through luminance keeps saturated colors from
    // overshooting, which a per-channel inverse does: it turned submerged lilac hair blue.
    vec3 toned = clamp(display_to_linear(display), 0.0, 0.999);
    float toned_luma = min(dot(toned, vec3(0.2989119887, 0.5866109729, 0.1144779995)), 0.999);
    vec3 exposed = toned_luma > 1.0e-5 ? toned * (-log(1.0 - toned_luma) / toned_luma) : toned;
    return exposed * exp(-stock_scene.tone.x);
}

// Screen offset in the original 1280x720 target units, scaled by the surface normal.
// The open sea scales the offset by Common[31].w and the river by Common[30].w; neither lane is
// streamed, so these are their captured outdoor values.
vec2 stock_water_refraction_offset(StockWaterMaterial water, vec3 normal, float thickness, float drum_angle) {
    float depth = min(thickness, 20.0) * (stock_water_river(water) ? 7.0 : 1.0);
    float rotated_z = mix(normal.z, fma(normal.y, -sin(drum_angle), normal.z * cos(drum_angle)), stock_scene.drum_feature.z);
    return vec2(normal.x * depth, -rotated_z * (16.0 / 9.0) * depth) / vec2(1280.0, 720.0);
}

float stock_water_drum_angle(float unshifted_z) {
    return radians((unshifted_z + stock_scene.drum_feature.y) * stock_scene.drum_feature.x / 160.0);
}

// Water body: transmitted scene color tinted by const_color4, fading to the probe-lit
// deep color with the squared depth fog.
vec3 stock_water_body(StockWaterMaterial water, vec3 normal, vec3 transmitted, float thickness) {
    float span = max(water.surface.w - water.surface.z, 1e-4);
    float fog = clamp((thickness - water.surface.z) / span, 0.0, 1.0) * water.fog.x;
    // The open sea tints the probe; the river fades to its authored day color (night is const_color3).
    vec3 deep = stock_water_river(water) ? water.color2.rgb
              : clamp(fma(park_sample_diffuse_probe(stock_probe_atlas, normal), water.color2.rgb, water.color3.rgb), 0.0, 1.0);
    return mix(transmitted * water.color4.rgb, deep, fog * fog);
}

// Water surface: probe-derived scatter lit by diffuse probe and sun, sun GGX, and the
// Fresnel-weighted probe reflection with the evaluated edge light.
#ifdef NATIVE_SCENE_MATERIAL_SHADOWS
#include "directional_shadow.glsl"
// The Park surface set's material shadow map and receiver rows (bindings 4 and 5).
layout(set = 3, binding = 4) uniform sampler2DShadow stock_light_depth;
layout(set = 3, binding = 5, std140) uniform StockWaterShadow {
    vec4 light_camera[4];
    vec4 parameters;  // Strength and receiver depth bias.
    vec4 overhead_camera[4];
    vec4 overhead_parameters;  // Enabled and receiver depth bias.
} stock_shadow;
// Straight-down depth of objects hanging over the sea (stock tcb_1E).
layout(set = 3, binding = 6) uniform sampler2DShadow stock_overhead_depth;

// Stock _595: clamp((1 + c7[32].x - covered) * c7[32].y) with c7[32] = (0, 7.5); 0 under the airport deck.
float stock_water_open_sky(vec3 view_world) {
    if (stock_shadow.overhead_parameters.x <= 0.0) return 1.0;
    float covered = directional_shadow_occlusion(stock_overhead_depth, view_world, stock_shadow.overhead_camera,
                                                 stock_shadow.overhead_parameters.y);
    return park_saturate((1.0 - covered) * 7.5);
}

// Stock _513: shadowed fraction times Common[17].w, the receiver strength.
float stock_water_shadow(vec3 view_world) {
    if (stock_shadow.parameters.x <= 0.0) return 0.0;
    return park_saturate(stock_shadow.parameters.x) *
           directional_shadow_occlusion(stock_light_depth, view_world, stock_shadow.light_camera, stock_shadow.parameters.y);
}
#else
float stock_water_shadow(vec3 view_world) { return 0.0; }
float stock_water_open_sky(vec3 view_world) { return 1.0; }
#endif
// Set per fragment by the open sea; it scales the whole surface term (stock _587).
float stock_water_overhead_open = 1.0;

vec3 stock_water_surface(StockWaterMaterial water, vec3 normal, vec3 to_viewer, float unshifted_z,
                         float shadow) {
    const float inverse_pi = 0.3183098733;
    float ndotv = park_saturate(dot(normal, to_viewer));
    float grazing = 1.0 - ndotv;
    vec3 to_light = -stock_scene.light_travel.xyz;
    float ndotl = park_saturate(dot(normal, to_light));
    vec3 halfway = normalize(to_viewer + to_light);
    float f0 = water.surface.y;
    float fresnel_power = pow(1.0 - park_saturate(dot(halfway, to_light)), 5.0);
    float fresnel = park_saturate(fresnel_power + f0 * (1.0 - fresnel_power));
    vec3 direct = stock_scene.light_rgb.rgb * (1.0 - shadow);

    vec3 probe = park_sample_diffuse_probe(stock_probe_atlas, normal);
    bool river = stock_water_river(water);
    float gain = stock_scene.probe_controls.x;
    float saturation = river ? stock_scene.probe_controls.z : stock_sea_probe_saturation;
    vec3 ambient = mix(vec3(dot(probe, park_archive_luma)), probe, saturation) * gain;
    vec3 hemisphere = mix(stock_scene.hemisphere_bottom.rgb, stock_scene.hemisphere_top.rgb, fma(normal.y, 0.5, 0.5));
    vec3 irradiance = ambient * (3.1415927 - f0 * 3.1415927) * 0.952381 + hemisphere * (1.0 - f0) +
                      direct * ndotl * (1.0 - fresnel);
    vec3 albedo;
    if (river) {
        // The river blends const_color1, a probe-tinted const_color0 and the probe by grazing angle.
        float blend = park_saturate(fma(pow(grazing, water.floats1.x), water.floats0.y, water.floats0.x));
        vec3 tinted = clamp(mix(water.color0.rgb, probe, water.floats0.z), 0.0, 1.0);
        vec3 near = mix(water.color1.rgb, tinted, park_saturate(2.0 * blend));
        vec3 far = mix(tinted, probe, park_saturate(2.0 * blend - 1.0));
        albedo = mix(near, far, blend);
    } else {
        float edge = park_saturate((grazing + water.floats0.x) * water.floats0.w);
        float scatter = park_saturate(pow(grazing, water.floats0.y) * water.floats1.x);
        albedo = probe * edge * water.color1.rgb + clamp(probe * water.color0.rgb * scatter, 0.0, 1.0);
    }
    vec3 diffuse = albedo * irradiance * inverse_pi;
    vec3 edge_light = park_probe_edge_radiance(normal, to_viewer, ndotv, stock_scene.edge_direction.xyz,
        stock_scene.edge_view_axis.xyz, stock_scene.edge_curve, stock_scene.surface_controls.z,
        stock_scene.edge_color.rgb);
    if (river)
        return diffuse + edge_light;

    float roughness = fma(water.surface.x, 0.9, 0.1);
    float alpha = roughness * roughness;
    float alpha2 = alpha * alpha;
    float k = alpha * 0.5;
    float view_visibility = 1.0 / (k + ndotv * (1.0 - k));
    float ndoth = park_saturate(dot(normal, halfway));
    float ndoth2 = ndoth * ndoth;
    float denominator = fma(ndoth2, alpha2, -ndoth2) + 1.0;
    float distribution = alpha2 / (denominator * denominator);
    float specular = ndotl * distribution * view_visibility * 0.25 / (k + ndotl * (1.0 - k));
    vec3 sun = direct * (specular * fresnel * inverse_pi);

    vec3 reflection = park_reflected_probe_direction(normal, to_viewer, unshifted_z, stock_scene.drum_feature.xyz);
    vec3 probe_specular = park_sample_specular_probe(stock_probe_atlas, reflection, 3.0 * roughness);
    vec3 environment = mix(vec3(dot(probe_specular, park_archive_luma)), probe_specular, saturation) * gain;
    float environment_fresnel = pow(grazing, 5.0);
    float environment_weight = ndotv * view_visibility * view_visibility *
                               park_saturate(environment_fresnel + f0 * (1.0 - environment_fresnel));
    // Shadow dims the reflection by 0.7 (0.5 + 0.75 |n.l|) of its strength (_541; Common[55].x is 0).
    float reflection_shadow = shadow * 0.7 * fma(abs(dot(normal, to_light)), 0.75, 0.5);
    vec3 reflected = ndotv * environment * environment_weight * (1.0 - reflection_shadow) + edge_light;
    // Stock _587 sums the diffuse (_135 * _517 * _2822), sun and reflection before _595 scales it, so water
    // beneath an overhead object loses its whole surface term, not only the specular.
    return (diffuse + sun + reflected) * stock_water_overhead_open;
}

vec3 stock_water_finish(vec3 radiance, vec3 world_position, vec3 to_viewer) {
    float view_depth = 1.0 / gl_FragCoord.w;
    radiance += park_distance_scattering(stock_scene.light_rgb.rgb, dot(-to_viewer, -stock_scene.light_travel.xyz),
        view_depth, stock_scene.scatter_color, stock_scene.scatter_range, vec2(-1.89999997616, 0.05038760975),
        vec2(0.5866109729, 0.1144779995));
    if (stock_scene.tone.z != 0.0)
        radiance = apply_scene_tone(radiance, stock_scene.tone.x, stock_scene.tone.y);
    return radiance;
}

#endif
