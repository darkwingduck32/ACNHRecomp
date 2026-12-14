#version 450

// Rigid terrain vertex path using the stock negative-height shadow viewport
// and a pipeline with negativeOneToOne enabled for the NVN clip volume.
layout(location = 0) in vec3 position;
layout(location = 1) in vec4 model0;
layout(location = 2) in vec4 model1;
layout(location = 3) in vec4 model2;

layout(set = 0, binding = 0, std140) uniform ShadowFrame {
    vec4 view[3];
    vec4 projection[4];
    vec4 wave;
    vec4 drum;
} frame;

invariant gl_Position;

float affine(vec4 row, vec3 point) {
    precise float value = fma(point.z, row.z, fma(point.y, row.y, point.x * row.x)) + row.w;
    return value;
}

vec3 caster_world(vec3 point) {
    precise float x_phase = point.z * frame.wave.z;
    precise float z_phase = point.x * frame.wave.x;
    precise float cos_x = cos(x_phase);
    precise float cos_z = cos(z_phase);
    precise float x_wave = ((cos_x * cos_x) * cos(3.0 * x_phase)) * cos(5.0 * x_phase);
    precise float z_wave = cos(5.0 * z_phase) * (cos(3.0 * z_phase) * (cos_z * cos_z));
    precise float x = fma(x_wave * frame.wave.y, 0.5, point.x);
    precise float z = fma(frame.drum.z, frame.drum.y, fma(z_wave * frame.wave.w, 0.5, point.z));
    return vec3(x, point.y, z);
}

void main() {
    vec3 world = caster_world(vec3(affine(model0, position), affine(model1, position), affine(model2, position)));
    vec3 view = vec3(affine(frame.view[0], world), affine(frame.view[1], world), affine(frame.view[2], world));
    gl_Position = vec4(affine(frame.projection[0], view), affine(frame.projection[1], view),
                       affine(frame.projection[2], view), affine(frame.projection[3], view));
}
