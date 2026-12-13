#version 450

invariant gl_Position;

layout(constant_id = 0) const uint terrain_kind = 0;

layout(set = 0, binding = 0, std140) uniform ProbeTerrainVertex {
    vec4 model_rows[3];
    vec4 view_rows[3];
    vec4 projection_rows[4];
    vec4 face_eye;
    vec4 wave;
    vec4 drum;
    vec4 grass_rows[2];
    vec4 uv0_basis;
    vec4 uv0_bias;
    vec4 uv1_basis;
    vec4 uv1_bias;
    vec4 ground_rows[2];
    vec4 ground_light;
    vec4 effect_color;
    vec4 effect_row;
    vec4 effect_scale;
    vec4 auxiliary_rows[3];
    vec4 shadow_rows[4];
} terrain;

layout(set = 0, binding = 1) uniform sampler2D projected_ground;

layout(location = 0) in vec3 position;
layout(location = 1) in vec3 normal;
layout(location = 2) in vec4 tangent;
layout(location = 3) in vec2 texcoord;

// Keep the vertex/fragment interface shared by the matching stock variants.
layout(location = 0) out vec4 out_uv0;
layout(location = 1) out vec4 out_effect;
layout(location = 2) out vec4 out_tangent_or_weight;
layout(location = 3) out vec4 out_normal;
layout(location = 4) out vec4 out_color;
layout(location = 5) out vec4 out_wave_world;
layout(location = 6) out vec4 out_to_world;
layout(location = 7) out vec4 out_bitangent;
layout(location = 8) out vec4 out_auxiliary_or_uv1;
layout(location = 9) out vec4 out_shadow_or_auxiliary;
layout(location = 10) out vec4 out_depth_or_shadow;
layout(location = 11) out vec4 out_ground_or_depth;
layout(location = 12) out vec4 out_ground;

float inner3(vec3 value, vec3 row) {
    return fma(value.z, row.z, fma(value.y, row.y, value.x * row.x));
}

float affine_row(vec3 value, vec4 row) {
    return inner3(value, row.xyz) + row.w;
}

vec3 basis_direction(vec3 value) {
    return vec3(inner3(value, terrain.model_rows[0].xyz), inner3(value, terrain.model_rows[1].xyz),
                inner3(value, terrain.model_rows[2].xyz));
}

vec3 unit_direction(vec3 value) {
    return value * inversesqrt(inner3(value, value));
}

vec2 transform_uv(vec2 value, vec4 basis, vec4 bias) {
    return fma(value.xx, basis.xy, value.yy * basis.zw) + bias.xy;
}

void main() {
    vec3 world = vec3(affine_row(position, terrain.model_rows[0]), affine_row(position, terrain.model_rows[1]),
                      affine_row(position, terrain.model_rows[2]));
    float phase_x = world.z * terrain.wave.z;
    float phase_z = world.x * terrain.wave.x;
    float cos_x = cos(phase_x);
    float cos_z = cos(phase_z);
    float wave_x = ((cos_x * cos_x) * cos(3.0 * phase_x)) * cos(5.0 * phase_x);
    float wave_z = cos(5.0 * phase_z) * (cos(3.0 * phase_z) * (cos_z * cos_z));
    world.x = fma(wave_x * terrain.wave.y, 0.5, world.x);
    world.z = fma(wave_z * terrain.wave.w, 0.5, world.z);

    vec3 lookup_world = world;
    lookup_world.z = fma(terrain.drum.z, -terrain.drum.y, world.z);
    vec3 eye_space = vec3(affine_row(world, terrain.view_rows[0]), affine_row(world, terrain.view_rows[1]),
                          affine_row(world, terrain.view_rows[2]));
    vec4 stock_clip = vec4(affine_row(eye_space, terrain.projection_rows[0]),
                           affine_row(eye_space, terrain.projection_rows[1]),
                           affine_row(eye_space, terrain.projection_rows[2]),
                           affine_row(eye_space, terrain.projection_rows[3]));
    // The comparison uses a positive viewport and Vulkan depth in [0, 1].
    gl_Position = vec4(stock_clip.x, -stock_clip.y, (stock_clip.z + stock_clip.w) * 0.5, stock_clip.w);

    vec3 world_normal = unit_direction(basis_direction(normal));
    float effect = clamp(fma(inner3(eye_space, terrain.effect_row.xyz), terrain.effect_scale.x,
                             terrain.effect_row.w), 0.0, 1.0);
    vec3 auxiliary = vec3(affine_row(lookup_world, terrain.auxiliary_rows[0]),
                          affine_row(lookup_world, terrain.auxiliary_rows[1]),
                          affine_row(lookup_world, terrain.auxiliary_rows[2]));
    vec4 shadow = vec4(affine_row(world, terrain.shadow_rows[0]), affine_row(world, terrain.shadow_rows[1]),
                       affine_row(world, terrain.shadow_rows[2]), affine_row(world, terrain.shadow_rows[3]));

    float ground_weight = clamp(-terrain.effect_scale.y, 0.0, 1.0);
    vec3 ground = vec3(0.0);
    if (ground_weight > 0.0 && terrain.ground_light.w != 0.0) {
        vec2 uv = vec2(affine_row(lookup_world, terrain.ground_rows[0]),
                       affine_row(lookup_world, terrain.ground_rows[1]));
        vec3 sample_rgb = textureLod(projected_ground, uv, 0.0).rgb;
        ground = (((ground_weight * sample_rgb) * terrain.ground_light.rgb) * terrain.ground_light.w)
                 * 0.3183098861837907;
    }

    out_effect = vec4(terrain.effect_color.rgb, effect * (effect * terrain.effect_color.w));
    out_normal = vec4(world_normal, 0.0);
    out_wave_world = vec4(world, 0.0);
    out_to_world = vec4(world - terrain.face_eye.xyz, 0.0);
    if (terrain_kind == 1) {
        vec2 field_uv = vec2(affine_row(world, terrain.grass_rows[0]), affine_row(world, terrain.grass_rows[1]));
        out_uv0 = vec4(transform_uv(field_uv, terrain.uv0_basis, terrain.uv0_bias), 0.0, 0.0);
        out_tangent_or_weight = vec4(1.0, 0.0, 0.0, 0.0);
        out_color = vec4(0.0);
        out_bitangent = vec4(0.0, world_normal.z, -world_normal.y, 0.0);
        out_auxiliary_or_uv1 = vec4(transform_uv(field_uv, terrain.uv1_basis, terrain.uv1_bias), 0.0, 0.0);
        out_shadow_or_auxiliary = vec4(auxiliary, 0.0);
        out_depth_or_shadow = shadow;
        out_ground_or_depth = vec4(0.0, 0.0, eye_space.z, 0.0);
        out_ground = vec4(ground, 0.0);
    } else {
        vec3 world_tangent = unit_direction(basis_direction(tangent.xyz));
        vec3 world_bitangent = fma(world_normal.yzx, world_tangent.zxy, -(world_normal.zxy * world_tangent.yzx));
        out_uv0 = vec4(transform_uv(texcoord, terrain.uv0_basis, terrain.uv0_bias), 0.0, 0.0);
        out_tangent_or_weight = vec4(world_tangent, 0.0);
        out_color = vec4(0.0);
        out_bitangent = vec4(world_bitangent * tangent.w, 0.0);
        out_auxiliary_or_uv1 = vec4(auxiliary, 0.0);
        out_shadow_or_auxiliary = shadow;
        out_depth_or_shadow = vec4(0.0, 0.0, eye_space.z, 0.0);
        out_ground_or_depth = vec4(ground, 0.0);
        out_ground = vec4(0.0);
    }
}
