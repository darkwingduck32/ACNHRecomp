#version 450

layout(set = 0, binding = 0) uniform sampler2D base_mask;
layout(set = 1, binding = 0) uniform sampler2D indirection;
layout(set = 1, binding = 1) uniform sampler2D origin_mask;
layout(set = 2, binding = 0) uniform sampler2D normal_perturbation;

layout(location = 0) flat in vec4 instance_color;
layout(location = 1) in vec3 base_uv_coverage;
layout(location = 2) in vec3 indirect_uv_blend;
layout(location = 3) in vec4 origin_uv_scale;
layout(location = 0) out vec4 color;

layout(push_constant) uniform Material {
    layout(offset = 96) vec3 translation_v;
    uint variant;
    vec4 factors;
} material;

float white_foam(vec2 base_uv, vec2 indirect_uv, float coverage) {
    vec2 displacement = texture(indirection, indirect_uv).yw;
    // The signed BC4 value is uploaded in a biased byte so its full range is retained.
    float warp = clamp(fma(displacement.x, 255.0 / 127.0, -128.0 / 127.0), -1.0, 1.0);
    float mask = texture(base_mask, base_uv + vec2(0.0, warp * material.factors.x)).r;
    return clamp(coverage * (mask + coverage - 1.0) * material.factors.y, 0.0, 1.0) +
           displacement.y * material.factors.z;
}

float wave_foam(vec2 base_uv, vec2 indirect_uv, float blend, float coverage) {
    vec2 perturbation = texture(normal_perturbation, base_uv).rg * origin_uv_scale.zw;
    vec2 displacement = texture(indirection, indirect_uv + perturbation).yw;
    vec2 origin_uv = origin_uv_scale.xy + perturbation + vec2(0.0, material.translation_v.z);
    float inner = texture(base_mask, base_uv + vec2(0.0, displacement.x)).r - material.factors.z;
    float outer = texture(base_mask, base_uv + vec2(0.5, displacement.y)).r - material.factors.x;
    float edge = clamp((clamp(inner * (1.0 - blend), 0.0, 1.0) +
                        clamp(outer * (1.0 - blend), 0.0, 1.0)) * material.factors.y, 0.0, 1.0);
    float origin = texture(origin_mask, origin_uv).r;
    float interior = clamp(blend * (coverage + origin - 1.0) * material.factors.w, 0.0, 1.0);
    return min(1.0, edge + interior);
}

void main() {
    vec2 base_uv = base_uv_coverage.xy + vec2(0.0, material.translation_v.x);
    vec2 indirect_uv = indirect_uv_blend.xy + vec2(0.0, material.translation_v.y);
    float coverage = base_uv_coverage.z;
    float opacity = (material.variant & 1u) != 0u
        ? wave_foam(base_uv, indirect_uv, indirect_uv_blend.z, coverage)
        : white_foam(base_uv, indirect_uv, coverage);
    float alpha = opacity * instance_color.a;
    if (alpha <= 0.0)
        discard;
    color = vec4(instance_color.rgb, alpha);
}
