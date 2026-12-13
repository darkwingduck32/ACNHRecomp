#version 450
#extension GL_GOOGLE_include_directive : require
#include "park_cloud_uniform.glsl"

layout(location = 0) in vec3 position;
layout(location = 1) in vec2 uv0;
layout(location = 2) in vec2 uv1;
layout(location = 3) in float vertex_coverage;

layout(location = 0) out vec2 cloud_uv;
layout(location = 1) out vec2 cumulus_uv;
layout(location = 2) out vec2 horizon_uv;
layout(location = 3) out vec3 world_position;
layout(location = 4) out float coverage;

vec2 transform_uv(vec2 uv, vec4 basis, vec4 translate) {
    return fma(uv.xx, basis.xy, uv.yy * basis.zw) + translate.xy;
}

void main() {
    vec4 local = vec4(position, 1.0);
    vec4 world = vec4(dot(cloud.model[0], local), dot(cloud.model[1], local), dot(cloud.model[2], local), 1.0);
    cloud_uv = transform_uv(uv0, cloud.uv[0], cloud.uv[1]);
    cumulus_uv = transform_uv(uv0, cloud.uv[2], cloud.uv[3]);
    horizon_uv = transform_uv(uv1, cloud.uv[4], cloud.uv[5]);
    world_position = world.xyz;
    coverage = vertex_coverage;
    gl_Position = vec4(dot(cloud.camera[0], world), dot(cloud.camera[1], world),
                       dot(cloud.camera[2], world), dot(cloud.camera[3], world));
}
