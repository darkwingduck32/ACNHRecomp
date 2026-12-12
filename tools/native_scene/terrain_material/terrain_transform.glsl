#ifndef NATIVE_SCENE_TERRAIN_TRANSFORM_GLSL
#define NATIVE_SCENE_TERRAIN_TRANSFORM_GLSL

// The instance, bone palette and camera records supply row-major transforms.
vec3 transform_affine_position(vec4 row_0, vec4 row_1, vec4 row_2, vec4 position) {
    return vec3(dot(row_0, position), dot(row_1, position), dot(row_2, position));
}

vec4 transform_clip_position(vec4 rows[4], vec3 world_position) {
    vec4 homogeneous = vec4(world_position, 1.0);
    return vec4(dot(rows[0], homogeneous), dot(rows[1], homogeneous),
                dot(rows[2], homogeneous), dot(rows[3], homogeneous));
}

#endif
