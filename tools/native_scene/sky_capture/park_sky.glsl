#ifndef NATIVE_SCENE_PARK_SKY_GLSL
#define NATIVE_SCENE_PARK_SKY_GLSL

const float park_sky_inv_pi = 0.31830987334251404;

// Constants of Park_UBER_All, park_uber_vr/v00016. The spherical mapping
// retains the polynomial used by the selected shader at the poles and seam.
float park_sky_acos(float cosine) {
    float a = abs(cosine);
    float polynomial = fma(fma(fma(a, -0.018729299306869507, 0.074261002242565155),
                              a, -0.2121143937110901), a, 1.5707287788391113);
    float angle = polynomial * sqrt(max(0.0, 1.0 - a));
    return cosine < 0.0 ? 3.1415927410125732 - angle : angle;
}

vec2 park_sky_angles(vec3 ray) {
    float horizontal = length(ray.xz);
    return vec2(park_sky_acos(horizontal > 1e-7 ? ray.x / horizontal : 0.0), park_sky_acos(ray.y));
}

float park_sky_rayleigh(float cosine) {
    return fma(cosine * cosine, .75, .75);
}

float park_sky_mie(float cosine) {
    const float g = -.95;
    float norm = abs(fma(2.0 * g, cosine, 1.9024999141693115));
    return fma(cosine * cosine, .050387609750032425, .050387609750032425)
           * exp2(-1.5 * log2(norm));
}

vec3 park_sky_scattered(vec3 atlas, vec3 ray, vec3 sun, vec3 tint, vec2 strength) {
    const vec3 rayleigh_color = vec3(4.676967144012451, 10.928214073181152, 26.680213928222656);
    const vec3 rayleigh_weight = vec3(.01549999974668026, .029999999329447746, .10000000149011612);
    float phase = -dot(ray, sun);
    vec3 incident = atlas * tint;
    return fma(park_sky_rayleigh(phase) * ((incident * strength.x) * rayleigh_weight), rayleigh_color,
               ((incident * strength.y) * park_sky_mie(phase)) * .001500000013038516);
}

vec3 park_sky_direct(vec3 ray, vec3 light_direction, vec3 light_color,
                     vec4 scatter_lobes, vec3 exposure) {
    const vec3 luminosity = vec3(.298911988735199, .5866109728813171, .11447799950838089);
    float cosine = dot(ray, vec3(-light_direction.xy, light_direction.z));
    vec3 color = light_color * scatter_lobes.rgb;
    vec3 direct = fma(scatter_lobes.w * color, vec3(park_sky_rayleigh(cosine)),
                      park_sky_mie(cosine) * (exposure.x * color));
    vec3 scaled = direct * exposure.y;
    return scaled * clamp(dot(scaled * exposure.z, luminosity), 0.0, 1.0);
}

#endif
