#version 450
#extension GL_GOOGLE_include_directive : require
#include "outdoor_lighting.glsl"

layout(set = 0, binding = 0) uniform sampler2D edge_mask;
#ifdef NATIVE_SCENE_STOCK_SEABED
// The Park scene's probe atlas (park_surface_scene set, binding 0).
layout(set = 1, binding = 0) uniform sampler2D seabed_probe;
layout(set = 2, binding = 0) uniform sampler2D island_mask;
#endif
layout(location = 0) flat in vec4 instance_color;
layout(location = 1) in vec2 uv;
layout(location = 3) in vec3 light_position;
// The seabed itself carries one. Submerged shoreline rock carries 2 plus one minus its stock vertex alpha.
layout(location = 4) in float vertex_coverage;
layout(location = 0) out vec4 color;

void main() {
    if (!gl_FrontFacing)
        discard;

    // Stock 2905ec1beeded0ed colors the texture's alpha mask with the atmosphere
    // sampled by the seabed pass. Its dark borders retain const_color2.
    const vec3 tint = vec3(0.3, 0.19, 0.124);
    const vec3 scattering = vec3(0.0, 0.0155248, 0.0203023);
    const vec3 edge = vec3(0.15, 0.1, 0.15);
#ifdef NATIVE_SCENE_STOCK_SEABED
    // Stock reads the probe atlas's upper row at LOD 4 and UV (-0.25, 0).
    vec3 atmosphere = textureLod(seabed_probe, vec2(-0.2499892413616180419921875, 0.0), 4.0).rgb;
#else
    // Under the stock light the packed sky is the probe's upper row times 0.952381 * 0.96 and the
    // material probe gain, so dividing restores the atmosphere the original seabed samples.
    vec3 atmosphere = material.lights.w == 0u ? vec3(0.07, 0.12, 0.18)
                    : stock_scene_light() ? unpack_light_color(material.lights.y) / 0.914285714
                                          : legacy_light_color(material.lights.y, false);
#endif
    // mSeabedSand_AlbGry is BC4 with an all-red swizzle, so the stock w lane is the gray value. Stock
    // vertex 24c87778151b348e projects it over the island from unbent world X and Z with Common rows 83
    // and 84 (1/1440 and 1/1280, captured outdoor values); the mesh UVs repeat it per tile.
    bool rock = vertex_coverage > 1.5;
    vec4 surface_texel = texture(edge_mask, uv);
#ifdef NATIVE_SCENE_STOCK_SEABED
    // Rock binds its albedo in set 0; its stock program (668f14369a81bea2) samples the island mask
    // with the same projection, bound here for both rock and seabed.
    float mask = texture(island_mask, light_position.xz * vec2(0.000694444, 0.00078125)).a;
#else
    float mask = rock ? 1.0 : texture(edge_mask, light_position.xz * vec2(0.000694444, 0.00078125)).a;
#endif
    vec3 bed = clamp(atmosphere * tint + scattering, 0.0, 1.0) * mix(edge, vec3(1.0), mask);
    // Park shoreline rock (668f14369a81bea2 and siblings) fades from its lit surface to this color by alpha squared.
    float above = rock ? 1.0 - clamp(vertex_coverage - 2.0, 0.0, 1.0) : 0.0;
    above *= above;
    vec3 shown = scene_display(bed);
    if (above > 0.0) shown = mix(shown, light_surface(surface_texel.rgb * instance_color.rgb, light_position), above);
    color = vec4(shown, 1.0);
}
