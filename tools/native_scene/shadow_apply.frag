#version 450

layout(input_attachment_index = 0, set = 0, binding = 0) uniform subpassInput scene_depth;
layout(set = 0, binding = 1) uniform sampler2D light_depth;
layout(set = 0, binding = 2, std140, row_major) uniform Shadow {
    mat4 clip_to_world;
    mat4 world_to_light_clip;
    vec2 inverse_viewport_size;
    float opacity;
    float depth_bias;
} shadow;

layout(location = 0) out vec4 color;

float count_occluded_texels(vec2 uv, float receiver_depth) {
    // Compare each of the nine nearest samples before averaging their coverage.
    vec2 texel_size = 1.0 / vec2(textureSize(light_depth, 0));
    float occluded_texels = 0.0;
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            float caster_depth = textureLod(light_depth, uv + vec2(x, y) * texel_size, 0.0).r;
            occluded_texels += receiver_depth > caster_depth ? 1.0 : 0.0;
        }
    }
    return occluded_texels;
}

void main() {
    float depth = subpassLoad(scene_depth).r;
    if (depth >= 1.0)
        discard;

    vec2 camera_ndc = gl_FragCoord.xy * shadow.inverse_viewport_size * 2.0 - 1.0;
    vec4 world_homogeneous = shadow.clip_to_world * vec4(camera_ndc, depth, 1.0);
    if (abs(world_homogeneous.w) < 1e-7)
        discard;

    vec3 light_ndc = (shadow.world_to_light_clip * (world_homogeneous / world_homogeneous.w)).xyz;
    // The orthographic light uses Vulkan's [0, 1] depth range.
    vec3 light_uv_depth = vec3(light_ndc.xy * 0.5 + 0.5, light_ndc.z);
    if (any(lessThan(light_uv_depth, vec3(0.0))) || any(greaterThan(light_uv_depth, vec3(1.0))))
        discard;

    float receiver_depth = light_uv_depth.z - shadow.depth_bias;
    float occluded_texels = count_occluded_texels(light_uv_depth.xy, receiver_depth);
    float linear_attenuation = 1.0 - shadow.opacity * occluded_texels / 9.0;
    // The multiplicative blend operates on the display-encoded scene color.
    color = vec4(vec3(sqrt(linear_attenuation)), 1.0);
}
