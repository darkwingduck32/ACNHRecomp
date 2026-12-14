#version 450
#extension GL_GOOGLE_include_directive : require
#include "vertex_skinning.glsl"

layout(location = 4) in vec4 color;
layout(location = 5) in vec3 texcoord_coverage;
layout(location = 9) in vec3 vertex_normal;
layout(location = 10) in vec4 vertex_tangent;

layout(location = 0) flat out vec4 instance_color;
layout(location = 1) out vec2 uv;
layout(location = 3) out vec3 light_position;
layout(location = 4) out vec3 normal;
layout(location = 5) out vec3 tangent;
layout(location = 6) out vec3 bitangent;
layout(location = 7) out float vertex_coverage;

#ifdef NATIVE_SCENE_FOUNTAIN_JET
#include "fountain_jet.glsl"
layout(set = 0, binding = 0) uniform sampler2D fountain_atlas;
#endif

vec3 surface_direction(vec3 local_direction) {
#ifdef NATIVE_SCENE_SKINNING
    local_direction = skin_position(vec4(local_direction, 0.0));
#endif
    return vertex_world_position(vec4(local_direction, 0.0));
}

vec3 bend_direction(vec3 direction, float c, float s) {
    vec2 rotated = vec2(c * direction.y - s * direction.z, s * direction.y + c * direction.z);
    return normalize(vec3(direction.x, mix(direction.yz, rotated, camera.drum.z)));
}

void main() {
    vec4 local = local_vertex_position();
#ifdef NATIVE_SCENE_FOUNTAIN_JET
    float normal_displacement;
    vec2 extent = vec2(textureSize(fountain_atlas, 0));
    if (extent.x == 388.0) {
        vec2 uv = (texcoord_coverage.xy - 0.5) * vec2(6.0, 1.0) + 0.5 + color.z * vec2(-0.04, 0.05);
        float mask = textureLod(fountain_atlas, (vec2(1.0, 131.0) + fract(uv) * 128.0) / extent, 0.0).r;
        normal_displacement = (2.0 * mask - 1.0) * 0.26;
    } else {
        float mask = fountain_water_mask(fountain_atlas, texcoord_coverage.xy, color.xy);
        normal_displacement = mask * (extent.x < 518.0 ? 0.045 : 0.36971);
    }
    local.xyz += vertex_normal * normal_displacement;
#endif
    vec3 world_position = vertex_world_position(local);
    vec3 waved_position = wave_world(world_position, camera.wave);
    light_position = bend_world(waved_position, camera.drum);
    gl_Position = transform_clip_position(camera.camera_rows, light_position);
    instance_color = color;
    uv = texcoord_coverage.xy;
    vertex_coverage = texcoord_coverage.z;

    // The stock vertex rotates the basis by the Drum angle at the posed position.
    float angle = radians((waved_position.z + camera.drum.y) * camera.drum.x) / 160.0;
    float c = cos(angle);
    float s = sin(angle);
    normal = bend_direction(surface_direction(vertex_normal), c, s);
    tangent = bend_direction(surface_direction(vertex_tangent.xyz), c, s);
    bitangent = cross(normal, tangent) * vertex_tangent.w;
}
