#ifndef NATIVE_SCENE_PARK_ATMOSPHERE_GLSL
#define NATIVE_SCENE_PARK_ATMOSPHERE_GLSL

// Stock Park surface scattering, in linear light. Depth is positive forward from the eye.
vec3 park_distance_scattering(vec3 light_rgb, float view_light, float depth, vec4 color_and_rayleigh,
                             vec4 range_start_mie_strength, vec2 mie_coefficients, vec2 luminance_weights) {
    float range = range_start_mie_strength.x;
    float distance_in_range = depth - range_start_mie_strength.y;
    if (range <= 0.0 || distance_in_range <= 0.0 || range_start_mie_strength.w == 0.0)
        return vec3(0.0);

    float view_squared = view_light * view_light;
    float phase = 0.75 * (view_squared + 1.0);
    float forward_phase = (view_squared * mie_coefficients.y + 0.05038761) /
                          pow(abs(fma(view_light, mie_coefficients.x, 1.90249991)), 1.5);
    float fog = min(distance_in_range, range) / range;
    vec3 scattering = color_and_rayleigh.rgb * light_rgb * range_start_mie_strength.w *
                      (color_and_rayleigh.w * phase + range_start_mie_strength.z * forward_phase) * fog;
    float luminance = fma(scattering.z, luminance_weights.y,
                          fma(scattering.y, luminance_weights.x, scattering.x * 0.298912));
    return scattering * clamp(luminance * range, 0.0, 1.0);
}

#endif
