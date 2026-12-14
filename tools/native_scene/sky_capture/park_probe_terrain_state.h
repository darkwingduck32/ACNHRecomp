#pragma once

#include "../house_capture/entrance_environment.h"
#include "../outdoor_lighting.h"
#include "park_probe_atmosphere.h"
#include "park_probe_surface.h"
#include "park_probe_terrain.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <optional>
#include <span>

namespace native_scene {

struct ParkProbeTerrainInputs {
    const std::optional<ParkSkyAtmosphere>& sky;
    const std::optional<ParkProbeSkyState>& probe;
    const std::optional<ParkProbeSurfaceState>& surface;
    const std::optional<OutdoorLighting>& lighting;
    const std::optional<GrassParameters>& grass;
    const std::optional<DrumParameters>& deformation;
    const std::optional<HouseEntranceEnvironment>& entrance;
    std::optional<ParkGroundLight> ground_light{};
};

namespace park_probe_terrain_state {

using Row = ParkProbeTerrainRow;

// Both original terrain fragments carry the same 72 bytes of shader literals.
inline constexpr auto fragment_literals = std::bit_cast<std::array<Row, 5>>(std::array<uint32_t, 20>{
    0xbde38e39, 0x3f800000, 0x3f666666, 0x3eb33333, 0x3f733333, 0x33d6bf95, 0xbc996e30, 0xbe593484,
    0x3fc90da4, 0x40490fdb, 0x3f162c23, 0x3dea7371, 0xbf333333, 0x3ea2f983, 0xc0490fdb, 0x3f73cf3d,
    0xbff33333, 0x3d4e633d, 0, 0});

inline bool finite(const auto& values) {
    return std::ranges::all_of(values, [](float value) { return std::isfinite(value); });
}

inline bool valid_material(const ProbeTerrainMaterial& material) {
    return material.dielectric_f0 >= 0.f && material.dielectric_f0 <= 1.f &&
           material.metalness >= 0.f && material.metalness <= 1.f;
}

inline void set_uv(std::span<Row, 2> rows, const Row& scale_bias) {
    rows[0] = {scale_bias[0], 0.f, 0.f, scale_bias[1]};
    rows[1] = {scale_bias[2], scale_bias[3], 0.f, 0.f};
}

inline void write_material(std::span<Row, 30> material, const ProbeTerrainMaterial& source) {
    material[7][3] = source.dielectric_f0;
    material[8][0] = source.metalness;
    // Authored FldEnvMap material parameters at the offsets reflected by Park_UBER.
    material[23][3] = 1.f;
    material[27] = {1.f, 1.f, 1.f, 1.f};
    material[29] = {1.f, 1.f, 1.f, 1.f};
}

}  // namespace park_probe_terrain_state

// Uses the same evaluated scene state and face convention as the cube atmosphere.
// The renderer supplies the previous atlas and the neutral ground, occlusion,
// shadow and clustered-light bindings used by the terrain probe witness.
inline std::optional<ParkProbeTerrainDraw> make_park_probe_terrain_draw(
    uint32_t layer, const ParkProbeTerrainInputs& inputs, const ProbeTerrainAsset& asset) {
    using namespace park_probe_terrain_state;
    const auto face = make_park_probe_atmosphere_face(layer, inputs.sky, inputs.probe);
    if (!face || !inputs.surface || !inputs.lighting || !inputs.grass || !inputs.deformation || !inputs.entrance ||
        !valid_outdoor_lighting(*inputs.lighting) || !valid_house_entrance_environment(*inputs.entrance) ||
        !valid_material(asset.cliff.material) || !valid_material(asset.grass.material) ||
        !(asset.grass.edge_exponent > 0.f && asset.grass.edge_exponent <= 16.f) ||
        !(asset.grass.normal_bias >= 0.f && asset.grass.normal_bias <= 1.f) ||
        !finite(asset.grass.uv_transform[0]) || !finite(asset.grass.uv_transform[1]))
        return std::nullopt;

    const auto& sky = *inputs.sky;
    const auto& probe = *inputs.probe;
    const auto& light = *inputs.lighting;
    const auto& grass = *inputs.grass;
    const auto& deformation = *inputs.deformation;
    const auto& entrance = *inputs.entrance;
    if (!finite(grass.project_u) || !finite(grass.project_v) || !(grass.season >= 0.f && grass.season <= 1.f) ||
        !finite(deformation.wave) || !finite(deformation.drum))
        return std::nullopt;

    ParkProbeTerrainDraw result{};
    auto& cliff = result[0];
    auto fragment = std::span(cliff.fragment);
    auto context = fragment.subspan<5, 60>();
    auto environment = fragment.subspan<65, 24>();
    auto common = fragment.subspan<119, 88>();
    if (!write_park_probe_surface_common(*inputs.surface, common))
        return std::nullopt;
    std::ranges::copy(fragment_literals, fragment.begin());
    fragment[207][0] = 1.f;

    const auto negate = [](const Row& row) -> Row { return {-row[0], -row[1], -row[2], -row[3]}; };
    context[0] = face->clip_from_world[0];
    context[1] = negate(face->clip_from_world[1]);
    context[2] = negate(face->clip_from_world[3]);
    constexpr float near_clip = 1.f, far_clip = 10000.f;
    constexpr float clip_scale = -(far_clip + near_clip) / (far_clip - near_clip);
    constexpr float clip_bias = -2.f * near_clip * far_clip / (far_clip - near_clip);
    context[7] = {1.f, 0.f, 0.f, 0.f};
    context[8] = {0.f, 1.f, 0.f, 0.f};
    context[9] = {0.f, 0.f, clip_scale, clip_bias};
    context[10] = {0.f, 0.f, -1.f, 0.f};

    const auto& [r, g, b, _] = light.direct_color;
    environment[5] = {r * light.direct_intensity, g * light.direct_intensity, b * light.direct_intensity, sky.light[3]};
    environment[10] = entrance.dark_fog_color;
    environment[11] = entrance.dark_fog_plane;
    environment[12][0] = entrance.fog_controls[0];
    environment[23] = {light.direction[0], light.direction[1], light.direction[2], 0.f};

    common[10] = sky.scatter.sun_direction;
    common[16] = {probe.eye[0], probe.eye[1], probe.eye[2], probe.material_probe_gain};
    common[17][1] = probe.sky_scatter_gain;
    common[18][3] = sky.light[3];
    common[19] = {environment[5][0], environment[5][1], environment[5][2], 1.f};
    common[20][1] = entrance.scatter_range[0];
    common[20][2] = entrance.scatter_range[1];
    common[21] = sky.lobes;
    common[22][0] = sky.exposure[0];
    common[23][1] = sky.exposure[1];
    common[40] = grass.project_u;
    common[41] = grass.project_v;
    common[45] = deformation.wave;
    common[46] = {deformation.drum[0], deformation.drum[1], deformation.drum[2], 0.f};
    common[55][1] = grass.season;
    // Local lights and probe shadows are absent from the live binding. Keep the
    // remaining visibility division finite and disable the unrouted surface lobe
    // while keeping its two power exponents positive.
    common[66][2] = 1.f;
    common[75][1] = 1.f;
    common[76][1] = 1.f;
    common[76][2] = 1.f;

    auto vertex = std::span(cliff.vertex);
    vertex[0] = context[7];
    vertex[1] = context[8];
    vertex[2] = {0.f, 0.f, 1.f, 0.f};
    std::ranges::copy(context.first<3>(), vertex.begin() + 3);
    std::ranges::copy(context.subspan<7, 4>(), vertex.begin() + 6);
    vertex[10] = {probe.eye[0], probe.eye[1], probe.eye[2], 0.f};
    vertex[11] = common[45];
    vertex[12] = common[46];
    vertex[13] = common[40];
    vertex[14] = common[41];
    constexpr Row identity_uv{1.f, 1.f, 0.f, 0.f};
    set_uv(vertex.subspan<15, 2>(), identity_uv);
    set_uv(vertex.subspan<17, 2>(), identity_uv);
    vertex[19] = common[56];
    vertex[20] = common[57];
    vertex[21] = {environment[5][0], environment[5][1], environment[5][2], common[17][2]};
    vertex[22] = environment[10];
    vertex[23] = environment[11];
    vertex[24] = {environment[12][0], environment[23][1], 0.f, 0.f};

    result[1] = cliff;
    write_material(fragment.subspan<89, 30>(), asset.cliff.material);
    auto& grass_draw = result[1];
    auto grass_vertex = std::span(grass_draw.vertex);
    set_uv(grass_vertex.subspan<15, 2>(), asset.grass.uv_transform[0]);
    set_uv(grass_vertex.subspan<17, 2>(), asset.grass.uv_transform[1]);
    auto grass_material = std::span(grass_draw.fragment).subspan<89, 30>();
    write_material(grass_material, asset.grass.material);
    grass_material[9][0] = 4.7f;
    grass_material[10][0] = 4.f;
    grass_material[10][1] = .015f;
    grass_material[18][1] = asset.grass.edge_exponent;
    grass_material[18][2] = asset.grass.normal_bias;
    return result;
}

}  // namespace native_scene
