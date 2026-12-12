vec3 furnishing_particle_irradiance(vec3 normal, vec3 sight) {
    const vec3 indoor_direction = vec3(0.771786, 0.635882, -0.000213);
    vec3 indoor_diffuse = mix(vec3(0.472261, 0.240366, 0.094452), vec3(1.116483, 1.18552, 1.168577),
                              0.5 + 0.5 * normal.y);
    indoor_diffuse += vec3(20.0, 17.25115, 7.753453) * max(dot(normal, indoor_direction), 0.0);
    vec3 irradiance = material.lights.w == 0u ? indoor_diffuse : world_irradiance(normal);
    vec3 glint = vec3(3.9, 1.95, 0.78) * max(dot(normal, sight), 0.0);
    return irradiance + glint;
}
