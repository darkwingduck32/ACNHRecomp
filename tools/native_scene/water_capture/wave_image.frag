#version 450
#extension GL_GOOGLE_include_directive : require

#include "wave_math.glsl"

layout(set = 0, binding = 0) uniform sampler2D source_field;
layout(set = 0, binding = 1) uniform sampler2D injection;
layout(location = 0) out vec2 result;

layout(push_constant) uniform WaveParameters {
    vec4 first_row;
    vec4 second_row;
    uint phase;
} params;

float red_at(ivec2 cell) {
    return texelFetch(source_field, cell & 255, 0).r;
}

void main() {
    ivec2 cell = ivec2(gl_FragCoord.xy);
    vec4 edges = vec4(red_at(cell - ivec2(1, 0)), red_at(cell + ivec2(1, 0)),
                      red_at(cell - ivec2(0, 1)), red_at(cell + ivec2(0, 1)));
    vec2 value;
    if (params.phase == 0u) {
        vec3 weights = vec3(params.first_row.zw, params.second_row.x);
        vec2 history = texelFetch(source_field, cell, 0).rg;
        value = wave_height(history, texelFetch(injection, cell, 0).r, edges, weights);
    } else {
        value = wave_normal(edges, params.second_row.y, params.second_row.zw);
    }
    result = unpackHalf2x16(packed_half_toward_zero(value));
}
