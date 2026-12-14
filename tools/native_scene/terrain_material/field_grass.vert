#version 450
#extension GL_GOOGLE_include_directive : require

#include "../drum.glsl"
#define FIELD_GRASS_SET 0
#include "field_grass_deformation.glsl"

layout(location = 0) in vec3 position;
layout(location = 1) in vec4 model_row_x;
layout(location = 2) in vec4 model_row_y;
layout(location = 3) in vec4 model_row_z;
#ifndef NATIVE_SCENE_SHADOW
layout(location = 4) in vec4 color;
layout(location = 0) flat out vec4 instance_color;
layout(location = 3) out vec3 light_position;
#endif
layout(location = 5) in vec2 retract_and_pin;

layout(push_constant) uniform Camera {
    vec4 rows[4];
    vec4 wave, drum;
} camera;

void main() {
    const vec3 world = field_grass_world(position, model_row_x, model_row_y, model_row_z,
                                        retract_and_pin, camera.wave, camera.drum);
    const vec4 point = vec4(bend_world(world, camera.drum), 1.0);
    gl_Position = vec4(dot(camera.rows[0], point), dot(camera.rows[1], point),
                       dot(camera.rows[2], point), dot(camera.rows[3], point));
#ifndef NATIVE_SCENE_SHADOW
    instance_color = color;
    light_position = world;
#endif
}
