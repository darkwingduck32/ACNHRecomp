#version 450
#extension GL_GOOGLE_include_directive : require
#include "../display_color.glsl"
#include "../scene_tone.glsl"

layout(set = 0, binding = 0) uniform sampler2D radiance;
layout(push_constant) uniform Tone {
    float log_exposure;
    float saturation;
} tone;
layout(location = 0) out vec4 color;

void main() {
    vec3 linear_radiance = texelFetch(radiance, ivec2(gl_FragCoord.xy), 0).rgb;
    color = vec4(linear_to_display(apply_scene_tone(linear_radiance, tone.log_exposure, tone.saturation)), 1.0);
}
