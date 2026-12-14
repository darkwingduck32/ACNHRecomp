#pragma once

#include "../evaluated_environment_bank.h"

#include "../indoor_lighting.h"
#include "../indoor_surface_environment.h"
#include "../room_probe_scene.h"

namespace native_scene {

struct RoomProbeLightingControls {
    std::array<float, 3> atlas_rotation;
    float exposure, distance_scatter, horizon_probe_only, rim;
};

// VolumetricEffect's original Fog object stores authored alpha multiplied by
// evaluated intensity. The pass still has to identify which fog slot it uses.
template<class Reader>
std::optional<float> read_evaluated_dark_fog_strength(uint64_t base, const Reader& read) {
    const auto bank = read_evaluated_environment_bank(base, read);
    if (!bank) return {};
    const auto fog = bank->object(base + 0x4abd938, read);
    uint64_t type{};
    float strength{};
    if (!fog || !read(&type, fog, sizeof(type)) || type != base + 0x4a66c40 ||
        !read(&strength, fog + 0x194, sizeof(strength)) || !std::isfinite(strength) || strength < 0.f) return {};
    return strength;
}

// ACNH 3.0.3 packs these from the evaluated scene into Common[46].xyz,
// [17].z, [23].y, [55].x, and [76].w for the room cube writers.
template<class Reader>
std::optional<RoomProbeLightingControls> read_room_probe_lighting_controls(uint64_t scene, const Reader& read) {
    RoomProbeLightingControls controls{};
    if (!scene || !read(controls.atlas_rotation.data(), scene + 0x514, sizeof(controls.atlas_rotation)) ||
        !read(&controls.exposure, scene + 0x378, sizeof(float)) ||
        !read(&controls.distance_scatter, scene + 0x3c0, sizeof(float)) ||
        !read(&controls.horizon_probe_only, scene + 0x594, sizeof(float)) ||
        !read(&controls.rim, scene + 0x6d4, sizeof(float)) ||
        !finite_room_probe_values(controls.atlas_rotation) ||
        !finite_room_probe_values(std::array{controls.exposure, controls.distance_scatter, controls.horizon_probe_only,
                                            controls.rim})) return {};
    return controls;
}

// The probe owner supplies camera-dependent fog and the pass resource facts.
// Main-view occlusion and shadow resources must never stand in for those facts.
inline std::optional<RoomProbeSceneEnvironment> room_probe_lighting(
    const IndoorLighting& lighting, const IndoorSurfaceEnvironment& surface, const RoomProbeLightingControls& controls,
    float depth_fog, uint32_t pass_flags) {
    if (!valid_indoor_lighting(lighting) || !valid_indoor_surface_environment(surface)) return {};
    const auto& light = lighting.lights;
    const auto radiance = [](const auto& rgb, float intensity) -> RoomProbeOpaqueRow {
        return {rgb[0] * intensity, rgb[1] * intensity, rgb[2] * intensity, intensity};
    };
    const auto& [x, y, z] = light.direction;
    const auto& [rx, ry, rz] = controls.atlas_rotation;
    const auto& [material, compensation, occlusion, albedo] = surface.normal_and_bounce_controls;
    RoomProbeSceneEnvironment environment{
        .lighting = {
            radiance(light.sky_color, light.hemisphere_intensity), radiance(light.ground_color, light.hemisphere_intensity),
            radiance(light.direct_color, light.direct_intensity), {x, y, z, 0.f},
            {surface.probe_eye_gain[3], surface.probe_saturation, controls.exposure, material},
            surface.diffuse_controls, {albedo, occlusion, 0.f, 0.f}, {rx, ry, rz, 0.f},
        },
        .depth_fog = depth_fog, .distance_scatter = controls.distance_scatter, .direct_compensation = compensation,
        .horizon_probe_only = controls.horizon_probe_only, .rim_strength = controls.rim, .flags = pass_flags,
        .grass_controls = RoomProbeGrassControls{{surface.grass_u, surface.grass_v}, surface.season, surface.grass_edge_ratio},
    };
    return valid_room_probe_scene_environment(environment) ? std::optional{environment} : std::nullopt;
}

} // namespace native_scene
