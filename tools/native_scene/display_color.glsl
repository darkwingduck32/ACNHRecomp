#ifndef NATIVE_SCENE_DISPLAY_COLOR_GLSL
#define NATIVE_SCENE_DISPLAY_COLOR_GLSL

const float srgb_linear_slope = 12.92;
const float srgb_power_scale = 1.055;
const float srgb_power_offset = 0.055;
const float srgb_gamma = 2.4;

vec3 display_to_linear(vec3 display_rgb) {
    vec3 nonnegative_rgb = max(display_rgb, vec3(0.0));
    vec3 linear_segment = nonnegative_rgb / srgb_linear_slope;
    vec3 power_segment = pow((nonnegative_rgb + srgb_power_offset) / srgb_power_scale, vec3(srgb_gamma));
    return mix(power_segment, linear_segment, lessThanEqual(nonnegative_rgb, vec3(0.04045)));
}

vec3 linear_to_display(vec3 linear_rgb) {
    vec3 linear_segment = srgb_linear_slope * linear_rgb;
    // Negative inputs use the linear segment. Keep the power function in its domain.
    vec3 power_segment = srgb_power_scale * pow(max(linear_rgb, vec3(0.0)), vec3(1.0 / srgb_gamma))
                       - srgb_power_offset;
    return mix(power_segment, linear_segment, lessThanEqual(linear_rgb, vec3(0.0031308)));
}

#endif
