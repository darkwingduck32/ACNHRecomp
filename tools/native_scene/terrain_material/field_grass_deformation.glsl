#include "procedural_grass.glsl"

layout(set = FIELD_GRASS_SET, binding = 0, std140) uniform FieldGrass {
    vec4 wave, gust, phase;
    vec4 height;  // Common[71].zw and availability of evaluated scene state.
} field_grass;

vec3 field_grass_world(vec3 local, vec4 row_x, vec4 row_y, vec4 row_z, vec2 retract_and_pin,
                       vec4 fallback_wave, vec4 drum) {
    vec4 p = vec4(local, 1.0);
    vec3 world = vec3(dot(row_x, p), dot(row_y, p), dot(row_z, p));
    if (field_grass.height.z == 0.0) return wave_world(world, fallback_wave);
    if (retract_and_pin.x != 0.0 && field_grass.height.x != field_grass.height.y) {
        float z = fma(drum.y, drum.z, world.z);
        p.y = max(0.0, min(fma((z - field_grass.height.y) / (field_grass.height.x - field_grass.height.y),
                               -p.y, p.y), p.y));
        world = vec3(dot(row_x, p), dot(row_y, p), dot(row_z, p));
    }
    return bend_procedural_grass(world, p.y, retract_and_pin.y, field_grass.wave.xyz,
                                 field_grass.gust.xyz, field_grass.phase.xyz);
}
