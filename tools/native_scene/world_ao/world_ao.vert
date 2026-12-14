#version 450
#extension GL_GOOGLE_include_directive : require
#include "ao_inputs.glsl"

layout(location = 0) in vec3 position;
layout(location = 1) in vec4 model_x;
layout(location = 2) in vec4 model_y;
layout(location = 3) in vec4 model_z;
layout(location = 0) out float surface_height;
#ifdef NX_WORLD_AO_SPLICE
layout(push_constant, std430, row_major) uniform WorldAoCamera {
    mat4x3 view;
    mat4 projection;
} ao;
layout(location = 4) in vec4 field_wave;
layout(location = 5) in vec3 drum_height;
layout(location = 1) flat out float height_datum;
#endif

void main() {
    vec4 model_position = vec4(position, 1.0);
    vec3 world = vec3(dot(model_x, model_position), dot(model_y, model_position), dot(model_z, model_position));
#ifdef NX_WORLD_AO_SPLICE
    vec3 shifted = ao_world_position(world, field_wave, drum_height.xy);
    height_datum = drum_height.z;
#else
    vec3 shifted = ao_world_position(world, ao.wave, ao.drum_offset_and_weight);
#endif
    vec3 view = ao.view * vec4(shifted, 1.0);
    vec4 clip = ao.projection * vec4(view, 1.0);
    gl_Position = vec4(clip.x, -clip.y, 0.5 * (clip.z + clip.w), clip.w);
    surface_height = world.y;
}
