#ifndef NATIVE_SCENE_ROOM_SHADE_GLSL
#define NATIVE_SCENE_ROOM_SHADE_GLSL

float park_room_projected_shadow(sampler2D projected_shade, vec3 world_position, vec4 rows[3],
                                  vec4 radial, vec2 controls) {
    if (controls.x <= 0.0 || controls.y <= 0.0)
        return 0.0;
    vec4 world = vec4(world_position, 1.0);
    float w = dot(rows[2], world);
    if (abs(w) <= 1.e-7)
        return 0.0;

    vec2 uv = vec2(dot(rows[0], world), dot(rows[1], world)) / w;
    float distance_from_center = length(world_position.xz - radial.xy);
    float reach = distance_from_center <= radial.z ? 1.0 :
        radial.w > 0.0 ? clamp(fma(distance_from_center - radial.z, -1.0 / radial.w, 1.0), 0.0, 1.0) : 0.0;
    return (1.0 - texture(projected_shade, uv).r) * controls.x * reach * controls.y;
}

#endif
