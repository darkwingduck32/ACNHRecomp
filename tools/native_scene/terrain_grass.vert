#version 450
#extension GL_GOOGLE_include_directive : require
#include "drum.glsl"
#include "terrain_material/grass_frame.glsl"
#include "terrain_material/grass_lookup.glsl"
#ifdef NATIVE_SCENE_FIELD_GRASS
#define FIELD_GRASS_SET 4
#include "terrain_material/field_grass_deformation.glsl"
layout(location = 5) in vec2 retract_and_pin;
#endif

layout(location = 0) in vec3 position;
layout(location = 1) in vec4 model_row_0;
layout(location = 2) in vec4 model_row_1;
layout(location = 3) in vec4 model_row_2;
layout(location = 0) out vec4 uv;
#ifdef NATIVE_SCENE_MATERIAL_SHADOWS
layout(location = 3) out vec3 grass_shadow_position;
#endif
#ifdef NATIVE_GRASS_EDGE
layout(location = 1) out vec3 normal_after_drum;
layout(location = 2) out vec3 to_eye;
#endif

layout(push_constant) uniform Camera {
    vec4 camera_rows[4];
    vec4 wave;
    vec4 drum;
} camera;

void main() {
#ifdef NATIVE_SCENE_FIELD_GRASS
    vec3 waved = field_grass_world(position, model_row_0, model_row_1, model_row_2,
                                   retract_and_pin, camera.wave, camera.drum);
#else
    vec4 local_position = vec4(position, 1.0);
    vec3 world = vec3(dot(model_row_0, local_position), dot(model_row_1, local_position),
                      dot(model_row_2, local_position));
    vec3 waved = wave_world(world, camera.wave);
#endif
    uv = grass_material_uvs(waved, grass.project_u, grass.project_v,
                            vec4(grass.uv0.x, 0.0, 0.0, grass.uv0.y),
                            vec4(grass.uv1.x, 0.0, 0.0, grass.uv1.y),
                            vec4(grass.uv0.zw, grass.uv1.zw));
    vec4 bent = vec4(bend_world(waved, camera.drum), 1.0);
#ifdef NATIVE_SCENE_MATERIAL_SHADOWS
    grass_shadow_position = bent.xyz;
#endif
#ifdef NATIVE_GRASS_EDGE
    // Base_0's authored normal is +Y and the stock tangent is +X.
    vec3 n = vec3(model_row_0.y, model_row_1.y, model_row_2.y);
    float angle = radians((waved.z + camera.drum.y) * camera.drum.x) / 160.0;
    float sine = sin(angle);
    float cosine = cos(angle);
    n.yz = mix(n.yz, vec2(n.y * cosine - n.z * sine, n.y * sine + n.z * cosine), camera.drum.z);
    normal_after_drum = normalize(n);
    to_eye = grass.eye_and_edge.xyz - bent.xyz;
#endif
    gl_Position = vec4(dot(camera.camera_rows[0], bent), dot(camera.camera_rows[1], bent),
                       dot(camera.camera_rows[2], bent), dot(camera.camera_rows[3], bent));
}
