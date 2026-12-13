#version 450

layout(input_attachment_index = 0, set = 0, binding = 0) uniform subpassInput scene_depth;
layout(set = 0, binding = 1) uniform sampler2DShadow light_depth;
layout(set = 0, binding = 2, std140) uniform Shadow {
    vec4 inverse_camera[4];
    vec4 light_camera[4];
    vec4 parameters; // Reciprocal viewport size, shadow opacity, receiver depth bias.
} shadow;

layout(location = 0) out vec4 color;

float shadow_coverage(vec2 uv, float receiver_depth) {
    // Four bilinear depth comparisons give fractional coverage as the
    // receiver moves between light texels.
    vec2 step = 0.75 / vec2(textureSize(light_depth, 0));
    return 0.25 * (
        textureLod(light_depth, vec3(uv + vec2(-step.x, -step.y), receiver_depth), 0.0) +
        textureLod(light_depth, vec3(uv + vec2( step.x, -step.y), receiver_depth), 0.0) +
        textureLod(light_depth, vec3(uv + vec2(-step.x,  step.y), receiver_depth), 0.0) +
        textureLod(light_depth, vec3(uv + vec2( step.x,  step.y), receiver_depth), 0.0));
}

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

    float occlusion = shadow_coverage(uv, light.z - shadow.parameters.w);
    // The world shaders already encode the target's display color.
    float multiplier = sqrt(1.0 - shadow.parameters.z * occlusion);
    color = vec4(vec3(multiplier), 1.0);
}
