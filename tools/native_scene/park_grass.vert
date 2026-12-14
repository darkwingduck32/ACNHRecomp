#version 450
#extension GL_GOOGLE_include_directive : require

#define NATIVE_SCENE_STANDALONE_DRUM 1
#include "scene_vertex.glsl"
#include "park_grass_material.glsl"
#include "terrain_material/grass_lookup.glsl"

layout(location = 9) in vec3 local_normal;

layout(location = 0) out vec4 grass_uv;
layout(location = 1) out vec3 world_position;
layout(location = 2) out vec3 world_normal;
layout(location = 5) out vec3 to_eye;

invariant gl_Position;

void main() {
    vec3 original = vertex_world_position(vec4(position, 1.0));
    vec3 normal = vertex_world_position(vec4(local_normal, 0.0));

    // This authored indoor program projects before Drum, with FieldWave disabled.
    grass_uv = grass_material_uvs(original, scene.grass_projection[0], scene.grass_projection[1],
        vec4(material.uv0.x, 0.0, 0.0, material.uv0.y),
        vec4(material.uv1.x, 0.0, 0.0, material.uv1.y), vec4(material.uv0.zw, material.uv1.zw));
    float angle = radians((original.z + camera.drum.y) * camera.drum.x) / 160.0;
    float c = cos(angle), s = sin(angle);
    world_normal = normalize(vec3(normal.x,
        mix(normal.yz, vec2(fma(c, normal.y, -s * normal.z), fma(s, normal.y, c * normal.z)), camera.drum.z)));
    world_position = original;
    world_position.z += camera.drum.y * camera.drum.z;
    vec3 bent = bend_world(original, camera.drum);
    to_eye = scene.eye.xyz - scene.eye.w * bent;
    gl_Position = transform_clip_position(camera.camera_rows, bent);
}
