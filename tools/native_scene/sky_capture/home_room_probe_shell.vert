#version 450
#extension GL_GOOGLE_include_directive : require

#define NATIVE_HOME_PROBE_SHELL 1
#include "room_probe_finish_material.glsl"

layout(location = 0) in vec3 position;
layout(location = 1) in vec3 normal;
layout(location = 2) in vec4 tangent;
layout(location = 3) in vec2 uv0;
layout(location = 4) in vec2 uv1;
layout(location = 5) in vec4 vertex_color;
layout(location = 6) in uvec4 joints;
layout(location = 7) in uvec4 weights;

layout(push_constant) uniform RoomProbeDraw {
    vec4 clip_from_world[4];
    vec4 world_from_model[3];
} draw;

layout(location = 0) out vec2 surface_uv;
layout(location = 1) out vec3 world_position;
layout(location = 2) out vec2 mix_uv;
layout(location = 3) out vec3 surface_tangent;
layout(location = 4) out vec3 surface_bitangent;
layout(location = 5) out vec3 surface_normal;
layout(location = 6) out vec3 pigment;
layout(location = 7) out vec2 ao_uv;

vec3 world_point(vec4 point) {
    return vec3(dot(draw.world_from_model[0], point), dot(draw.world_from_model[1], point),
                dot(draw.world_from_model[2], point));
}

vec3 curtain_point(vec4 point) {
    vec3 posed = vec3(0.0);
    for (int i = 0; i < 4; ++i) {
        if (weights[i] == 0u) continue;
        int base = int(joints[i]) * 3;
        posed += vec3(dot(authored.shell_skin[base], point), dot(authored.shell_skin[base + 1], point),
                      dot(authored.shell_skin[base + 2], point)) * (float(weights[i]) / 255.0);
    }
    return posed;
}

void main() {
    int profile = int(authored.shell_controls.x);
    if (profile == home_curtain) {
        world_position = curtain_point(vec4(position, 1.0));
        surface_normal = normalize(curtain_point(vec4(normal, 0.0)));
        surface_tangent = normalize(curtain_point(vec4(tangent.xyz, 0.0)));
    } else {
        world_position = world_point(vec4(position, 1.0));
        surface_normal = normalize(world_point(vec4(normal, 0.0)));
        surface_tangent = normalize(world_point(vec4(tangent.xyz, 0.0)));
    }
    vec4 world = vec4(world_position, 1.0);
    gl_Position = vec4(dot(draw.clip_from_world[0], world), dot(draw.clip_from_world[1], world),
                       dot(draw.clip_from_world[2], world), dot(draw.clip_from_world[3], world));
    surface_bitangent = cross(surface_normal, surface_tangent) * tangent.w;
    vec2 input_uv = uv0;
    if (profile == home_environment) {
        // The clip matrix already negates the original cube view's Y row.
        input_uv = 0.5 + 0.5 * vec2(dot(draw.clip_from_world[0].xyz, surface_normal),
                                    dot(draw.clip_from_world[1].xyz, surface_normal));
    }
    surface_uv = room_probe_uv(input_uv, authored.base_transform, authored.base_ao_translation.xy);
    bool ceiling = profile == home_ceiling || profile == home_entrance_ceiling;
    mix_uv = ceiling ? room_probe_uv(uv1, authored.base_transform, authored.base_ao_translation.xy) : surface_uv;
    ao_uv = room_probe_uv(ceiling ? uv1 : uv0, authored.ao_transform, authored.base_ao_translation.zw);
    pigment = vertex_color.rgb;
}
