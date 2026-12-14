#version 450
#extension GL_GOOGLE_include_directive : require
#include "drum.glsl"
#include "terrain_material/grass_frame.glsl"
#include "terrain_material/grass_lookup.glsl"
#include "terrain_material/terrain_transform.glsl"

layout(location = 0) in vec3 position;
layout(location = 1) in vec4 model_row_0;
layout(location = 2) in vec4 model_row_1;
layout(location = 3) in vec4 model_row_2;
layout(location = 0) out vec4 uv;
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
    vec3 world = transform_affine_position(model_row_0, model_row_1, model_row_2,
                                            vec4(position, 1.0));
    vec3 waved = wave_world(world, camera.wave);
    uv = grass_material_uvs(waved, grass.project_u, grass.project_v,
                            vec4(grass.uv0.x, 0.0, 0.0, grass.uv0.y),
                            vec4(grass.uv1.x, 0.0, 0.0, grass.uv1.y),
                            vec4(grass.uv0.zw, grass.uv1.zw));
    vec3 bent = bend_world(waved, camera.drum);
#ifdef NATIVE_GRASS_EDGE
    // Base_0's authored normal is +Y and the stock tangent is +X.
    vec3 n = vec3(model_row_0.y, model_row_1.y, model_row_2.y);
    float angle = radians((waved.z + camera.drum.y) * camera.drum.x) / 160.0;
    float sine = sin(angle);
    float cosine = cos(angle);
    n.yz = mix(n.yz, vec2(n.y * cosine - n.z * sine, n.y * sine + n.z * cosine), camera.drum.z);
    normal_after_drum = normalize(n);
    to_eye = grass.eye_and_edge.xyz - bent;
#endif
    gl_Position = transform_clip_position(camera.camera_rows, bent);
}
