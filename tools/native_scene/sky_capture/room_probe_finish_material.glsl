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
#ifdef NATIVE_HOME_PROBE_SHELL
    vec4 shell_controls; // Profile, glass alpha exponent, grazing gain, grazing exponent.
    vec4 environment_controls; // Three backdrop blend weights and linear emission strength.
    vec4 shell_skin[27]; // Three affine rows for each of nine authored curtain bindings.
#endif
} authored;

#ifdef NATIVE_HOME_PROBE_SHELL
const int home_ceiling = 0;
const int home_entrance_ceiling = 1;
const int home_landing = 2;
const int home_window_glass = 4;
const int home_curtain = 5;
const int home_stairs = 6;
const int home_environment = 7;
#endif

vec2 room_probe_uv(vec2 uv, vec4 transform, vec2 translation) {
    return mat2(transform.xy, transform.zw) * uv + translation;
}

#endif
