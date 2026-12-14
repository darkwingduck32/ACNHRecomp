#version 450

layout(set=0, binding=0) uniform sampler2D scene_color;
layout(set=1, binding=0) uniform sampler2D filter_art;
layout(location=0) out vec4 output_color;

vec2 atlas_coord(vec2 uv, vec2 origin, vec2 extent) {
    return (origin + mix(vec2(0.5), extent - vec2(0.5), uv)) / vec2(textureSize(filter_art, 0));
}

void main() {
    vec2 uv = gl_FragCoord.xy / vec2(textureSize(scene_color, 0));
    vec3 scene = texelFetch(scene_color, ivec2(gl_FragCoord.xy), 0).rgb;
    float grain = texture(filter_art, atlas_coord(uv, vec2(1, 1), vec2(256, 256))).r;
    float vignette = texture(filter_art, atlas_coord(uv, vec2(259, 1), vec2(320, 180))).r;
    // These CameraGuide materials multiply the scene by the authored RGB masks.
    float luminance = dot(scene, vec3(0.298912, 0.586611, 0.114478));
    output_color = vec4(vec3(luminance * grain * vignette), 1.0);
}
