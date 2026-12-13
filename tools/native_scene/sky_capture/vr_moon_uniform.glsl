layout(set = 0, binding = 0, std140) uniform VrMoonDraw {
    vec4 camera[4];
    vec4 model[3];
    vec4 eye;
    vec4 uv[2];
    vec4 material; // Emission intensity, force alpha, depth-pass alpha, game fill ratio.
    vec4 fill_color;
    vec4 light;
    vec4 light_direction;
    vec4 lobes;
    vec4 scatter;  // Mie lobe, visibility, fade start and range.
} moon;
