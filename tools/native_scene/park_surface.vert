#version 450
#extension GL_GOOGLE_include_directive : require

#include "vertex_skinning.glsl"

#ifdef NATIVE_SCENE_INDOOR_SKYLIGHT
layout(location = 5) in vec2 texcoord_coverage;
layout(location = 11) in vec4 vertex_color;
layout(location = 6) out vec2 skylight_position;
layout(location = 7) out vec3 skylight_tint;
#elif defined(NATIVE_SCENE_INDOOR_LIGHT_MASK)
layout(location = 5) in vec2 texcoord_coverage;
layout(location = 11) in uint light_mask_uv;
layout(location = 6) out vec2 surface_light_mask_uv;
#elif defined(NATIVE_SCENE_PARK_VERTEX_TINT)
// 80026a8fbed1b81a takes its TEV mask from vertex red.
layout(location = 5) in vec2 texcoord_coverage;
layout(location = 11) in vec4 vertex_color;
layout(location = 10) out float vertex_tint_mask;
#else
layout(location = 5) in vec3 texcoord_coverage;
// Only the masked hair variant reads it.
layout(location = 10) out float vertex_coverage;
#define NATIVE_SCENE_PARK_COVERAGE_OUT 1
#endif
#ifdef NATIVE_SCENE_PARK_TINT
// The live TEV color the producer reads for this field structure (field_material_tint.h).
layout(location = 4) in vec4 instance_color;
layout(location = 9) flat out vec3 live_tint;
#endif
layout(location = 9) in vec3 local_normal;
layout(location = 10) in vec4 local_tangent;

layout(location = 0) out vec2 surface_uv;
layout(location = 1) out vec3 bent_world;
layout(location = 2) out float original_z;
layout(location = 3) out vec3 surface_tangent;
layout(location = 4) out vec3 surface_bitangent;
layout(location = 5) out vec3 surface_normal;
// Height before the Drum bend, for the top-down spatial occlusion.
layout(location = 8) out float original_y;

vec3 posed_direction(vec3 local_direction) {
#ifdef NATIVE_SCENE_SKINNING
    local_direction = skin_position(vec4(local_direction, 0.0));
#endif
    return vertex_world_position(vec4(local_direction, 0.0));
}

vec3 bend_direction(vec3 direction, float cosine, float sine) {
    vec2 rotated = vec2(cosine * direction.y - sine * direction.z,
                        sine * direction.y + cosine * direction.z);
    return normalize(vec3(direction.x, mix(direction.yz, rotated, camera.drum.z)));
}

void main() {
    vec3 posed = vertex_world_position(local_vertex_position());
    bent_world = deform_world(posed, camera.wave, camera.drum);
    gl_Position = transform_clip_position(camera.camera_rows, bent_world);
    original_z = posed.z;
    original_y = posed.y;
    surface_uv = texcoord_coverage.xy;
#ifdef NATIVE_SCENE_PARK_COVERAGE_OUT
    vertex_coverage = texcoord_coverage.z;
#endif
#ifdef NATIVE_SCENE_PARK_TINT
    live_tint = instance_color.rgb;
#endif
#ifdef NATIVE_SCENE_PARK_VERTEX_TINT
    vertex_tint_mask = vertex_color.r;
#endif
#ifdef NATIVE_SCENE_INDOOR_SKYLIGHT
    // The original skylight projection uses the world position before the Drum bend.
    skylight_position = vec2(posed.x, fma(camera.drum.z, camera.drum.y, posed.z));
    skylight_tint = vertex_color.rgb;
#elif defined(NATIVE_SCENE_INDOOR_LIGHT_MASK)
    surface_light_mask_uv = unpackHalf2x16(light_mask_uv);
#endif

    float angle = radians((posed.z + camera.drum.y) * camera.drum.x) / 160.0;
    surface_normal = bend_direction(posed_direction(local_normal), cos(angle), sin(angle));
    surface_tangent = bend_direction(posed_direction(local_tangent.xyz), cos(angle), sin(angle));
    surface_bitangent = cross(surface_normal, surface_tangent) * local_tangent.w;
}
