#ifndef NATIVE_SCENE_VERTEX_SKINNING_GLSL
#define NATIVE_SCENE_VERTEX_SKINNING_GLSL

#include "scene_vertex.glsl"

#ifdef NATIVE_SCENE_SKINNING
layout(location = 6) in uvec4 skin_joints;
layout(location = 7) in uvec4 skin_weights;
layout(location = 8) in uint first_bone;

struct BoneMatrix {
    vec4 rows[3];
};

#ifndef NATIVE_SCENE_PALETTE_SET
#define NATIVE_SCENE_PALETTE_SET 1
#endif
layout(set = NATIVE_SCENE_PALETTE_SET, binding = 0, std430) readonly buffer BonePalette {
    BoneMatrix matrices[];
} palette;

vec3 skin_position(vec4 local_position) {
    vec3 posed_position = vec3(0.0);
    for (uint i = 0; i < 4; ++i) {
        uint weight = skin_weights[i];
        if (weight == 0u)
            continue;
        BoneMatrix bone = palette.matrices[first_bone + skin_joints[i]];
        vec3 joint_position = transform_affine_position(bone.rows[0], bone.rows[1], bone.rows[2],
                                                        local_position);
        posed_position += joint_position * (float(weight) / 255.0);
    }
    return posed_position;
}
#endif

vec4 local_vertex_position() {
    vec4 local_position = vec4(position, 1.0);
#ifdef NATIVE_SCENE_SKINNING
    local_position.xyz = skin_position(local_position);
#endif
    return local_position;
}

#endif
