#version 450
#extension GL_GOOGLE_include_directive : require
#include "outdoor_lighting.glsl"

layout(set = 0, binding = 0) uniform sampler2D edge_mask;
layout(location = 0) flat in vec4 instance_color;
layout(location = 1) in vec2 uv;
layout(location = 3) in vec3 light_position;
// One minus the submerged shoreline rock's stock vertex alpha. The seabed itself carries one.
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
    // Under the stock light the packed sky is the probe's upper row times 0.952381 * 0.96 and the
    // material probe gain, so dividing restores the atmosphere the original seabed samples.
    vec3 atmosphere = material.lights.w == 0u ? vec3(0.07, 0.12, 0.18)
                    : stock_scene_light() ? unpack_light_color(material.lights.y) / 0.914285714
                                          : legacy_light_color(material.lights.y, false);
    vec4 texel = texture(edge_mask, uv);
    vec3 bed = clamp(atmosphere * tint + scattering, 0.0, 1.0) * mix(edge, vec3(1.0), texel.a);
    // Park shoreline rock (668f14369a81bea2 and siblings) fades from its lit surface to this color by alpha squared.
    float above = 1.0 - clamp(vertex_coverage, 0.0, 1.0);
    above *= above;
    vec3 shown = scene_display(bed);
    if (above > 0.0) shown = mix(shown, light_surface(texel.rgb * instance_color.rgb, light_position), above);
    color = vec4(shown, 1.0);
}
