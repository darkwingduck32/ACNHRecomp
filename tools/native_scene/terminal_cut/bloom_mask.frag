#version 450

layout(location=0) in vec2 uv;
layout(location=0) out vec4 masked_color;
layout(set=0, binding=0) uniform sampler2D scene_color;
layout(push_constant) uniform BloomMask {
    vec4 luminance_alpha;
    vec4 cap_unused_gain_limit;
} params;

void main() {
    vec4 scene = texture(scene_color, uv);
    vec3 rgb = min(scene.rgb, vec3(params.cap_unused_gain_limit.w));
    precise float lum = fma(rgb.b, params.luminance_alpha.b,
        fma(rgb.g, params.luminance_alpha.g, rgb.r * params.luminance_alpha.r));
    precise float attenuation = clamp((1.0 / lum) * params.cap_unused_gain_limit.x, 0.0, 1.0);
    precise float signal = clamp(fma(scene.a, params.luminance_alpha.a, lum), 0.0, 1.0);
    precise float weight = (attenuation * signal) * params.cap_unused_gain_limit.z;
    masked_color = vec4(rgb, scene.a) * weight;
}
