#ifndef NATIVE_SCENE_FOUNTAIN_JET_GLSL
#define NATIVE_SCENE_FOUNTAIN_JET_GLSL

// Each original texture is bordered with one repeated texel for linear filtering.
vec4 fountain_atlas_sample(sampler2D atlas, vec2 uv, float left, float size) {
    return textureLod(atlas, (vec2(left + 1.0, 1.0) + fract(uv) * size) / vec2(textureSize(atlas, 0)), 0.0);
}

float fountain_detail_size(sampler2D atlas) {
    return float(textureSize(atlas, 0).x - 262);
}

float fountain_water_mask(sampler2D atlas, vec2 uv, vec2 phases) {
    float detail_size = fountain_detail_size(atlas);
    bool sheet = detail_size < 256.0;
    vec2 primary_uv = (uv - 0.5) * (sheet ? vec2(2.0, 1.43) : vec2(3.0, 0.75)) + 0.5;
    vec2 detail_uv = (uv - 0.5) * (sheet ? vec2(11.0, 1.59) : vec2(2.0, 0.8)) + 0.5;
    float pattern = fountain_atlas_sample(atlas, primary_uv + vec2(0.0, phases.x), 0.0, 128.0).a;
    float detail = fountain_atlas_sample(atlas, detail_uv + vec2(0.0, phases.y), 130.0, detail_size).a;
    return pattern * detail;
}

#endif
