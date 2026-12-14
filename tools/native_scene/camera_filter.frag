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
    float row = float(632 + (int(grade.preset) - 1) * extent);
    vec2 point = cell.rg + vec2(0.5, row + 0.5);
    vec2 atlas_size = vec2(textureSize(filter_art, 0));
    vec3 a = texture(filter_art, (point + vec2(lower * extent, 0)) / atlas_size).rgb;
    vec3 b = texture(filter_art, (point + vec2(upper * extent, 0)) / atlas_size).rgb;
    return mix(a, b, fract(cell.b));
}

vec4 layout_plate(int plate, vec2 uv, vec2 origin, vec2 extent) {
    int row = 624 + plate;
    vec4 black = texelFetch(filter_art, ivec2(0, row), 0);
    vec4 white = texelFetch(filter_art, ivec2(1, row), 0);
    vec4 left_top = texelFetch(filter_art, ivec2(2, row), 0);
    vec4 right_top = texelFetch(filter_art, ivec2(3, row), 0);
    vec4 left_bottom = texelFetch(filter_art, ivec2(4, row), 0);
    vec4 right_bottom = texelFetch(filter_art, ivec2(5, row), 0);
    vec4 controls = texelFetch(filter_art, ivec2(6, row), 0);
    vec2 scale = controls.gb * (255.0 / 64.0);
    vec2 coord = clamp((uv - 0.5) * scale + 0.5, 0.0, 1.0);
    vec4 original = texture(filter_art, atlas_coord(coord, origin, extent));
    vec4 vertex = mix(mix(left_top, right_top, uv.x), mix(left_bottom, right_bottom, uv.x), uv.y);
    vec4 color = mix(black, white, original) * vertex;
    color.a *= controls.r;
    return color;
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
    } else if (grade.preset == 3) {
        vec4 light = layout_plate(0, uv, vec2(259, 441), vec2(320, 180));
        vec4 bloom = layout_plate(1, uv, vec2(259, 441), vec2(320, 180));
        color += light.rgb * light.a + bloom.rgb * bloom.a;
    } else if (grade.preset == 5) {
        color *= layout_plate(2, uv, vec2(1, 259), vec2(256)).rgb;
        color *= layout_plate(3, uv, vec2(259, 1), vec2(320, 180)).rgb;
    } else if (grade.preset == 7) {
        color *= layout_plate(4, uv, vec2(1), vec2(256)).rgb;
        color *= layout_plate(5, uv, vec2(259), vec2(320, 180)).rgb;
    }
    output_color = vec4(color, 1.0);
}
