#version 450
#extension GL_GOOGLE_include_directive : require
#include "../display_color.glsl"

layout(set = 0, binding = 0) uniform sampler2D radiance;
layout(push_constant) uniform Tone {
    float log_exposure;
    float saturation;
} tone;
layout(location = 0) out vec4 color;

void main() {
    vec3 exposed = texelFetch(radiance, ivec2(gl_FragCoord.xy), 0).rgb * exp(tone.log_exposure);
    float y = dot(exposed, vec3(0.2989119887, 0.5866109729, 0.1144779995));
    float luminance = 1.0 - exp(-y);
    float scale = abs(y) >= 1.e-5 ? luminance / y : 1.0 - 0.5 * y;
    vec3 mapped = mix(exposed * scale, 1.0 - exp(-exposed), luminance * luminance);
    float maximum = max(mapped.r, max(mapped.g, mapped.b));
    color = vec4(linear_to_display(clamp(mix(vec3(maximum), mapped, tone.saturation), 0.0, 1.0)), 1.0);
}
