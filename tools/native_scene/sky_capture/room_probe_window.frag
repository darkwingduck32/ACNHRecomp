#version 450

layout(location = 0) in vec2 emission_uv;
layout(location = 0) out vec4 color;

layout(set = 0, binding = 0) uniform sampler2D environment_gradient;
layout(set = 0, binding = 1) uniform sampler2D emission_mask;
layout(set = 0, binding = 5, std140) uniform WindowGradient {
    vec4 rows;
} material;

layout(push_constant) uniform RoomProbeDraw {
    vec4 clip_from_world[4];
    vec4 world_from_model[3];
    // Filled from evaluated Common[20].x, Common[78].x, Common[17].z, and authored Mat[8].w.
    vec4 gradient_u_blend_exposure_intensity;
} draw;

void main() {
    vec4 lane = draw.gradient_u_blend_exposure_intensity;
    vec3 low = mix(texture(environment_gradient, vec2(lane.x, material.rows.z)).rgb,
                   texture(environment_gradient, vec2(lane.x, material.rows.w)).rgb, lane.y);
    vec3 high = mix(texture(environment_gradient, vec2(lane.x, material.rows.x)).rgb,
                    texture(environment_gradient, vec2(lane.x, material.rows.y)).rgb, lane.y);
    float mask = texture(emission_mask, emission_uv).r;
    color = vec4((mix(low, high, mask) * lane.w) * lane.z, 1.0);
}
