#version 450
#extension GL_GOOGLE_include_directive : require
#include "directional_shadow.glsl"

layout(input_attachment_index = 0, set = 0, binding = 0) uniform subpassInput scene_depth;
layout(set = 0, binding = 1) uniform sampler2DShadow light_depth;
layout(set = 0, binding = 2, std140) uniform Shadow {
    vec4 inverse_camera[4];
    vec4 light_camera[4];
    vec4 parameters; // Reciprocal viewport size, shadow opacity, receiver depth bias.
} shadow;

layout(location = 0) out vec4 color;

void main() {
    float depth = subpassLoad(scene_depth).r;
    if (depth >= 1.0)
        discard;

    vec4 clip = vec4(gl_FragCoord.xy * shadow.parameters.xy * 2.0 - 1.0, depth, 1.0);
    vec4 world = vec4(dot(shadow.inverse_camera[0], clip), dot(shadow.inverse_camera[1], clip),
                      dot(shadow.inverse_camera[2], clip), dot(shadow.inverse_camera[3], clip));
    if (abs(world.w) < 1e-7)
        discard;
    world /= world.w;
    vec3 light = vec3(dot(shadow.light_camera[0], world), dot(shadow.light_camera[1], world),
                      dot(shadow.light_camera[2], world));
    vec2 uv = light.xy * 0.5 + 0.5;
    if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0))) || light.z < 0.0 || light.z > 1.0)
        discard;

    float occlusion = directional_shadow_pcf(light_depth, uv, light.z - shadow.parameters.w);
    // The world shaders already encode the target's display color.
    float multiplier = sqrt(1.0 - shadow.parameters.z * occlusion);
    color = vec4(vec3(multiplier), 1.0);
}
