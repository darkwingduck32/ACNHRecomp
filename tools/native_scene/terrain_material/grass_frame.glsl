#ifndef NATIVE_SCENE_GRASS_FRAME_GLSL
#define NATIVE_SCENE_GRASS_FRAME_GLSL

layout(set = 2, binding = 0, std140) uniform GrassFrame {
    vec4 project_u;
    vec4 project_v;
    vec4 uv0;  // UV scale in xy and UV bias in zw.
    vec4 uv1;
    float season;
#ifdef NATIVE_GRASS_EDGE
    vec4 eye_and_edge;  // Bent-space camera position in xyz and edge blend in w.
#endif
} grass;

#endif
