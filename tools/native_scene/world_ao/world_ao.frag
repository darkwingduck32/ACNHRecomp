#version 450
#extension GL_GOOGLE_include_directive : require
#include "ao_inputs.glsl"

layout(location = 0) in float surface_height;
layout(location = 0) out vec4 height_map;
#ifdef NX_WORLD_AO_SPLICE
layout(location = 1) flat in float height_datum;
#else
#define height_datum ao.height_datum
#endif

void main() {
    height_map = vec4((surface_height - height_datum) - 0.1, 0.0, 0.0, 1.0);
}
