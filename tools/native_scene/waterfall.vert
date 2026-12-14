#version 450
#extension GL_GOOGLE_include_directive : require

#ifndef NATIVE_SCENE_STANDALONE_DRUM
#define NATIVE_SCENE_STANDALONE_DRUM
#endif
#include "scene_vertex.glsl"

layout(location = 5) in vec2 texcoord;
layout(location = 9) in vec3 local_normal;
layout(location = 10) in vec4 local_tangent;
layout(location = 11) in vec4 vertex_color;

layout(location = 0) out vec2 surface_uv;
layout(location = 1) out vec4 surface_color;
layout(location = 2) out vec3 surface_normal;
layout(location = 3) out vec3 surface_tangent;
layout(location = 4) out vec3 surface_bitangent;
layout(location = 5) out vec3 from_eye;
#ifdef NATIVE_SCENE_RIVERBED
layout(set = 1, binding = 0, std140) uniform FieldProjection {
    vec4 project_u;
    vec4 project_v;
} field;
layout(location = 6) out vec2 field_uv;
#endif

vec3 bend_basis(vec3 local_direction, vec2 rotation) {
    vec3 direction = vertex_world_position(vec4(local_direction, 0.0));
    vec2 rotated = vec2(dot(direction.yz, vec2(rotation.x, -rotation.y)),
                        dot(direction.yz, rotation.yx));
    return normalize(vec3(direction.x, mix(direction.yz, rotated, camera.drum.z)));
}

vec3 view_delta(vec3 world) {
    // For a perspective camera the inverse projection's third column gives the eye.
    mat4 rows = mat4(camera.camera_rows[0], camera.camera_rows[1], camera.camera_rows[2], camera.camera_rows[3]);
    vec4 projective_eye = transpose(inverse(rows))[2];
    if (abs(projective_eye.w) > 1e-6)
        return world - projective_eye.xyz / projective_eye.w;
    // Orthographic projections have a viewing direction but no finite eye.
    return camera.camera_rows[2].xyz;
}

void main() {
    vec3 world = wave_world(vertex_world_position(vec4(position, 1.0)), camera.wave);
    vec3 bent = bend_world(world, camera.drum);
    gl_Position = transform_clip_position(camera.camera_rows, bent);
    float angle = radians((world.z + camera.drum.y) * camera.drum.x) / 160.0;
    vec2 rotation = vec2(cos(angle), sin(angle));
    surface_normal = bend_basis(local_normal, rotation);
    surface_tangent = bend_basis(local_tangent.xyz, rotation);
    surface_bitangent = cross(surface_normal, surface_tangent) * local_tangent.w;
    surface_uv = texcoord;
    surface_color = vertex_color;
    from_eye = view_delta(bent);
#ifdef NATIVE_SCENE_RIVERBED
    field_uv = vec2(dot(vec4(world, 1.0), field.project_u), dot(vec4(world, 1.0), field.project_v));
#endif
}
