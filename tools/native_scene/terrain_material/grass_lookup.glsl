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

struct GrassMix {
    float grade_u;
    float edge_mask;
};

// Mix binds a linear UNORM view with repeat addressing.
GrassMix grass_mix_inputs(sampler2D mixture, vec4 uv) {
    float detail = textureLod(mixture, uv.zw, 0.0).r;
    vec2 mask_and_grade = textureLod(mixture, uv.xy, 0.0).ga;
    return GrassMix(detail * mask_and_grade.y, mask_and_grade.x);
}

// The gradation atlases bind sRGB views, so filtering operates on decoded color.
vec3 grass_atlas_color(sampler2D atlas, float u, float season_v) {
    return textureLod(atlas, vec2(u, season_v), 0.0).rgb;
}

vec3 grass_base_level(sampler2D mixture, sampler2D gradation, vec4 uv, float season_v) {
    return grass_atlas_color(gradation, grass_mix_inputs(mixture, uv).grade_u, season_v);
}

#endif
