#ifndef NATIVE_SCENE_ROOM_PROBE_FINISH_MATERIAL_GLSL
#define NATIVE_SCENE_ROOM_PROBE_FINISH_MATERIAL_GLSL

layout(set = 0, binding = 6, std140) uniform RoomProbeFinishMaterial {
    vec4 base_transform;
    vec4 ao_transform;
    vec4 base_ao_translation;
    vec4 gradation_transform;
    vec4 gradation_translation_height_scale;
    vec4 floor_tint_ao_bias;
    vec4 floor_base_f0;
    vec4 surface_controls; // Roughness scale and probe albedo brightness.
} authored;

vec2 room_probe_uv(vec2 uv, vec4 transform, vec2 translation) {
    return mat2(transform.xy, transform.zw) * uv + translation;
}

#endif
