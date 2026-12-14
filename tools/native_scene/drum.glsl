#ifndef NATIVE_SCENE_DRUM_GLSL
#define NATIVE_SCENE_DRUM_GLSL

float world_wave(float t) {
    float fundamental = cos(t);
    return fundamental * fundamental * cos(3.0 * t) * cos(5.0 * t);
}

// Wave parameters are X frequency, X amplitude, Z frequency and Z amplitude.
vec3 wave_world(vec3 position, vec4 wave) {
    vec3 shifted = position;
    if (wave.y != 0.0)
        shifted.x += 0.5 * wave.y * world_wave(position.z * wave.z);
    if (wave.w != 0.0)
        shifted.z += 0.5 * wave.w * world_wave(position.x * wave.x);
    return shifted;
}

// Drum parameters are angle, Z offset, bend intensity and radius base.
vec3 bend_world(vec3 position, vec4 drum) {
    if (drum.z == 0.0 || drum.x == 0.0)
        return position;

    float angle = radians((position.z + drum.y) * drum.x) / 160.0;
    float radius = drum.w / drum.x;
    float height = position.y + radius;
    vec3 bent = position;
    bent.y += drum.z * (height * cos(angle) - radius - position.y);
    bent.z += drum.z * (height * sin(angle) - position.z);
    return bent;
}

vec3 deform_world(vec3 position, vec4 wave, vec4 drum) {
    return bend_world(wave_world(position, wave), drum);
}

#endif
