#version 450

layout(constant_id = 0) const uint terrain_kind = 0;

layout(set = 0, binding = 2, std140) uniform ParkProbeTerrainFragment {
    vec4 literals[5];
    vec4 context_rows[60];
    vec4 environment[24];
    vec4 material[30];
    vec4 common_rows[88];
    vec4 raster;
} terrain;

layout(set = 0, binding = 3) uniform sampler2D cliff_albedo;
layout(set = 0, binding = 4) uniform sampler2D surface_normal;
layout(set = 0, binding = 5) uniform sampler2D surface_mix;
layout(set = 0, binding = 6) uniform sampler2D grass_gradation;
layout(set = 0, binding = 7) uniform sampler2D grass_edge_gradation;
layout(set = 0, binding = 8) uniform sampler2D previous_atlas;
layout(set = 0, binding = 9) uniform sampler2DShadow dynamic_shadow;
layout(set = 0, binding = 10) uniform sampler2D world_occlusion;
layout(set = 0, binding = 11) uniform sampler2D screen_occlusion;

layout(location = 0) in vec4 in_uv0;
layout(location = 1) in vec4 in_effect;
layout(location = 2) in vec4 in_tangent;
layout(location = 3) in vec4 in_normal;
layout(location = 5) in vec4 in_world;
layout(location = 6) in vec4 in_eye_to_world;
layout(location = 7) in vec4 in_bitangent;
layout(location = 8) in vec4 in_auxiliary_or_uv1;
layout(location = 9) in vec4 in_shadow_or_auxiliary;
layout(location = 10) in vec4 in_depth_or_shadow;
layout(location = 11) in vec4 in_ground_or_depth;
layout(location = 12) in vec4 in_ground;
layout(location = 0) out vec4 out_color;

const float pi = 3.141592653589793;
const float inverse_pi = 0.3183098861837907;

float saturate(float value) { return clamp(value, 0.0, 1.0); }
vec3 saturate(vec3 value) { return clamp(value, vec3(0.0), vec3(1.0)); }
float square(float value) { return value * value; }

float luminance(vec3 color) {
    return fma(color.z, terrain.literals[2].w,
               fma(color.y, terrain.literals[2].z, color.x * 0.298912));
}

vec3 atlas_color(vec3 color) {
    return mix(vec3(luminance(color)), color, terrain.common_rows[18].x) * terrain.common_rows[16].w;
}

// The atlas writer uses a spherical lookup with the cube's reversed Z axis.
// Clamp the cosine before the square root so the pole is well defined.
float acos_polynomial(float cosine) {
    float value = min(abs(cosine), 1.0);
    float angle = fma(fma(fma(value, terrain.literals[1].z, 0.074261), value,
                          terrain.literals[1].w), value, terrain.literals[2].x) * sqrt(1.0 - value);
    return cosine < 0.0 ? terrain.literals[2].y - angle : angle;
}

vec2 atlas_uv(vec3 direction) {
    float horizontal = length(direction.xz);
    float cosine = horizontal > terrain.literals[1].y ? direction.x / horizontal : 0.0;
    float longitude = acos_polynomial(cosine) * (direction.z > 0.0 ? 0.5 : -0.5);
    return vec2(longitude, acos_polynomial(direction.y)) * inverse_pi;
}

vec3 terrain_reflection(vec3 eye_to_world, vec3 normal, float facing) {
    vec3 reflection = fma(normal * facing, vec3(2.0), eye_to_world);
    vec3 drum = terrain.common_rows[46].xyz;
    float phase = radians((fma(-drum.y, drum.z, in_world.z) + drum.y) * (1.0 / 160.0) * drum.x);
    float cosine = cos(phase), sine = sin(phase);
    vec2 rotated = vec2(fma(reflection.z, sine, reflection.y * cosine),
                        fma(-reflection.y, sine, reflection.z * cosine));
    reflection.yz = mix(reflection.yz, rotated, drum.z);
    return reflection;
}

float shadow_weight(vec4 shadow, vec3 auxiliary) {
    float shadow_opacity = 0.0;
    if (shadow.w != 0.0) {
        vec3 uvz = shadow.xyz / shadow.w;
        vec2 texel = terrain.context_rows[59].xy;
        float lit = 0.0;
        for (int y = -1; y <= 1; ++y)
            for (int x = -1; x <= 1; ++x)
                lit += texture(dynamic_shadow, vec3(uvz.xy + vec2(x, y) * texel, uvz.z));
        shadow_opacity = fma(lit, terrain.literals[0].x, 1.0);
    }
    float world_opacity = 0.0;
    if (auxiliary.z != 0.0 && terrain.context_rows[41].x != 0.0)
        world_opacity = (1.0 - texture(world_occlusion, auxiliary.xy / auxiliary.z).r) * terrain.context_rows[41].x;
    float distance_to_anchor = distance(in_world.xz, terrain.common_rows[87].xz);
    float fade_start = terrain.common_rows[66].y;
    float fade_length = terrain.common_rows[66].z;
    float fade = distance_to_anchor == fade_start ? 1.0 :
                 (fade_length > 0.0 ? saturate(1.0 - (distance_to_anchor - fade_start) / fade_length) :
                  float(distance_to_anchor < fade_start));
    return max(shadow_opacity, world_opacity) * fade * terrain.common_rows[17].w;
}

vec3 grass_color(vec4 mix_value, vec2 normal_value, float grazing, out float edge) {
    float season = terrain.common_rows[55].y;
    float gradation_u = mix_value.a * texture(surface_mix, in_auxiliary_or_uv1.xy).r;
    vec3 albedo = texture(grass_gradation, vec2(gradation_u, season)).rgb;
    vec3 edge_low = texture(grass_edge_gradation, vec2(0.0, season)).rgb;
    vec3 edge_high = texture(grass_edge_gradation, vec2(1.0, season)).rgb;
    vec3 edge_rgb = pow(grazing, terrain.material[18].y) * mix(edge_low, edge_high, terrain.common_rows[20].x);
    edge = edge_rgb.r;
    return saturate(saturate(albedo + normal_value.x * terrain.material[18].z) + mix_value.g * edge_rgb);
}

float ggx(float facing, float lit, float half_facing, float roughness) {
    float a = square(roughness), a2 = square(a);
    float k = a * 0.5;
    float numerator = a2 * lit * 0.25;
    float denominator = (k + facing * (1.0 - k)) * (k + lit * (1.0 - k)) *
                        square(fma(half_facing * half_facing, a2 - 1.0, 1.0));
    return numerator / denominator;
}

vec3 atmospheric_tail(vec3 light_rgb, float view_light, float view_depth) {
    float phase = 0.75 * fma(view_light, view_light, 1.0);
    float forward_phase = (square(view_light) * terrain.literals[4].y + 0.05038761) /
                          pow(abs(fma(view_light, terrain.literals[4].x, 1.90249991)), 1.5);
    float falloff = terrain.common_rows[20].y;
    float fog = falloff > 0.0 ? clamp(-view_depth - terrain.common_rows[20].z, 0.0, falloff) / falloff : 0.0;
    vec3 color = terrain.common_rows[21].rgb * light_rgb * terrain.common_rows[23].y *
                 (terrain.common_rows[21].w * phase + terrain.common_rows[22].x * forward_phase) * fog;
    return color * saturate(luminance(color) * falloff);
}

float view_lobe(vec3 normal, vec3 eye_to_world, float grazing) {
    float toward_lobe = pow(saturate(dot(eye_to_world, terrain.common_rows[75].xyz)), terrain.common_rows[76].z);
    float diffuse = pow(abs(fma(dot(normal, -terrain.common_rows[10].xyz), 0.5, 0.5)), terrain.common_rows[76].y);
    return toward_lobe * diffuse * (1.0 - square(grazing) * terrain.common_rows[77].x) * terrain.common_rows[76].w;
}

void main() {
    bool grass = terrain_kind == 1;
    vec2 normal_uv = grass ? in_auxiliary_or_uv1.xy : in_uv0.xy;
    vec2 detail = texture(surface_normal, normal_uv).rg;
    vec4 mix_value = texture(surface_mix, in_uv0.xy);
    float material_ao = mix_value.g;
    vec3 geometric_normal = normalize(in_normal.xyz);
    vec3 tangent = normalize(in_tangent.xyz);
    vec3 bitangent = normalize(in_bitangent.xyz);
    vec3 normal = normalize(fma(geometric_normal, vec3(sqrt(saturate(1.0 - dot(detail, detail)))),
                                fma(tangent, vec3(detail.x), bitangent * detail.y)));
    vec3 eye_to_world = normalize(in_eye_to_world.xyz);
    float facing = saturate(dot(normal, -eye_to_world));
    float grazing = 1.0 - facing;
    float grass_edge = 0.0;
    vec3 albedo = grass ? grass_color(mix_value, detail, grazing, grass_edge) : texture(cliff_albedo, in_uv0.xy).rgb;

    float material_response = terrain.material[23].w;
    float evaluated_response = terrain.common_rows[37].x;
    float environment_amount = 0.6 * saturate(material_response >= 0.0 ? evaluated_response * material_response :
                                             evaluated_response - material_response);
    float roughness = mix(fma(grass ? mix_value.z : mix_value.a, terrain.literals[0].z, 0.1),
                          terrain.common_rows[39].z, environment_amount);
    float metalness = terrain.material[8].x;
    vec3 fresnel = mix(vec3(terrain.material[7].w), albedo, metalness);
    fresnel = mix(fresnel, vec3(terrain.common_rows[39].y), min(environment_amount, 0.5));
    albedo = mix(albedo, albedo * albedo, saturate(min(environment_amount * terrain.common_rows[65].x, terrain.literals[0].w)));

    vec3 ground = grass ? in_ground.rgb : in_ground_or_depth.rgb;
    vec3 diffuse_atlas = textureLod(previous_atlas, atlas_uv(normal * vec3(1.0, 1.0, -1.0)), 4.0).rgb;
    vec3 specular_atlas = textureLod(previous_atlas, atlas_uv(terrain_reflection(eye_to_world, normal, facing)), roughness * 3.0).rgb;
    vec3 light_normal = mix(normal, geometric_normal, environment_amount * terrain.common_rows[39].x);
    diffuse_atlas = mix(diffuse_atlas, ground, saturate(-light_normal.y) * (1.0 - terrain.common_rows[55].x));
    diffuse_atlas = atlas_color(diffuse_atlas);
    specular_atlas = atlas_color(specular_atlas);

    vec3 shadow_auxiliary = grass ? in_shadow_or_auxiliary.xyz : in_auxiliary_or_uv1.xyz;
    vec4 shadow_position = grass ? in_depth_or_shadow : in_shadow_or_auxiliary;
    float shadow = shadow_weight(shadow_position, shadow_auxiliary);
    vec2 screen_uv = (gl_FragCoord.xy / terrain.raster.x) * terrain.context_rows[18].zw;
    float ao_sample = textureLod(screen_occlusion, screen_uv, 1.0).r;
    float screen_ao = 1.0 - max(1.0 - material_ao,
        saturate(min(environment_amount, terrain.literals[1].x) * terrain.common_rows[39].w - ao_sample + 1.0));
    float ao_power = 1.0 + (screen_ao - material_ao) * terrain.common_rows[18].z;
    vec3 base_squared = material_ao * albedo * albedo;
    vec3 direct_ao = mix(base_squared, vec3(1.0), material_ao);
    vec3 indirect_ao = mix(base_squared, vec3(1.0), screen_ao);

    vec3 light = -terrain.environment[23].xyz;
    vec3 light_rgb = terrain.environment[5].rgb;
    float normal_light = dot(light_normal, light);
    float lit = saturate(normal_light);
    vec3 half_vector = normalize(light - eye_to_world);
    float direct_facing = saturate(dot(light_normal, half_vector));
    vec3 direct_fresnel = saturate(mix(fresnel, vec3(1.0), pow(1.0 - saturate(dot(half_vector, light)), 5.0)));
    float distribution = ggx(facing, lit, direct_facing, roughness);
    float diffuse_light = lit;
    float grass_occlusion = fma(grass_edge, material_ao * (1.0 - square(material_ao)), material_ao * square(material_ao));
    if (grass) {
        diffuse_light = square(max(0.0, (normal_light + 0.3) / 1.3)) * 1.10253584;
        direct_fresnel *= grass_occlusion;
    }
    vec3 direct = direct_ao * (ao_power * (1.0 - shadow)) * light_rgb;
    vec3 direct_diffuse = diffuse_light * direct * (1.0 - direct_fresnel);
    vec3 direct_specular = direct_fresnel * direct * (distribution * inverse_pi);
    float ambient_gain = 1.0 + terrain.common_rows[17].x * (1.0 - saturate(luminance(direct_diffuse)));

    vec3 ambient = diffuse_atlas * (pi * (1.0 - fresnel) * terrain.literals[3].w) +
                   mix(terrain.environment[2].rgb, terrain.environment[1].rgb, light_normal.y * 0.5 + 0.5) * (1.0 - fresnel);
    ambient *= ambient_gain;
    vec3 diffuse = albedo * (indirect_ao * ambient + direct_diffuse) * ((1.0 - metalness) * inverse_pi);

    float specular_shadow = shadow * mix((abs(normal_light) * 0.75 + 0.5) * 0.7, 0.85, metalness) *
                            (1.0 - terrain.common_rows[55].x);
    float view_visibility = 1.0 / (facing + roughness * roughness * 0.5 * (1.0 - facing));
    vec3 reflected_fresnel = saturate(mix(fresnel, vec3(1.0), pow(grazing, 5.0)));
    vec3 reflected = square(facing * view_visibility) * reflected_fresnel * specular_atlas * (1.0 - specular_shadow);
    vec3 lobe = terrain.common_rows[72].rgb * view_lobe(light_normal, eye_to_world, grazing);
    vec3 specular = lobe + reflected;
    if (grass) {
        vec2 light_plane = vec2(dot(light, terrain.context_rows[0].xyz), dot(light, terrain.context_rows[1].xyz));
        vec2 normal_plane = vec2(dot(light_normal, terrain.context_rows[0].xyz), dot(light_normal, terrain.context_rows[1].xyz));
        float rim_lighting = 0.0;
        if (dot(light_plane, light_plane) > 0.0 && dot(normal_plane, normal_plane) > 0.0)
            rim_lighting = saturate(dot(normalize(light_plane), normalize(normal_plane))) *
                           luminance(light_rgb) * (1.0 - terrain.common_rows[55].x);
        float rim = pow(grazing, terrain.material[9].x) * (luminance(ambient) + rim_lighting) * terrain.material[10].y;
        vec3 rim_color = mix(albedo, vec3(1.0), pow(grazing, terrain.material[10].x));
        specular = grass_occlusion * (lobe + reflected + rim_color * ambient * rim);
    }
    float depth = grass ? in_ground_or_depth.z : in_depth_or_shadow.z;
    vec3 tail = atmospheric_tail(light_rgb, dot(eye_to_world, light), depth);
    vec3 color = fma(indirect_ao, specular, diffuse + direct_specular);
    color = mix(color, terrain.material[27].rgb, terrain.material[28].x);
    color = mix(color, in_effect.rgb, in_effect.w) + tail;
    out_color = vec4(color * terrain.common_rows[17].z, terrain.material[29].x);
}
