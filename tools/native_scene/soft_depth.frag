#version 450
#extension GL_GOOGLE_include_directive : require
#define NATIVE_SCENE_SOFT_DEPTH 1
#include "outdoor_lighting.glsl"
#include "house_capture/soft_depth_view.glsl"

layout(input_attachment_index = 0, set = 2, binding = 0) uniform subpassInput scene_depth;
layout(location = 0) out vec4 color;

#ifdef NATIVE_SCENE_HOUSE_ENTRANCE
layout(location = 0) in float vertex_red;
layout(location = 1) in float fog_amount;
layout(location = 2) in vec3 eye_ray;
layout(location = 3) in float view_depth;
#else
layout(set = 0, binding = 0) uniform sampler2D albedo;
layout(location = 0) flat in vec4 instance_color;
layout(location = 1) in vec2 uv;
layout(location = 3) in vec3 light_position;
#endif

float intersection_fade() {
    float background = subpassLoad(scene_depth).r;
    if (background >= 1.0 || depth_view.valid == 0u || material.fade_range == 0.0)
        return 1.0;
    float distance_behind;
    if (depth_view.orthographic_scale > 0.0) {
        distance_behind = (background - gl_FragCoord.z) * depth_view.orthographic_scale;
    } else {
        vec2 ndc = gl_FragCoord.xy * depth_view.inverse_extent * 2.0 - 1.0;
        float back_w = dot(depth_view.clip_to_world_w, vec4(ndc, background, 1.0));
        if (back_w <= 0.0 || gl_FragCoord.w <= 0.0)
            return 1.0;
        // Reciprocal clip W is interpolated for the particle and recovered from the opaque depth.
        distance_behind = 1.0 / back_w - 1.0 / gl_FragCoord.w;
    }
    float fade_start = (material.color_mode == 2u || material.color_mode == 5u) ? material.effect_control : 0.0;
    return clamp((distance_behind - fade_start) / material.fade_range, 0.0, 1.0);
}

void main() {
#ifdef NATIVE_SCENE_HOUSE_ENTRANCE
    const vec4 properties = depth_view.entrance_controls;
    float alpha = properties.z * properties.w * depth_view.entrance_colors[0].a * intersection_fade();
    if (alpha <= 0.0)
        discard;

    vec3 day = mix(depth_view.entrance_colors[1].rgb, depth_view.entrance_colors[2].rgb, vertex_red);
    vec3 night = mix(depth_view.entrance_colors[3].rgb, depth_view.entrance_colors[4].rgb, vertex_red);
    vec3 base = mix(depth_view.entrance_colors[0].rgb, depth_view.entrance_fill_color.rgb, properties.x);
    vec3 rgb = mix(base, depth_view.dark_fog_color.rgb, fog_amount);
    rgb += mix(day, night, depth_view.fog_controls.y) * properties.y;

    // Park UBER's authored environment lobes are shared with the outdoor sky.
    float angle = dot(normalize(eye_ray), -depth_view.sun_direction.xyz);
    float angle_squared = angle * angle;
    float sun_lobe = (0.9 * angle_squared + 0.05038761) / pow(abs(angle + 1.9024999), 1.5);
    float color_lobe = 0.75 * (1.0 + angle_squared);
    float range = depth_view.scatter_range.x;
    float dist = clamp(view_depth - depth_view.scatter_range.y, 0.0, range);
    vec3 scatter = (depth_view.scatter_controls.x * depth_view.scatter_color.rgb * color_lobe +
                    depth_view.scatter_controls.y * sun_lobe) * depth_view.sun_color.rgb *
                   (dist * depth_view.scatter_controls.z);
    rgb += scatter * (clamp(dot(scatter, vec3(0.29891199, 0.35, 0.95)), 0.0, 1.0) / range);
    color = vec4(linear_to_display(rgb), alpha);
#else
    vec4 texel = texture(albedo, uv);
    vec4 surface = texel * instance_color;
    vec3 display;
    float opacity = surface.a;
    if (material.color_mode == 1u) {
        if (material.effect_control >= 0.0)
            surface.rgb += material.effect_control * (vec3(1.0) - instance_color.rgb);
        // Clamp the logarithmic optical density as in the particle fragment program.
        vec3 density = clamp(-log(max(vec3(1.0) - surface.rgb, vec3(exp(-5.0)))), 0.0, 5.0);
        display = linear_to_display(density);
    } else if (material.color_mode == 2u || material.color_mode == 5u) {
        display = linear_to_display(surface.rgb);
    } else if (material.color_mode == 4u) {
        // The authored front glass adds cubic grazing opacity to its texture mask.
        vec3 view = normalize(depth_view.eye.xyz - depth_view.eye.w * light_position);
        vec3 normal = cross(dFdy(light_position), dFdx(light_position));
        normal *= inversesqrt(max(dot(normal, normal), 1e-20));
        float grazing = 1.0 - clamp(dot(normal, view), 0.0, 1.0);
        opacity = instance_color.a * clamp(texel.a + max(grazing * grazing * grazing - material.effect_control, 0.0), 0.0, 1.0);
        display = light_surface(surface.rgb, light_position);
    } else {
        display = light_surface(surface.rgb, light_position);
    }
    float alpha = clamp(opacity, 0.0, 1.0) * intersection_fade();
    if (material.color_mode == 5u)
        alpha *= alpha;
    if (alpha <= material.alpha_reference)
        discard;
    color = vec4(display, alpha);
#endif
}
