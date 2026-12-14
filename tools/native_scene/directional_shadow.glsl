#ifndef NATIVE_SCENE_DIRECTIONAL_SHADOW_GLSL
#define NATIVE_SCENE_DIRECTIONAL_SHADOW_GLSL

float directional_shadow_pcf(sampler2DShadow depth_map, vec2 uv, float receiver_depth) {
    // Four bilinear depth comparisons give fractional coverage between light texels.
    vec2 step = 0.75 / vec2(textureSize(depth_map, 0));
    return 0.25 * (
        textureLod(depth_map, vec3(uv + vec2(-step.x, -step.y), receiver_depth), 0.0) +
        textureLod(depth_map, vec3(uv + vec2( step.x, -step.y), receiver_depth), 0.0) +
        textureLod(depth_map, vec3(uv + vec2(-step.x,  step.y), receiver_depth), 0.0) +
        textureLod(depth_map, vec3(uv + vec2( step.x,  step.y), receiver_depth), 0.0));
}

float directional_shadow_occlusion(sampler2DShadow depth_map, vec3 world_position,
                                   vec4 light_camera[4], float receiver_bias) {
    // The directional depth pass uses orthographic rows and Vulkan depth in [0, 1].
    vec4 world = vec4(world_position, 1.0);
    vec3 light = vec3(dot(light_camera[0], world), dot(light_camera[1], world), dot(light_camera[2], world));
    vec2 uv = light.xy * 0.5 + 0.5;
    if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0))) || light.z < 0.0 || light.z > 1.0)
        return 0.0;
    return directional_shadow_pcf(depth_map, uv, light.z - receiver_bias);
}

#endif
