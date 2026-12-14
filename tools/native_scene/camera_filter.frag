#version 450

layout(set=0, binding=0) uniform sampler2D scene_color;
layout(set=1, binding=0) uniform sampler2D filter_art;
layout(push_constant) uniform Filter { uint preset; } grade;
layout(location=0) out vec4 output_color;

vec2 atlas_coord(vec2 uv, vec2 origin, vec2 extent) {
    return (origin + mix(vec2(0.5), extent - vec2(0.5), uv)) / vec2(textureSize(filter_art, 0));
}

vec3 sample_grade(vec3 color) {
    const int extent = 8;
    vec3 cell = clamp(color, 0.0, 1.0) * float(extent - 1);
    int lower = int(cell.b);
    int upper = min(lower + 1, extent - 1);
    float row = float(258 + (int(grade.preset) - 1) * extent);
    vec2 point = cell.rg + vec2(0.5, row + 0.5);
    vec2 atlas_size = vec2(textureSize(filter_art, 0));
    vec3 a = texture(filter_art, (point + vec2(lower * extent, 0)) / atlas_size).rgb;
    vec3 b = texture(filter_art, (point + vec2(upper * extent, 0)) / atlas_size).rgb;
    return mix(a, b, fract(cell.b));
}

void main() {
    vec2 uv = gl_FragCoord.xy / vec2(textureSize(scene_color, 0));
    vec3 scene = texelFetch(scene_color, ivec2(gl_FragCoord.xy), 0).rgb;
    vec3 color = sample_grade(scene);
    if (grade.preset == 6) {
        // The two original Monochrome plates multiply by their RGB masks.
        float grain = texture(filter_art, atlas_coord(uv, vec2(1, 1), vec2(256, 256))).r;
        float vignette = texture(filter_art, atlas_coord(uv, vec2(259, 1), vec2(320, 180))).r;
        color *= grain * vignette;
    }
    output_color = vec4(color, 1.0);
}
