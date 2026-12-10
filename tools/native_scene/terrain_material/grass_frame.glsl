layout(set = 2, binding = 0, std140) uniform GrassFrame {
    vec4 project_u;
    vec4 project_v;
    vec4 uv0;
    vec4 uv1;
    float season;
#ifdef NATIVE_GRASS_EDGE
    vec4 eye_and_edge;
#endif
} grass;
