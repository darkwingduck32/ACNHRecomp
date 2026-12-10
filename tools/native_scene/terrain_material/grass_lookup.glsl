#ifndef NATIVE_GRASS_LOOKUP_GLSL
#define NATIVE_GRASS_LOOKUP_GLSL

// Call on world position after FieldWave and before the Drum deformation.
vec4 grass_material_uvs(vec3 world, vec4 u_projection, vec4 v_projection,
                        vec4 srt0, vec4 srt1, vec4 offsets) {
    float u = dot(world, u_projection.xyz) + u_projection.w;
    float v = dot(world, v_projection.xyz) + v_projection.w;
    vec2 uv0 = srt0.xy * u + srt0.zw * v + offsets.xy;
    vec2 uv1 = srt1.xy * u + srt1.zw * v + offsets.zw;
    return vec4(uv0, uv1);
}

// Mix binds a linear UNORM view with repeat addressing.
vec2 grass_mix_inputs(sampler2D mixture, vec4 uv) {
    // Stock location 8 carries SRT1 to Mix.R, and location 0 carries SRT0 to Mix.A.
    float red = textureLod(mixture, uv.zw, 0.0).r;
    vec2 green_alpha = textureLod(mixture, uv.xy, 0.0).ga;
    return vec2(red * green_alpha.y, green_alpha.x);
}

// Gradation binds an SRGB view with clamp-to-edge addressing so filtering
// operates on decoded color.
vec3 grass_base_level(sampler2D mixture, sampler2D gradation, vec4 uv, float season_v) {
    return textureLod(gradation, vec2(grass_mix_inputs(mixture, uv).x, season_v), 0.0).rgb;
}

#endif
