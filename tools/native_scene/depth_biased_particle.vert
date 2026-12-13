#version 450
#extension GL_GOOGLE_include_directive : require
#include "scene_vertex.glsl"
#include "house_capture/soft_depth_view.glsl"

layout(location = 4) in vec4 color;
layout(location = 5) in vec3 texcoord_coverage;
layout(location = 0) flat out vec4 instance_color;
layout(location = 1) out vec2 uv;
layout(location = 3) out vec3 light_position;
layout(location = 4) out float vertex_coverage;

vec4 project_depth_biased_particle(vec3 world_position) {
    // These particles use Drum alone. The draw supplies view-depth bias in the spare Wave slot.
    vec4 clip = transform_clip_position(camera.camera_rows, bend_world(world_position, camera.drum));
    float bias = camera.wave.x;
    if (depth_view.valid == 0u || bias == 0.0)
        return clip;
    if (depth_view.orthographic_scale > 0.0) {
        clip.z -= bias * clip.w / depth_view.orthographic_scale;
    } else if (depth_view.clip_to_world_w.z != 0.0) {
        float biased_depth = clip.w - bias;
        // Preserve the original screen position and interpolation W.
        clip.z = biased_depth > 0.0 ? clip.z + (bias / biased_depth) / depth_view.clip_to_world_w.z : -clip.w;
    }
    return clip;
}

void main() {
    light_position = vertex_world_position(vec4(position, 1.0));
    gl_Position = project_depth_biased_particle(light_position);
    instance_color = color;
    uv = texcoord_coverage.xy;
    vertex_coverage = texcoord_coverage.z;
}
