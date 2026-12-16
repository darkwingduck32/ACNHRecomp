#pragma once

#include "furnishing_texture_motion.h"

#include "furnishing_flame.h"
#include "fountain_effects.h"
#include "plant_wind.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace native_scene {

struct ShorelineFoamClip;

struct DrumParameters {
    std::array<float, 4> wave;  // X frequency, X amplitude, Z frequency, Z amplitude.
    std::array<float, 4> drum;  // Angle, Z offset, intensity, radius base.
};

struct Texture {
    uint32_t width, height;
    std::vector<uint8_t> rgba;
    bool srgb{};
    bool clamp{};
    bool repeat_v{};
    bool bc5_signed{};  // rgba holds the original blocks in this format.
    // Authored levels below the base image, used by live ROMFS textures.
    std::vector<std::vector<uint8_t>> lower_mips;
    bool anisotropic_4x{};  // Authored 4x anisotropy.
    bool clamp_v{};  // Repeat U, clamp V and W.
    bool bc1{};  // rgba holds the original unsigned color blocks.
    bool bc7{};
    bool bc4{};  // rgba holds unsigned red blocks.
    bool operator==(const Texture&) const = default;
};

struct CameraFilter {
    uint32_t texture;
    uint32_t preset;
};

inline constexpr uint32_t max_snapshot_textures = 1024;

inline uint32_t texture_block_bytes(const Texture& texture) {
    return texture.bc5_signed || texture.bc7 ? 16 : (texture.bc1 || texture.bc4) ? 8 : 0;
}

inline bool valid_texture_encoding(const Texture& texture) {
    const unsigned encodings = unsigned(texture.bc1) + unsigned(texture.bc4) + unsigned(texture.bc5_signed) +
                               unsigned(texture.bc7);
    return encodings <= 1 && (!texture.srgb || !(texture.bc4 || texture.bc5_signed));
}

inline uint64_t texture_payload_bytes(const Texture& texture, uint64_t width, uint64_t height) {
    const auto block = texture_block_bytes(texture);
    return block ? ((width + 3) / 4) * ((height + 3) / 4) * block : width * height * 4;
}

inline uint64_t texture_payload_bytes(const Texture& texture) {
    return texture_payload_bytes(texture, texture.width, texture.height);
}

inline bool valid_texture_mips(const Texture& texture) {
    if (texture.lower_mips.empty()) return true;
    if (texture.lower_mips.size() >= std::bit_width(std::max(texture.width, texture.height)))
        return false;
    uint32_t level = 0;
    for (const auto& pixels : texture.lower_mips) {
        ++level;
        const auto width = std::max(1u, texture.width >> level);
        const auto height = std::max(1u, texture.height >> level);
        if (pixels.size() != texture_payload_bytes(texture, width, height)) return false;
    }
    return true;
}

inline size_t texture_storage_bytes(const Texture& texture) {
    size_t total = texture.rgba.size();
    for (const auto& pixels : texture.lower_mips) total += pixels.size();
    return total;
}

struct GrassTextures {
    uint32_t mix, gradient;
    std::optional<uint32_t> normal;
    bool operator==(const GrassTextures&) const = default;
};

struct FoliageTextures {
    uint32_t gray, gradient;
    std::optional<uint32_t> opacity;
    bool authored_shadow_mips{};
    bool operator==(const FoliageTextures&) const = default;
};

struct GrassParameters {
    std::array<float, 4> project_u, project_v;
    std::array<float, 4> uv0, uv1;  // Scale U/V and bias U/V.
    float season;
};

struct GrassEdgeParameters {
    uint32_t texture;
    std::array<float, 3> eye;
    float ratio;
};

inline bool valid_grass_textures(const GrassTextures& ids, std::span<const Texture> textures) {
    return ids.mix < textures.size() && ids.gradient < textures.size() &&
           !textures[ids.mix].srgb && !textures[ids.mix].clamp && !textures[ids.mix].bc5_signed &&
           textures[ids.gradient].srgb && textures[ids.gradient].clamp && !textures[ids.gradient].repeat_v &&
           !textures[ids.gradient].bc5_signed &&
           (!ids.normal || (*ids.normal < textures.size() && textures[*ids.normal].bc5_signed &&
                            !textures[*ids.normal].srgb && !textures[*ids.normal].clamp));
}

inline bool valid_foliage_textures(const FoliageTextures& ids, std::span<const Texture> textures) {
    const auto plain = [&](uint32_t id) {
        return id < textures.size() && !textures[id].srgb && !textures[id].clamp && !textures[id].bc5_signed;
    };
    if (ids.authored_shadow_mips) {
        if (!ids.opacity || *ids.opacity == ids.gray || !plain(*ids.opacity)) return false;
        const auto& opacity = textures[*ids.opacity];
        if (opacity.repeat_v || opacity.clamp_v || texture_block_bytes(opacity) || !opacity.anisotropic_4x ||
            opacity.lower_mips.empty() ||
            opacity.lower_mips.size() + 1 != std::bit_width(std::max(opacity.width, opacity.height)) ||
            !valid_texture_mips(opacity))
            return false;
    }
    return plain(ids.gray) && (!ids.opacity || plain(*ids.opacity)) && ids.gradient < textures.size() &&
           textures[ids.gradient].srgb && textures[ids.gradient].clamp &&
           !textures[ids.gradient].bc5_signed;
}

inline constexpr float no_foliage = -2;

inline bool valid_foliage_ordinate(float v, bool uses_foliage) {
    return uses_foliage ? -1 <= v && v <= 2 : v == no_foliage;
}

using BoneMatrix = std::array<float, 12>;
inline constexpr uint32_t max_bone_matrices = 65536;
inline constexpr uint32_t no_bone_palette = UINT32_MAX;

struct SkinInfluence {
    std::array<uint8_t, 4> joints;
    std::array<uint8_t, 4> weights;
    bool operator==(const SkinInfluence&) const = default;
};
static_assert(sizeof(SkinInfluence) == 8 && sizeof(BoneMatrix) == 48);

inline bool valid_influence(const SkinInfluence& influence, uint32_t joints) {
    uint32_t total = 0;
    for (std::size_t i = 0; i < influence.weights.size(); ++i) {
        const auto weight = influence.weights[i];
        if (weight && influence.joints[i] >= joints) return false;
        total += weight;
    }
    return total == 255;
}

inline bool valid_palette_offset(uint32_t offset, uint32_t joints, std::size_t matrices) {
    return joints ? joints <= matrices && offset <= matrices - joints : offset == no_bone_palette;
}

enum class WaterSurface : uint32_t { none, river, ocean, waterfall, ocean_translucent };

constexpr bool ocean_surface(WaterSurface water) {
    return water == WaterSurface::ocean || water == WaterSurface::ocean_translucent;
}

struct EmissiveMaterial {
    uint32_t mask;
    std::array<float, 4> static_uv;
    std::array<float, 3> glow;
    bool animated_mask{};
};

struct SurfaceEmissionEdge {
    uint32_t normal;
    float sharpness, intensity;
};

struct SurfaceEmission {
    uint32_t texture;
    std::array<float, 4> uv_transform;
    float intensity;
    bool fog_ignore;
    uint32_t shape = UINT32_MAX;
    std::optional<SurfaceEmissionEdge> edge;
    std::optional<std::array<float, 3>> alpha_mask_color;
    std::optional<uint32_t> opacity;
};

struct ParkGrazingDiffuse {
    std::array<float, 3> first_color, second_color;
    float exponent, output_gain;

    bool valid() const {
        const auto unit = [](float value) { return value >= 0.f && value <= 1.f; };
        return std::ranges::all_of(first_color, unit) && std::ranges::all_of(second_color, unit) &&
            std::isfinite(exponent) && exponent > 0.f && std::isfinite(output_gain * output_gain);
    }
};

// masked_hair: the player hair program (8e9a64af7390f043), cut out by vertex coverage, without edge light.
enum class ParkEquipmentProfile : uint8_t { opaque_tool, opaque_wearable, masked_wearable, masked_hair };

struct ParkEquipmentMaterial {
    ParkEquipmentProfile profile;
    float edge_width{}, edge_coordinate_brightness{}, edge_specular_width{}, edge_specular_intensity{};
};

// Authored Park material maps use scene-local texture IDs until upload.
struct ParkSurfaceMaterial {
    struct IndoorSkylight {
        uint32_t texture;
        std::array<float, 4> uv;
    };

    uint32_t albedo, normal, mix, roughness_channel;
    float dielectric_f0, ambient;
    std::optional<ParkGrazingDiffuse> grazing_diffuse;
    std::optional<float> probe_roughness_floor;
    std::optional<float> indoor_roughness_scale;
    bool indoor_probe_required{};
    std::optional<ParkEquipmentMaterial> equipment;
    std::optional<uint32_t> opacity;
    std::optional<float> indoor_environment_intensity;
    std::optional<IndoorSkylight> indoor_skylight;
    bool indoor_light_mask{};
    // Park exterior emission (bc449fbb2be39f27): the emission map times material_emission_intensity.
    std::optional<uint32_t> emission;
    float emission_intensity{};
    // The emission comes from the mesh's surface emission entry (intensity, UV, edge and motion) per draw.
    bool indexed_emission{};
    // Park TEV albedo tint: albedo times mix(c14, c13, mask), from a BC4 mask (8fd3c4f2e0249eda) or
    // vertex red (80026a8fbed1b81a) when mask is empty. The instance color supplies the live slot
    // (field_material_tint.h), c13 when live_c13 and c14 otherwise; fixed is the other, authored slot.
    struct Tint {
        std::optional<uint32_t> mask;
        std::array<float, 3> fixed;
        bool live_c13{};
    };
    std::optional<Tint> tint;
};

struct ParkGrassMaterial {
    uint32_t normal, mix, gradation, edge_gradation;
    std::array<std::array<float, 4>, 2> uv_transform;  // Scale U/V and bias U/V after the room projection.
    float edge_exponent, normal_bias, dielectric_f0, metalness, environment_response, inside_ao_multiply;
    float edge_width, edge_specular_width, edge_specular_intensity;
};

struct ResidentFaceMaterial {
    uint32_t albedo, mix, normal;
    std::array<float, 3> skin, rim, iris;
    bool eye;
};

struct HouseEntranceMaterial {
    std::array<std::array<float, 4>, 5> colors;
    std::array<float, 4> fill_color;
    float fill_ratio, emission, force_alpha, prepass_alpha;

    bool operator==(const HouseEntranceMaterial&) const = default;
};

struct HouseWindowMaterial {
    std::array<std::array<float, 4>, 4> emission_colors;
    std::array<float, 4> emission_uv;
    std::array<float, 4> controls;  // Emission intensity, parallax shift, Fresnel reflectance, reserved.
};
static_assert(sizeof(HouseWindowMaterial) == 96);

struct FurnishingWaterMaterial {
    uint32_t second_normal;
    std::optional<uint32_t> fog_ramp;
    std::array<float, 3> transmission, fog_color;
    float fog_start, fog_end, fog_alpha, fog_ramp_position;
};

// Authored Park_UBER water rows in the order the stock material block uses them:
// const_color0..4 (Material[13..17]), const_float0..3 and 4..7 (Material[18..19]),
// then roughness, Fresnel offset, fog start and limit depths, and the fog limit alpha.
struct StockWaterMaterial {
    std::array<std::array<float, 4>, 9> rows{};
};

struct InlandRiverSurface {
    std::array<Texture, 2> normals;
    std::array<float, 3> transmission, day_fog, night_fog;
    float fog_start, fog_end, fog_alpha;
    std::optional<StockWaterMaterial> stock_water{};
};

struct RiverbedMaterial {
    uint32_t normal, mix, bed, gray;
    // Each row contains field U/V coefficients and bias. The fourth component is padding.
    std::array<std::array<float, 4>, 2> gray_uv, bed_uv;
    std::array<float, 3> tint;
    float roughness;
};

struct WaterfallMaterial {
    uint32_t normal{}, specular{};
    std::array<std::array<float, 4>, 3> uv{};
    std::array<float, 4> optics{};  // Indirect scale U/V, roughness, Fresnel reflectance.
    std::array<float, 4> tone{};
    std::array<float, 4> deep_color{}, edge_color{}, foam_color{};
};

struct MuseumWaterMaterial {
    uint32_t second_normal;
    std::array<float, 4> color0, color1;
    std::array<float, 6> uv0, uv1;
    float refraction, normal_base_gain, normal_second_gain, fog_start, fog_end, fog_alpha, roughness;
    float fresnel_power, fresnel_scale, specular_lod, coverage_multiplier;
};

struct WispMaterial {
    uint32_t normal;
    std::optional<uint32_t> occlusion;
    std::array<float, 3> emission, subtract;
    float rim_power, intensity;
};

struct WispFlameMaterial {
    uint32_t pattern, gradation;
};

enum class FurnishingImpact { none, ring, splash, wake, wake_additive };
constexpr bool water_impact_height(FurnishingImpact impact) {
    return impact == FurnishingImpact::ring || impact == FurnishingImpact::wake ||
           impact == FurnishingImpact::wake_additive;
}
enum class ReactionWind { ribbon, wisp };

enum class ParticleSurfaceMode { layer_mix, warped_mask, optical_sprite, leaf, leaf_palette, river_ripple, fire_smoke,
                                 swimming_sheet, swimming_foam, water_spray, field_burst, shovel_stamp, shovel_dust,
                                 shovel_clump, shovel_palette_clump, shovel_refill_contact, fire_ignition, watering_damp,
                                 mapped_field_burst };

struct ParticleSurfaceMaterial {
    ParticleSurfaceMode mode;
    uint32_t secondary_texture;
    std::optional<uint32_t> mask_texture;  // The season palette for leaf_palette.
    float incidence_floor{};  // Authored minimum sun incidence of lit emitters (resource + 0xb34).
};

struct ViewGlassMaterial {
    uint32_t normal;
    float exponent, gain, alpha_scale;
};

struct FurnishingGradientMaterial {
    uint32_t normal, mix;
    std::array<float, 2> indirect_scale;
    float row, mix_blue_scale;
    float emission_u_scale, emission_exponent, diffuse_probe_gain, emission_intensity;
};

struct SoftDepthMaterial {
    float fade_range;
    float alpha_reference;
    bool optical_density{};
    std::optional<HouseEntranceMaterial> house_entrance;
    float palette_terminal{-1.f};  // Optical density palette's final gray, blended by instance RGB.
    bool unlit_pigment{};
    bool water_droplet{};
    float fade_start{};
    std::optional<float> fresnel_alpha_bias;
    bool square_depth_fade{};
    std::optional<furnishing_flame::Style> flame;
    bool chimney_smoke{};
    bool near_surface{};
    bool multiply_tint{};
    bool hdr_optical_density{};
    float surface_cutoff{};
    std::optional<std::array<float, 3>> normal_billboard_shadow;
    bool furnishing_flow{};
    bool furnishing_shutoff{};
    std::optional<fountain_effects::Layer> fountain;
    FurnishingImpact furnishing_impact{};
    bool furnishing_steam{};
    std::optional<ReactionWind> reaction_wind;
    std::optional<float> oops_star_depth_bias;
    bool love_glow{};
    std::optional<float> sleep_bubble_warp;
    std::optional<WispFlameMaterial> wisp_flame;
    std::optional<ParticleSurfaceMaterial> particle_surface;
    std::optional<ViewGlassMaterial> view_glass;
    bool rain_streak{};
    bool surface_splash{};
};

struct Mesh {
    std::vector<std::array<float, 3>> positions;
    std::vector<uint32_t> indices;
    std::vector<std::array<float, 2>> texcoords;
    std::optional<uint32_t> texture;
    std::optional<float> alpha_cutoff;
    std::vector<SkinInfluence> skin;
    uint32_t joint_count{};
    std::optional<GrassTextures> grass;
    std::optional<FoliageTextures> foliage;
    WaterSurface water{};
    bool alpha_blend{};
    std::vector<float> vertex_coverage;
    bool front_faces_only{};
    std::optional<EmissiveMaterial> emissive;
    bool rigid_wave{};
    std::optional<SurfaceEmission> surface_emission;
    std::vector<std::array<float, 3>> surface_normals;
    std::vector<std::array<float, 4>> surface_tangents;
    std::optional<ResidentFaceMaterial> resident_face;
    std::optional<SoftDepthMaterial> soft_depth;
    std::optional<HouseWindowMaterial> house_window;
    uint32_t house_window_shape = UINT32_MAX;
    bool room_environment{};
    float aquarium_back_reflectance{};
    bool water_mask{};
    std::optional<ParkGrassMaterial> park_grass;
    std::optional<MuseumWaterMaterial> museum_water;
    std::optional<WaterfallMaterial> waterfall;
    std::optional<RiverbedMaterial> riverbed;
    std::optional<FurnishingWaterMaterial> furnishing_water;
    bool seabed{};
    // Submerged shoreline rock binds its own albedo; its stock program samples the island
    // seabed mask (the seabed section's texture) here.
    std::optional<uint32_t> seabed_mask;
    std::optional<WispMaterial> wisp;
    std::optional<ParkSurfaceMaterial> park_surface;
    uint32_t animated_texture_shape = UINT32_MAX;
    bool animated_texture_unbound{};
    uint32_t furnishing_shape = UINT32_MAX;
    FurnishingUvMotion furnishing_uv{FurnishingUvMotion::none};
    std::optional<uint32_t> furnishing_opacity;
    std::optional<FurnishingGradientMaterial> furnishing_gradient;
    bool casts_directional_shadow{true};
    bool directional_shadow_only{};
    bool directional_shadow_fallback{};
    struct ShorelineFoam {
        std::optional<uint32_t> indirection, origin, normal;
        std::array<float, 4> factors{};
        std::array<float, 3> translation_base{}, translation_scale{};
        std::shared_ptr<const ShorelineFoamClip> clip;
        bool wave{};
    };
    struct ShorelineFoamVertex {
        std::array<float, 3> indirection_uv_and_blend;
        std::array<float, 4> origin_uv_and_indirect_scale;
    };
    std::optional<ShorelineFoam> shoreline_foam;
    std::vector<ShorelineFoamVertex> shoreline_foam_vertices;
    std::vector<std::array<uint8_t, 4>> vertex_colors;
    std::vector<std::array<uint16_t, 2>> indoor_light_uv;
    std::optional<float> underwater_particle_ceiling;
    struct UnderwaterRing {
        uint32_t detail_texture;
        bool shore_cutout{};
    };
    std::optional<UnderwaterRing> underwater_ring;
    std::optional<PlantWindMesh> plant_wind;
    struct FieldGrass {
        std::vector<float> pin;
        bool retract_height;
    };
    std::optional<FieldGrass> field_grass;
};

inline void discard_park_surface(Mesh& mesh) {
    mesh.park_surface.reset();
    mesh.surface_normals.clear();
    mesh.surface_tangents.clear();
}

inline uint32_t surface_emission_shape(const Mesh& mesh) {
    if (mesh.surface_emission) return mesh.surface_emission->shape;
    return mesh.house_window ? mesh.house_window_shape : UINT32_MAX;
}

inline bool valid_vertex_coverage(const Mesh& mesh) {
    if (mesh.waterfall) return mesh.vertex_coverage.empty(); // The original vertex color carries opacity.
    const bool shovel_stamp = mesh.soft_depth && mesh.soft_depth->particle_surface &&
        mesh.soft_depth->particle_surface->mode == ParticleSurfaceMode::shovel_stamp;
    if (shovel_stamp || mesh.water == WaterSurface::ocean_translucent || mesh.shoreline_foam ||
        (mesh.water == WaterSurface::ocean && !mesh.vertex_coverage.empty()))
        return mesh.vertex_coverage.size() == mesh.positions.size() &&
               std::ranges::all_of(mesh.vertex_coverage, [](float value) { return value >= 0.f && value <= 1.f; });
    if (mesh.vertex_coverage.empty()) return !mesh.front_faces_only || mesh.foliage.has_value() || mesh.museum_water.has_value() || mesh.park_grass.has_value();
    const bool particle_coverage = mesh.soft_depth &&
        (mesh.soft_depth->furnishing_flow || mesh.soft_depth->furnishing_impact == FurnishingImpact::splash ||
         mesh.soft_depth->furnishing_impact == FurnishingImpact::wake ||
         mesh.soft_depth->reaction_wind == ReactionWind::wisp);
    if (!mesh.texture || (!mesh.alpha_cutoff && !particle_coverage) || mesh.vertex_coverage.size() != mesh.positions.size()) return false;
    for (float value : mesh.vertex_coverage)
        if (!(value >= 0 && value <= 4)) return false;
    return true;
}

inline bool valid_alpha_blend_mesh(const Mesh& mesh) {
    return !mesh.alpha_blend || (mesh.texture && !mesh.alpha_cutoff && !mesh.grass && !mesh.foliage &&
                                 mesh.water == WaterSurface::none);
}

inline bool valid_water_mesh(const Mesh& mesh) {
    if (mesh.water_mask)
        return mesh.water == WaterSurface::none && !mesh.texture && !mesh.alpha_cutoff && !mesh.grass &&
               !mesh.foliage && !mesh.alpha_blend && mesh.joint_count && mesh.rigid_wave && !mesh.emissive &&
               !mesh.surface_emission && !mesh.resident_face && !mesh.soft_depth && !mesh.house_window &&
               !mesh.room_environment;
    return mesh.water == WaterSurface::none ||
           ((mesh.water == WaterSurface::river || ocean_surface(mesh.water) ||
             mesh.water == WaterSurface::waterfall) &&
            !mesh.texture && !mesh.alpha_cutoff && !mesh.grass && !mesh.foliage && !mesh.joint_count);
}

struct Instance {
    uint32_t mesh;
    std::array<float, 4> rgba;
    std::array<float, 12> model;
    uint32_t palette_offset{no_bone_palette};
    float foliage_v = no_foliage;
    std::array<float, 4> plant_wind{};
};

struct Sprite {
    uint32_t texture;
    std::array<float, 4> rect, uv, rgba;
};
inline constexpr uint32_t max_sprites = 4096;
static_assert(sizeof(Sprite) == 52);

inline bool valid_sprite(const Sprite& sprite, std::size_t textures) {
    const auto valid_rect = [](const std::array<float, 4>& rect) {
        return 0 <= rect[0] && rect[0] < rect[2] && rect[2] <= 1 &&
               0 <= rect[1] && rect[1] < rect[3] && rect[3] <= 1;
    };
    if (sprite.texture >= textures || !valid_rect(sprite.rect) || !valid_rect(sprite.uv)) return false;
    for (float color : sprite.rgba)
        if (!(0 <= color && color <= 1)) return false;
    return true;
}

struct OceanBaseWave {
    std::array<uint32_t, 2> textures;
    std::array<float, 4> normal_uv;
    std::array<float, 2> indirect_scale;
    float translation_v;
    std::shared_ptr<const ShorelineFoamClip> clip;
};

struct Scene {
    uint32_t width, height;
    std::array<float, 16> view_projection;
    std::vector<Mesh> meshes;
    std::vector<Instance> instances;
    std::vector<Texture> textures;
    std::optional<DrumParameters> drum;
    std::vector<BoneMatrix> bone_palette;
    std::optional<GrassParameters> grass;
    std::vector<Sprite> sprites;
    std::optional<GrassEdgeParameters> grass_edge;
    std::optional<std::array<uint32_t, 2>> ocean_normal_maps{};
    std::optional<OceanBaseWave> ocean_base_wave{};
    std::optional<StockWaterMaterial> ocean_stock_water{};
};

Scene load_snapshot(const std::filesystem::path& path);

}  // namespace native_scene
