#ifndef NATIVE_SCENE_PARK_CLOUD_GLSL
#define NATIVE_SCENE_PARK_CLOUD_GLSL

#include "park_sky.glsl"

vec3 park_cloud_scatter(vec3 ray, vec3 light_direction, vec3 light_color, vec4 lobes, vec3 exposure) {
    // CloudVR applies the shared direct lobe's optical scale before its luminance clamp.
    const vec3 luminance = vec3(.298911988735199, .5866109728813171, .11447799950838089);
    const float cosine = dot(ray, vec3(-light_direction.xy, light_direction.z));
    const vec3 color = lobes.rgb * light_color;
    const vec3 direct = fma(lobes.w * color, vec3(park_sky_rayleigh(cosine)),
                           park_sky_mie(cosine) * (exposure.x * color));
    const vec3 visible = direct * exposure.y;
    return visible * clamp(dot((direct * exposure.z) * exposure.y, luminance), 0.0, 1.0);
}

#endif
