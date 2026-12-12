#ifndef NATIVE_SCENE_SKY_SCATTER_GLSL
#define NATIVE_SCENE_SKY_SCATTER_GLSL

const float sky_pi = 3.14159265358979323846;
const float sky_ground_radius = 6360.0;
const float sky_inverse_density_height = 0.03629421442747116;

// Spherical coordinates used by the authored SkyScatter lookup.
vec3 sky_lookup_direction(vec2 uv) {
    float zenith = uv.y * sky_pi;
    float azimuth = uv.x * (2.0 * sky_pi);
    vec2 horizontal = sin(zenith) * vec2(cos(azimuth), sin(azimuth));
    return vec3(horizontal.x, cos(zenith), horizontal.y);
}

float sky_density(float radius) {
    return exp2((sky_ground_radius - radius) * sky_inverse_density_height);
}

float sky_optical_scale(float angle) {
    float scale = fma(angle, 5.25, -6.8);
    scale = fma(angle, scale, 3.83);
    scale = fma(angle, scale, 0.459);
    scale = fma(angle, scale, -0.00287);
    return exp2(scale * 1.4426950216293335);
}

// Park_Proc SkyScatter v000 integrates five midpoints along the ray. Its
// atmosphere coordinates are altitude, Rayleigh and Mie strengths, and ground transmission.
vec3 sky_scatter(vec3 ray, vec4 atmosphere, vec3 sun_direction) {
    const float negative_ground_radius_squared = -40449600.0;
    const float negative_air_radius_squared = -42497360.0;
    const float discriminant_cutoff = 0.0001;
    const vec3 rayleigh = vec3(0.9109737873077393, 4.119839668273926, 33.527347564697266);
    float height = sky_ground_radius + atmosphere.x;
    vec3 observer = vec3(0.0, height, 0.0);
    float along = dot(observer, ray);
    float ray_length_squared = dot(ray, ray);
    float ground = fma(along, along, -ray_length_squared * fma(height, height, negative_ground_radius_squared));
    float near_distance = ground * 4.0 >= discriminant_cutoff ?
        (-along - sqrt(max(ground, 0.0))) / ray_length_squared : 0.0;
    bool hits_ground = near_distance > 0.0;
    float air = fma(along, along, -ray_length_squared * fma(height, height, negative_air_radius_squared));
    if (!hits_ground && air * 4.0 < discriminant_cutoff) return vec3(0.0);
    float distance = hits_ground ? near_distance : (-along + sqrt(max(air, 0.0))) / ray_length_squared;
    if (distance <= 0.0) return vec3(0.0);

    vec3 path = ray * distance;
    vec3 direction = normalize(path);
    float signed_radius = hits_ground ? -1.0 : 1.0;
    const float density_scale = 0.25;
    float initial_depth = density_scale * sky_density(height) *
        sky_optical_scale(1.0 - direction.y * signed_radius);
    vec3 extinction = rayleigh * atmosphere.y + vec3(atmosphere.z * 0.018849557265639305);
    vec3 result = vec3(0.0);
    for (int sample_index = 0; sample_index < 5; ++sample_index) {
        vec3 point = observer + path * ((float(sample_index) + 0.5) * 0.2);
        float radius = length(point);
        float density = sky_density(radius);
        float light_angle = 1.0 + dot(point, sun_direction) / radius;
        float view_angle = 1.0 - signed_radius * dot(point, direction) / radius;
        float difference = sky_optical_scale(light_angle) - sky_optical_scale(view_angle);
        float optical_depth = fma(difference, density * density_scale, initial_depth);
        result += density * exp2(-extinction * optical_depth * 1.4426950216293335);
    }
    float step_size = length(path) * 0.0012578616151586175;
    return result * step_size * (hits_ground ? atmosphere.w : 1.0);
}

#endif
