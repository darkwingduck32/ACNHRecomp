#ifndef NATIVE_SCENE_TONE_GLSL
#define NATIVE_SCENE_TONE_GLSL

// The stock outdoor curve for resolved scene radiance without a color LUT.
vec3 apply_scene_tone(vec3 radiance, float log_exposure, float saturation) {
    vec3 exposed = radiance * exp(log_exposure);
    float y = dot(exposed, vec3(0.2989119887, 0.5866109729, 0.1144779995));
    float luminance = 1.0 - exp(-y);
    float scale = abs(y) >= 1.e-5 ? luminance / y : 1.0 - 0.5 * y;
    vec3 mapped = mix(exposed * scale, 1.0 - exp(-exposed), luminance * luminance);
    float maximum = max(mapped.r, max(mapped.g, mapped.b));
    return clamp(mix(vec3(maximum), mapped, saturation), 0.0, 1.0);
}

#endif
