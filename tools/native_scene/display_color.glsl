#ifndef NATIVE_SCENE_DISPLAY_COLOR_GLSL
#define NATIVE_SCENE_DISPLAY_COLOR_GLSL

vec3 display_to_linear(vec3 display) {
    display = max(display, vec3(0.0));
    return mix(pow((display + 0.055) / 1.055, vec3(2.4)), display / 12.92,
               lessThanEqual(display, vec3(0.04045)));
}

vec3 linear_to_display(vec3 linear) {
    return mix(1.055 * pow(linear, vec3(1.0 / 2.4)) - 0.055, 12.92 * linear,
               lessThanEqual(linear, vec3(0.0031308)));
}

#endif
