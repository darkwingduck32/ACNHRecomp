#version 450
#extension GL_GOOGLE_include_directive : require
#include "outdoor_lighting.glsl"

layout(set = 0, binding = 0) uniform sampler2D albedo;
layout(location = 0) flat in vec4 instance_color;
layout(location = 1) in vec2 uv;
layout(location = 3) in vec3 light_position;
layout(location = 4) in float vertex_coverage;
layout(location = 0) out vec4 color;

void main() {
    vec4 texel = texture(albedo, uv);
#ifdef NATIVE_SCENE_MASK_ALPHA
    // Compute screen-space derivatives before alpha testing splits the fragment quad.
    bool has_lighting = material.lights.w != 0u;
    vec3 normal = vec3(0.0);
    if (has_lighting)
        normal = surface_normal(light_position);

    if ((material.front_faces_only != 0u && !gl_FrontFacing) ||
        texel.a * clamp(vertex_coverage, 0.0, 1.0) < material.alpha_cutoff)
        discard;
#endif

    vec4 surface = texel * instance_color;
#ifdef NATIVE_SCENE_MASK_ALPHA
    if (has_lighting)
        surface.rgb = light_surface_color(surface.rgb, normal);
#else
    surface.rgb = light_surface(surface.rgb, light_position);
#endif
    color = surface;
}
