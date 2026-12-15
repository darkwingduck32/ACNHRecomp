#version 450
#extension GL_GOOGLE_include_directive : require
#include "outdoor_lighting.glsl"

#if defined(NATIVE_SCENE_OCEAN_REFRACTION) || defined(NATIVE_SCENE_RIVER_WAVES)
#include "furnishing_water_view.glsl"
layout(set = 2, binding = 0) uniform sampler2D opaque_color;
#endif

#ifdef NATIVE_SCENE_OCEAN_REFRACTION
layout(set = 2, binding = 3) uniform sampler2D interaction_height;
layout(set = 2, binding = 4) uniform sampler2D ocean_normal;
layout(set = 2, binding = 5) uniform sampler2D ocean_normal_ory;
layout(set = 2, binding = 6) uniform sampler2D ocean_base_normal;
layout(set = 2, binding = 7) uniform sampler2D ocean_base_indirect;
#endif

#ifdef NATIVE_SCENE_RIVER_WAVES
layout(set = 1, binding = 0) uniform sampler2D river_normal;
layout(set = 1, binding = 1) uniform sampler2D river_coarse_normal;
layout(set = 1, binding = 2, std140) uniform RiverWaveView {
    vec4 rows[4];
    vec4 transmission;
    vec4 day_fog;
    vec4 night_fog;
    vec4 fog_limits;
#ifdef NATIVE_SCENE_STOCK_WATER
    vec4 stock_water[9];
    vec4 stock_water_scene;
#endif
} river_waves;
#endif

#ifdef NATIVE_SCENE_STOCK_WATER
#include "stock_water.glsl"
#endif

#if defined(NATIVE_SCENE_OCEAN_REFRACTION) || defined(NATIVE_SCENE_RIVER_WAVES)
vec2 water_rotation(vec2 value, vec2 row) {
    return vec2(dot(value, vec2(row.x, -row.y)), dot(value, row.yx));
}

vec2 water_normal_uv(vec2 position, vec4 origin_scale, vec4 rotation) {
    return water_rotation(position - origin_scale.xy, rotation.xy) * origin_scale.zw;
}

vec2 water_normal_layer(sampler2D map, vec2 position, vec4 origin_scale, vec4 rotation) {
    vec2 uv = water_rotation(position - origin_scale.xy, rotation.xy) * origin_scale.zw;
    return water_rotation(texture(map, uv).xy, rotation.xy) * rotation.z;
}

vec2 refracted_water_uv(vec2 uv, float depth, vec2 slope) {
    // The original water materials cap the offset depth at 20 world units.
    vec2 offset = slope * (min(depth, 20.0) * 7.0) * view.inverse_extent;
    vec2 warped = clamp(uv + offset, 0.0, 1.0);
    float warped_depth = water_scene_thickness(warped, texture(opaque_depth, warped).r);
    return warped_depth >= 0.0 ? clamp(uv + offset * clamp(warped_depth / depth, 0.5, 1.0), 0.0, 1.0) : uv;
}
#endif

layout(location = 0) flat in vec4 instance_color;
layout(location = 3) in vec3 light_position;
layout(location = 4) flat in vec3 water_view;
#ifdef NATIVE_SCENE_STOCK_WATER
// The bent position for view vectors; light_position stays unbent for the stock lighting space.
layout(location = 6) in vec3 view_position;
#endif
#ifdef NATIVE_SCENE_OCEAN_REFRACTION
layout(location = 5) in vec3 ocean_uv_coverage;
#endif
layout(location = 0) out vec4 color;

#ifdef NATIVE_SCENE_WATER_FISH
layout(set = 0, binding = 0) uniform sampler2D fish_depth;

float fish_coverage() {
    // The fish pass contains the animated mesh at its evaluated depth. The
    // water reads that mask in screen space, so the fish cannot cover land.
    float depth = texelFetch(fish_depth, ivec2(gl_FragCoord.xy), 0).r;
    return depth < 1.0 && depth >= gl_FragCoord.z - 0.001 ? 0.72 : 0.0;
}
#endif

const vec3 luma_weights = vec3(0.2126, 0.7152, 0.0722);

#ifdef NATIVE_SCENE_STOCK_WATER
// The stock open sea (fa26b7e08e326558) refracts a half-resolution copy of the opaque scene (tcb_2C).
// A linear tap at the corner of four full-resolution texels is their 2x2 box average, which is one
// half-resolution texel; filtering four of them bilinearly reproduces the stock sample.
vec3 stock_sea_half_resolution(vec2 uv) {
    vec2 full = vec2(textureSize(opaque_color, 0));
    vec2 half_texel = uv * full * 0.5 - 0.5;
    vec2 base = floor(half_texel);
    vec2 weight = half_texel - base;
    vec2 corner = (base * 2.0 + 1.0) / full;
    vec2 step = 2.0 / full;
    vec3 a = texture(opaque_color, corner).rgb;
    vec3 b = texture(opaque_color, corner + vec2(step.x, 0.0)).rgb;
    vec3 c = texture(opaque_color, corner + vec2(0.0, step.y)).rgb;
    vec3 d = texture(opaque_color, corner + step).rgb;
    return mix(mix(a, b, weight.x), mix(c, d, weight.x), weight.y);
}
#endif

// World-space phase keeps independently published tiles continuous. Fade
// each wave when its projected period is too small to resolve.
vec3 ripple(vec2 position, vec2 frequency, float shift, float amplitude) {
    float phase = dot(position, frequency) + shift;
    float resolved = 1.0 - smoothstep(0.8, 2.8, fwidth(phase));
    return amplitude * resolved * vec3(frequency * cos(phase), sin(phase));
}

vec3 waterfall_light(float time) {
    vec3 face = cross(dFdx(light_position), dFdy(light_position));
    float area = dot(face, face);
    vec3 normal = area > 1e-10 ? face * inversesqrt(area) : vec3(0.0, 1.0, 0.0);
    if (dot(normal, water_view) < 0.0)
        normal = -normal;

    // Width runs along the authored face. The vertical phase descends in world
    // space and stays continuous across neighboring waterfall tiles.
    vec2 across = vec2(normal.z, -normal.x);
    float width = dot(across, across);
    across = width > 0.01 ? across * inversesqrt(width) : vec2(1.0, 0.0);
    vec2 surface = vec2(dot(light_position.xz, across), light_position.y);
    float ribbons = ripple(surface, vec2(1.8, 0.24), 7.0 * time, 0.32).z +
                    ripple(surface, vec2(-0.53, 1.31), 41.0 * time, 0.13).z;
    float foam = smoothstep(0.09, 0.39, ribbons);
    vec3 water = display_to_linear(instance_color.rgb) * (0.88 + ribbons * 0.6);
    vec3 diffusion = material.lights.w == 0u ? vec3(0.9, 1.0, 1.1) : legacy_world_irradiance(normal);
    return mix(water, vec3(0.62, 0.82, 0.9), foam * 0.8) * diffusion;
}

#ifdef NATIVE_SCENE_OCEAN_REFRACTION
vec2 swimming_wake_slope() {
    vec2 uv = gl_FragCoord.xy * view.inverse_extent;
    vec2 dx = vec2(view.impact.x, 0.0), dy = vec2(0.0, view.impact.y);
    vec2 change = vec2(texture(interaction_height, uv + dx).r - texture(interaction_height, uv - dx).r,
                       texture(interaction_height, uv + dy).r - texture(interaction_height, uv - dy).r);
    // Convert the screen-space height differences to slopes on the water plane.
    vec2 east = dFdx(light_position.xz) * (2.0 * view.impact.x / view.inverse_extent.x);
    vec2 south = dFdy(light_position.xz) * (2.0 * view.impact.y / view.inverse_extent.y);
    float determinant = east.x * south.y - east.y * south.x;
    if (abs(determinant) <= 1e-6) return vec2(0.0);
    return clamp(vec2(south.y * change.x - east.y * change.y,
                      east.x * change.y - south.x * change.x) / determinant, -1.0, 1.0);
}

vec3 through_ocean(vec3 surface, vec2 gradient) {
    vec2 uv = gl_FragCoord.xy * view.inverse_extent;
    float scene_depth = texture(opaque_depth, uv).r;
    float depth = water_scene_thickness(uv, scene_depth);
    if (scene_depth >= 1.0 || depth <= 0.0)
        return surface;

    vec2 refracted = refracted_water_uv(uv, depth, -gradient);
    vec3 background = display_to_linear(texture(opaque_color, refracted).rgb);
    // The open-sea material uses const_color4 for transmission and a
    // squared depth fade across its authored water fog limits.
    vec3 transmitted = background * vec3(0.3, 0.89, 1.0);
    float fog = clamp((depth - 50.0) / (103.0 - 50.0), 0.0, 1.0);
    return surface + transmitted * (1.0 - fog * fog);
}
#endif

#ifdef NATIVE_SCENE_RIVER_WAVES
vec3 through_river(vec3 surface, vec3 normal) {
    vec2 uv = gl_FragCoord.xy * view.inverse_extent;
    float scene_depth = texture(opaque_depth, uv).r;
    float depth = water_scene_thickness(uv, scene_depth);
    if (scene_depth >= 1.0 || depth <= 0.0)
        return surface;

    vec2 refracted = refracted_water_uv(uv, depth, vec2(normal.x, -normal.z));
    float displaced_depth = texture(opaque_depth, refracted).r;
    float thickness = water_scene_thickness(refracted, displaced_depth);
    if (displaced_depth >= 1.0 || thickness < 0.0) {
        refracted = uv;
        thickness = depth;
    }
    vec3 under = display_to_linear(texture(opaque_color, refracted).rgb) * river_waves.transmission.rgb;
    vec4 limits = river_waves.fog_limits;
    float fog = clamp((thickness - limits.x) / (limits.y - limits.x), 0.0, 1.0) * limits.z;
    vec3 fog_color = mix(river_waves.day_fog.rgb, river_waves.night_fog.rgb, limits.w);
    vec3 transmitted = mix(under, fog_color, fog * fog);
    // The original surface adds transmitted scene color to its lighting contribution.
    return surface + transmitted;
}
#endif

#ifdef NATIVE_SCENE_STOCK_WATER
StockWaterMaterial stock_water_rows() {
#ifdef NATIVE_SCENE_RIVER_WAVES
#define STOCK_WATER_ROW(i) river_waves.stock_water[i]
#else
#define STOCK_WATER_ROW(i) view.stock_water[i]
#endif
    return StockWaterMaterial(STOCK_WATER_ROW(0), STOCK_WATER_ROW(1), STOCK_WATER_ROW(2), STOCK_WATER_ROW(3),
                              STOCK_WATER_ROW(4), STOCK_WATER_ROW(5), STOCK_WATER_ROW(6), STOCK_WATER_ROW(7),
                              STOCK_WATER_ROW(8));
#undef STOCK_WATER_ROW
}

// Stock open-sea crest weight (_487), set while the wave slopes are built.
float stock_water_crest = 0.0;

// Stock water: transmitted scene and deep-water fog beneath the Park_UBER surface lighting.
vec3 stock_water_radiance(vec3 normal) {
    StockWaterMaterial water = stock_water_rows();
    vec3 to_viewer = normalize(stock_scene.camera_position.xyz - view_position);
    vec2 uv = gl_FragCoord.xy * view.inverse_extent;
    float scene_depth = texture(opaque_depth, uv).r;
    float thickness = water_scene_thickness(uv, scene_depth);
    vec3 transmitted = vec3(0.0);
    // Behind the water is open sky or nothing: the depth fog reaches the deep color.
    float fog_thickness = 1.0e4;
    if (scene_depth < 1.0 && thickness > 0.0) {
        vec2 offset = stock_water_refraction_offset(water, normal, thickness, stock_water_drum_angle(light_position.z));
        vec2 warped = clamp(uv + offset, 0.0, 1.0);
        float warped_thickness = water_scene_thickness(warped, texture(opaque_depth, warped).r);
        vec2 refracted = warped_thickness >= 0.0
            ? clamp(uv + offset * clamp(warped_thickness / thickness, 0.5, 1.0), 0.0, 1.0) : uv;
        float refracted_depth = texture(opaque_depth, refracted).r;
        fog_thickness = refracted_depth < 1.0 ? max(water_scene_thickness(refracted, refracted_depth), 0.0) : 1.0e4;
        transmitted = stock_water_untone(stock_water_river(water) ? texture(opaque_color, refracted).rgb
                                                                   : stock_sea_half_resolution(refracted));
    }
    // Stock 911007845f398fde turns the surface normal with the drum bend, as Park surfaces do;
    // the view vector above already comes from the bent position.
    float drum_angle = stock_water_drum_angle(light_position.z);
    vec2 turned = vec2(cos(drum_angle) * normal.y - sin(drum_angle) * normal.z,
                       sin(drum_angle) * normal.y + cos(drum_angle) * normal.z);
    vec3 bent_normal = normalize(vec3(normal.x, mix(normal.yz, turned, stock_scene.drum_feature.z)));
    vec3 body = stock_water_body(water, bent_normal, transmitted, fog_thickness);
    if (!stock_water_river(water)) {
        // Stock takes the larger of the mask at this pixel and at its refracted pixel, so water also loses its
        // specular where the scene seen through it lies beneath the object.
        float seen = fog_thickness < 1.0e4 ? fog_thickness : 0.0;
        float ray = min(seen / max(dot(to_viewer, water_view), 0.2), 64.0);
        // Only the plan position matters: test the seen point at the water's height.
        vec3 seen_point = light_position - to_viewer * ray;
        stock_water_overhead_open = min(stock_water_open_sky(light_position),
                                        stock_water_open_sky(vec3(seen_point.x, light_position.y, seen_point.z)));
    }
    vec3 surface = stock_water_surface(water, bent_normal, to_viewer, light_position.z,
                                         stock_water_shadow(view_position));
    // The open sea adds its crest lit by the sun and const_color4 beneath the depth fog.
    vec3 radiance = body + surface + stock_water_crest * stock_scene.light_rgb.rgb * water.color4.rgb;
#ifdef NATIVE_SCENE_WATER_FISH
    radiance = mix(radiance, radiance * vec3(0.75, 0.39, 1.11), fish_coverage());
#endif
    return stock_water_finish(radiance, light_position, to_viewer);
}
#endif

void main() {
    if (material.water_kind == 3u) {
        color = vec4(linear_to_display(max(waterfall_light(material.water_phase), vec3(0.0))), instance_color.a);
        return;
    }
#ifdef NATIVE_SCENE_OCEAN_TRANSLUCENT
    const bool ocean = true;
#else
    bool ocean = material.water_kind == 2u;
#endif
    vec2 position = light_position.xz;
    float time = material.water_phase;
    vec3 wave;
    float normal_height = 1.0;
    if (ocean) {
#ifdef NATIVE_SCENE_OCEAN_REFRACTION
        if (view.ocean_waves[0].z > 0.0) {
            vec2 slopes = water_normal_layer(ocean_normal, position, view.ocean_waves[0], view.ocean_waves[1]) +
                          water_normal_layer(ocean_normal_ory, position, view.ocean_waves[2], view.ocean_waves[3]);
            if (view.ocean_base_controls.z > 0.0 && ocean_uv_coverage.z > 0.0) {
                vec2 uv = ocean_uv_coverage.xy;
                // The original indirection map places its signed red and green lanes in X and W.
                vec2 displacement = texture(ocean_base_indirect, uv).xy * (255.0 / 127.0) - (128.0 / 127.0);
                vec2 normal_uv = uv * view.ocean_base_uv.xy + view.ocean_base_uv.zw +
                                 displacement * view.ocean_base_controls.xy;
                float coverage = ocean_uv_coverage.z;
                vec2 coarse = texture(ocean_base_normal, normal_uv).xy * coverage;
                slopes = slopes * (1.0 - coverage) + coarse;
                normal_height = sqrt(max(0.0, 1.0 - dot(coarse, coarse)));
            }
            wave = vec3(-slopes.x, slopes.y, 0.0);
#ifdef NATIVE_SCENE_STOCK_WATER
            {
                // Stock fa26b7e08e326558 lights crests where both raw choppy samples are flat:
                // pow(prod(0.5 - 0.5 |slope|), Common[51].x) * Common[51].w with the captured 7.2 and 1.4e8.
                vec2 first = texture(ocean_normal, water_normal_uv(position, view.ocean_waves[0], view.ocean_waves[1])).xy;
                vec2 second = texture(ocean_normal_ory, water_normal_uv(position, view.ocean_waves[2], view.ocean_waves[3])).xy;
                vec4 flatness = fma(abs(vec4(first, second)), vec4(-0.5), vec4(0.5));
                stock_water_crest = clamp(pow(flatness.x * flatness.y * flatness.z * flatness.w, 7.2) * 1.4e8, 0.0, 1.0);
            }
#endif
        } else
#endif
        {
            wave = ripple(position, vec2(0.22, 0.43), -71.0 * time, 0.22) +
                   ripple(position, vec2(-0.46, 0.12), 53.0 * time, 0.13);
        }
    } else {
#ifdef NATIVE_SCENE_RIVER_WAVES
        vec2 slopes = water_normal_layer(river_normal, position, river_waves.rows[0], river_waves.rows[1]) +
                      water_normal_layer(river_coarse_normal, position, river_waves.rows[2], river_waves.rows[3]);
        wave = vec3(-slopes.x, slopes.y, 0.0);
#else
        wave = ripple(position, vec2(0.89, 0.37), -83.0 * time, 0.11) +
               ripple(position, vec2(-0.38, 1.12), 103.0 * time, 0.07);
#endif
    }
#ifdef NATIVE_SCENE_STOCK_WATER
    {
        // Stock wave slopes fade with radial depth below the scatter origin around the drum axis.
#ifdef NATIVE_SCENE_RIVER_WAVES
        vec4 scene_row = river_waves.stock_water_scene;
#else
        vec4 scene_row = view.stock_water_scene;
#endif
        if (scene_row.w > 0.0) {
            float shifted_z = light_position.z + stock_scene.drum_feature.y * stock_scene.drum_feature.z;
            float depth = length(scene_row.yz) - length(vec2(light_position.y, shifted_z));
            float fade = max(clamp(depth / scene_row.w, 0.0, 1.0), 1.0 - stock_scene.drum_feature.z);
            wave.xy *= fade;
#ifdef NATIVE_SCENE_OCEAN_REFRACTION
            // Crest band near the shore (Common[82] = 0.75, 10; Common[36].w = 5) plus the coverage term
            // (Common[34].w = 3.5), both captured outdoor values that are not streamed.
            float band = clamp(depth / 10.0, 0.0, 1.0) * (1.0 - clamp(depth / scene_row.w, 0.0, 1.0));
            band = clamp(clamp(band - 0.75, 0.0, 1.0) * 5.0, 0.0, stock_scene.drum_feature.z);
            stock_water_crest *= clamp(band + pow(clamp(ocean_uv_coverage.z, 0.0, 1.0), 3.5), 0.0, 1.0);
#endif
        }
    }
#endif
#ifdef NATIVE_SCENE_OCEAN_REFRACTION
    if (view.impact.w > 0.0) wave.xy += swimming_wake_slope();
#endif
    vec3 normal = normalize(vec3(-wave.x, normal_height, -wave.y));
#ifdef NATIVE_SCENE_STOCK_WATER
    {
#ifdef NATIVE_SCENE_OCEAN_TRANSLUCENT
        float stock_alpha = clamp(ocean_uv_coverage.z, 0.0, 1.0);
#else
        float stock_alpha = instance_color.a;
#endif
        color = vec4(linear_to_display(max(stock_water_radiance(normal), vec3(0.0))), stock_alpha);
        return;
    }
#endif
    vec3 up = vec3(0.0, 1.0, 0.0);
    bool lit = material.lights.w != 0u;
    vec3 illumination = lit ? legacy_world_irradiance(up) : vec3(0.9, 1.0, 1.1);
    float diffuse = dot(illumination, luma_weights);
    vec3 light = lit ? unpack_light_vector(material.lights.w) - 1.0 : normalize(vec3(-0.4, 0.8, 0.4));
    vec3 sky = lit ? legacy_light_color(material.lights.y, false) : vec3(0.07, 0.12, 0.18);

    // The water body scatters light with its own tint. The reflected lobe
    // carries the outdoor palette at a lower chroma than opaque lighting.
    vec3 body = display_to_linear(instance_color.rgb);
    if (!ocean)
        body = mix(body, dot(body, luma_weights) * vec3(0.60, 0.92, 1.10), 0.50);
    vec3 reflected = diffuse * vec3(0.15, 0.23, 0.28) + sky * 0.25;
    float grazing = 1.0 - clamp(dot(normal, water_view), 0.0, 1.0);
    float fresnel = 0.06 + 0.48 * pow(grazing, 3.0);
    float glint = pow(max(dot(normal, normalize(light + water_view + 1e-6 * up)), 0.0), 40.0);
    float ripple_light = 1.0 + 0.45 * wave.z + 0.42 * dot(normal.xz, normalize(vec2(0.7, -0.3)));
    vec3 highlight = diffuse * vec3(0.16, 0.19, 0.21) * glint;
    vec3 linear = mix(body * diffuse * ripple_light, reflected, fresnel) + highlight;
#ifdef NATIVE_SCENE_RIVER_WAVES
    linear = through_river(linear, normal);
#endif
#ifdef NATIVE_SCENE_WATER_FISH
    // The stock mask absorbs green and adds a slight blue tint relative to the lit water.
    linear = mix(linear, linear * vec3(0.75, 0.39, 1.11), fish_coverage());
#endif
#ifdef NATIVE_SCENE_OCEAN_REFRACTION
    linear = through_ocean(linear, wave.xy);
#endif
#ifdef NATIVE_SCENE_OCEAN_TRANSLUCENT
    float alpha = clamp(ocean_uv_coverage.z, 0.0, 1.0);
#else
    float alpha = instance_color.a;
#endif
    color = vec4(linear_to_display(max(linear, vec3(0.0))), alpha);
}
