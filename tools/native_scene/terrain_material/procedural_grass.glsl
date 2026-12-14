vec3 bend_procedural_grass(vec3 world, float blade_height, float pin, vec3 wave, vec3 gust, vec3 phase) {
    float low = cos(fma(phase.x, wave.x, world.z * wave.z)) * wave.y;
    float high = cos(fma(phase.x, gust.x, world.z * gust.z)) * gust.y;
    float bend = fma(low, phase.y, high * (phase.y * phase.z) * 0.2);
    float offset = fma(bend, -pin, bend);
    float inverse_length = inversesqrt(fma(blade_height, blade_height, offset * offset) + 9.999999051e-9);
    world.x = fma(offset * inverse_length, blade_height, world.x);
    world.y += fma(inverse_length * abs(blade_height), blade_height, -blade_height);
    return world;
}
