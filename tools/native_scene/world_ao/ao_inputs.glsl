// Base_0 height-map inputs. The World AO pass uses the linear Drum shift.
#ifndef NX_WORLD_AO_SPLICE
layout(set = 0, binding = 0, std140, row_major) uniform WorldAo {
    mat4x3 view;
    mat4 projection;
    vec4 wave;
    vec2 drum_offset_and_weight;
    float height_datum;
} ao;
#endif

float terrain_wave(float phase) {
    float primary = cos(phase);
    return cos(5.0 * phase) * (cos(3.0 * phase) * (primary * primary));
}

vec3 ao_world_position(vec3 position, vec4 wave, vec2 drum_offset_and_weight) {
    float wave_x = terrain_wave(position.z * wave.z) * wave.y;
    float wave_z = terrain_wave(position.x * wave.x) * wave.w;
    return vec3(fma(wave_x, 0.5, position.x), position.y,
                fma(drum_offset_and_weight.x, drum_offset_and_weight.y,
                    fma(wave_z, 0.5, position.z)));
}
