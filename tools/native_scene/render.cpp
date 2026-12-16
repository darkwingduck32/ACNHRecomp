#include "render_vulkan.h"
#include "rigid_bounds.h"
#include "texture_upload_rows.h"
#include "game_asset.h"
#include "room_environment.h"
#include "sky_capture/home_room_probe_ranges.h"
#include "world_deformation.h"
#include "park_surface.h"
#include "sky_capture/park_probe_atlas.h"
#include "sky_capture/park_probe_cube.h"
#include "sky_capture/park_probe_cloud.h"
#include "sky_capture/park_probe_terrain_state.h"
#include "sky_capture/room_probe_cycle.h"
#include "sky_capture/room_probe_scene_cycle.h"
#include "room_probe_black_radiance.h"
#include "sky_capture/room_probe_opaque_draw.h"
#include "sky_capture/room_probe_proc_grass_draw.h"
#include "sky_capture/room_probe_grass_draw.h"
#include "sky_capture/room_probe_extended_profile.h"
#include "sky_capture/room_probe_cliff_fringe_state.h"
#include "sky_capture/room_probe_grass_xlu_state.h"
#include "sky_capture/room_probe_wall_foliage_draw.h"
#include "sky_capture/room_probe_opaque_textures.h"
#include "sky_capture/home_room_probe_cycle.h"

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <limits>
#include <map>
#include <numbers>
#include <span>
#include <stdexcept>
#include <string>
#include <tuple>
#include <variant>
#include <vector>

#include "park_surface_vert_spv.h"
#include "park_surface_skinned_vert_spv.h"
#include "park_surface_tint_vert_spv.h"
#include "park_surface_skinned_tint_vert_spv.h"
#include "park_surface_tint_frag_spv.h"
#include "park_surface_vertex_tint_vert_spv.h"
#include "park_surface_skinned_vertex_tint_vert_spv.h"
#include "park_surface_vertex_tint_frag_spv.h"
#include "park_surface_frag_spv.h"
#include "park_surface_wearable_frag_spv.h"
#include "park_surface_emissive_frag_spv.h"
#include "park_surface_indexed_emissive_frag_spv.h"
#include "park_surface_masked_wearable_frag_spv.h"
#include "park_surface_masked_hair_frag_spv.h"
#include "park_indoor_surface_frag_spv.h"
#include "park_indoor_skylight_frag_spv.h"
#include "park_indoor_skylight_vert_spv.h"
#include "park_indoor_light_mask_frag_spv.h"
#include "park_indoor_light_mask_vert_spv.h"
#include "room_probe_proxy_vert_spv.h"
#include "room_probe_proxy_frag_spv.h"
#include "room_probe_opaque_vert_spv.h"
#include "room_probe_opaque_frag_spv.h"
#include "room_probe_wall_vert_spv.h"
#include "room_probe_wall_frag_spv.h"
#include "room_probe_foliage_vert_spv.h"
#include "room_probe_foliage_frag_spv.h"
#include "room_probe_wood_fence_vert_spv.h"
#include "room_probe_wood_fence_frag_spv.h"
#include "room_probe_window_vert_spv.h"
#include "room_probe_window_frag_spv.h"
#include "room_probe_grass_vert_spv.h"
#include "room_probe_grass_frag_spv.h"
#include "room_probe_soil_road_vert_spv.h"
#include "room_probe_soil_road_frag_spv.h"
#include "room_probe_cliff_fringe_vert_spv.h"
#include "room_probe_cliff_fringe_frag_spv.h"
#include "room_probe_proc_grass_vert_spv.h"
#include "room_probe_proc_grass_frag_spv.h"
#include "room_probe_grass_xlu_vert_spv.h"
#include "room_probe_grass_xlu_frag_spv.h"
#include "room_probe_finish_vert_spv.h"
#include "room_probe_finish_wall_frag_spv.h"
#include "room_probe_finish_floor_frag_spv.h"
#include "home_room_probe_shell_vert_spv.h"
#include "home_room_probe_shell_frag_spv.h"
#include "terrain_frag_spv.h"
#include "terrain_foliage_frag_spv.h"
#include "terrain_foliage_vert_spv.h"
#include "plant_wind_textured_vert_spv.h"
#include "plant_wind_foliage_vert_spv.h"
#include "plant_wind_shadow_vert_spv.h"
#include "plant_wind_shadow_mask_vert_spv.h"
#include "field_grass_vert_spv.h"
#include "field_grass_shadow_vert_spv.h"
#include "field_grass_material_vert_spv.h"
#include "field_grass_material_edge_vert_spv.h"
#include "field_grass_receiver_vert_spv.h"
#include "field_grass_receiver_edge_vert_spv.h"
#include "terrain_skinned_foliage_vert_spv.h"
#include "emissive_frag_spv.h"
#include "surface_emission_frag_spv.h"
#include "surface_emission_cutout_frag_spv.h"
#include "surface_emission_edge_frag_spv.h"
#include "surface_emission_edge_skinned_vert_spv.h"
#include "surface_emission_edge_vert_spv.h"
#include "resident_face_frag_spv.h"
#include "soft_depth_frag_spv.h"
#include "view_glass_frag_spv.h"
#include "furnishing_gradient_frag_spv.h"
#include "depth_biased_particle_vert_spv.h"
#include "house_entrance_frag_spv.h"
#include "house_entrance_vert_spv.h"
#include "house_window_frag_spv.h"
#include "room_environment_frag_spv.h"
#include "terrain_grass_frag_spv.h"
#include "terrain_grass_detail_frag_spv.h"
#include "terrain_grass_edge_frag_spv.h"
#include "terrain_grass_edge_vert_spv.h"
#include "material_shadow_grass_vert_spv.h"
#include "material_shadow_grass_edge_vert_spv.h"
#include "material_shadow_grass_frag_spv.h"
#include "material_shadow_grass_detail_frag_spv.h"
#include "material_shadow_grass_edge_frag_spv.h"
#include "material_shadow_park_frag_spv.h"
#include "material_shadow_park_wearable_frag_spv.h"
#include "material_shadow_park_emissive_frag_spv.h"
#include "material_shadow_park_indexed_emissive_frag_spv.h"
#include "material_shadow_park_tint_frag_spv.h"
#include "material_shadow_park_vertex_tint_frag_spv.h"
#include "material_shadow_park_masked_wearable_frag_spv.h"
#include "material_shadow_park_masked_hair_frag_spv.h"
#include "water_surface_frag_spv.h"
#include "ocean_stock_frag_spv.h"
#include "ocean_fish_stock_frag_spv.h"
#include "ocean_translucent_stock_frag_spv.h"
#include "river_surface_stock_frag_spv.h"
#include "river_fish_stock_frag_spv.h"
#include "ocean_stock_shadow_frag_spv.h"
#include "ocean_fish_stock_shadow_frag_spv.h"
#include "ocean_translucent_stock_shadow_frag_spv.h"
#include "river_surface_stock_shadow_frag_spv.h"
#include "river_fish_stock_shadow_frag_spv.h"
#include "water_fish_frag_spv.h"
#include "river_fish_frag_spv.h"
#include "river_surface_frag_spv.h"
#include "seabed_frag_spv.h"
#include "seabed_stock_frag_spv.h"
#include "ocean_frag_spv.h"
#include "ocean_fish_frag_spv.h"
#include "ocean_translucent_frag_spv.h"
#include "ocean_surface_vert_spv.h"
#include "shoreline_foam_frag_spv.h"
#include "shoreline_foam_vert_spv.h"
#include "waterfall_frag_spv.h"
#include "waterfall_vert_spv.h"
#include "riverbed_frag_spv.h"
#include "riverbed_vert_spv.h"
#include "shoreline_foam_clip.h"
#include "park_grass_vert_spv.h"
#include "park_grass_frag_spv.h"
#include "museum_water_frag_spv.h"
#include "furnishing_water_frag_spv.h"
#include "furnishing_flow_frag_spv.h"
#include "fountain_jet_vert_spv.h"
#include "furnishing_ring_frag_spv.h"
#include "furnishing_splash_frag_spv.h"
#include "water_fish_depth_vert_spv.h"
#include "water_surface_vert_spv.h"
#include "terrain_grass_vert_spv.h"
#include "terrain_masked_frag_spv.h"
#include "furnishing_masked_frag_spv.h"
#include "terrain_skinned_vert_spv.h"
#include "terrain_textured_frag_spv.h"
#include "terrain_textured_vert_spv.h"
#include "wisp_depth_frag_spv.h"
#include "wisp_material_frag_spv.h"
#include "wisp_flame_vert_spv.h"
#include "wisp_flame_frag_spv.h"
#include "mapped_particle_frag_spv.h"
#include "underwater_ring_frag_spv.h"
#include "terrain_vert_spv.h"
#include "sprite_frag_spv.h"
#include "sprite_vert_spv.h"
#include "shadow_apply_frag_spv.h"
#include "camera_filter_frag_spv.h"
#include "hud_capture/camera_filter_atlas.h"
#include "shadow_apply_vert_spv.h"
#include "shadow_mask_frag_spv.h"
#include "shadow_rigid_vert_spv.h"
#include "shadow_rigid_mask_vert_spv.h"
#include "shadow_skin_vert_spv.h"
#include "shadow_skin_mask_vert_spv.h"
#include "sky_display_atlas_spv.h"
#include "sky_atmosphere_vert_spv.h"
#include "sky_atmosphere_frag_spv.h"
#include "park_probe_atmosphere_frag_spv.h"
#include "park_probe_terrain_vert_spv.h"
#include "park_probe_terrain_frag_spv.h"
#include "park_cloud_vert_spv.h"
#include "park_cloud_frag_spv.h"
#include "vr_moon_vert_spv.h"
#include "vr_moon_frag_spv.h"
#include "sky_tone_frag_spv.h"
#include "sky_tone_vert_spv.h"

namespace native_scene {
namespace {

using Clock = std::chrono::steady_clock;
constexpr VkFormat color_format = VK_FORMAT_R8G8B8A8_UNORM;
constexpr VkFormat depth_format = VK_FORMAT_D32_SFLOAT;
constexpr VkFormat material_shadow_depth_format = VK_FORMAT_D32_SFLOAT_S8_UINT;
constexpr VkImageUsageFlags color_usage(bool transfer_source) {
    return VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | (transfer_source ? VK_IMAGE_USAGE_TRANSFER_SRC_BIT : 0);
}
constexpr VkImageUsageFlags depth_usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
constexpr VkImageUsageFlags sampled_depth_usage = depth_usage | VK_IMAGE_USAGE_SAMPLED_BIT;
constexpr VkExtent2D shadow_extent{2048, 2048};
constexpr VkPipelineStageFlags depth_tests = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                                            VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
constexpr VkImageUsageFlags texture_usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
constexpr VkDeviceSize max_streamed_asset_bytes = 64ull << 20;
constexpr VkDeviceSize max_streamed_cache_bytes = 512ull << 20;
constexpr VkFormat texture_format(const Texture& texture) {
    if (texture.bc4) return VK_FORMAT_BC4_UNORM_BLOCK;
    if (texture.bc5_signed) return VK_FORMAT_BC5_SNORM_BLOCK;
    if (texture.bc1) return texture.srgb ? VK_FORMAT_BC1_RGBA_SRGB_BLOCK : VK_FORMAT_BC1_RGBA_UNORM_BLOCK;
    if (texture.bc7) return texture.srgb ? VK_FORMAT_BC7_SRGB_BLOCK : VK_FORMAT_BC7_UNORM_BLOCK;
    return texture.srgb ? VK_FORMAT_R8G8B8A8_SRGB : VK_FORMAT_R8G8B8A8_UNORM;
}
VkDeviceSize texture_offset(VkDeviceSize bytes, const Texture& texture) {
    if (const VkDeviceSize block = texture_block_bytes(texture)) return (bytes + block - 1) & ~(block - 1);
    return bytes;
}
constexpr VkMemoryPropertyFlags host_memory =
    VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;

void check(VkResult result, const char* operation) {
    if (result != VK_SUCCESS)
        throw std::runtime_error(std::string(operation) + " failed (" +
                                 std::to_string(result) + ")");
}

struct Buffer {
    VkBuffer handle{};
    VkDeviceMemory memory{};
};

struct Image {
    VkImage handle{};
    VkDeviceMemory memory{};
    VkImageView view{};
};

struct StreamedTextureKey {
    StreamedTextureDigest digest;
    uint32_t width, height;
    size_t lower_levels;
    VkFormat format;
    auto operator<=>(const StreamedTextureKey&) const = default;
};

StreamedTextureKey streamed_texture_key(const Texture& texture, const StreamedTextureDigest& digest) {
    return {digest, texture.width, texture.height, texture.lower_mips.size(), texture_format(texture)};
}

struct SkyAtmosphereDraw {
    std::array<float, 16> inverse_projection;
    ParkSkyAtmosphere parameters;
};
static_assert(sizeof(SkyAtmosphereDraw) == 208);

struct ParkCloudDraw {
    std::array<float, 16> camera;
    std::array<ParkCloudState::Row, 3> model;
    ParkCloudState::Row eye;
    std::array<ParkCloudState::Row, 6> uv;
    std::array<ParkCloudState::Row, 7> material;
    ParkCloudState::Row sun_shift, edge_tint, edge_direction, edge_controls;
    ParkCloudState::Row light, light_direction, scatter_color, scatter_exposure;
};
static_assert(sizeof(ParkCloudDraw) == 29 * 16);

struct VrMoonDraw {
    std::array<float, 16> camera;
    VrMoonState::Transform model;
    VrMoonState::Row eye;
    VrMoonState::Uv uv;
    VrMoonState::Row material, fill_color, light, light_direction, lobes, scatter;
};
static_assert(sizeof(VrMoonDraw) == 16 * 16);

using rigid_bounds::Bounds;
using rigid_bounds::Interval;
using rigid_bounds::WorldBounds;
using rigid_bounds::affine_bounds;
using rigid_bounds::bound_deformation;
using rigid_bounds::bounds_magnitude_limit;
using rigid_bounds::clip_planes;
using rigid_bounds::deformation_affects_bounds;
using rigid_bounds::extend_bounds;
using rigid_bounds::intersects_frustum;
using rigid_bounds::local_bounds;
using rigid_bounds::magnitude;
using rigid_bounds::prepare_deformation_bounds;
using rigid_bounds::scaled;
using rigid_bounds::sum;

struct JointRestBounds {
    uint32_t joint;
    Bounds bounds;
};

std::vector<JointRestBounds> joint_rest_bounds(const Mesh& mesh) {
    if (mesh.skin.empty()) return {};
    constexpr float inf = std::numeric_limits<float>::infinity();
    const Bounds empty{{inf, inf, inf}, {-inf, -inf, -inf}};
    std::vector<Bounds> by_joint(mesh.joint_count, empty);
    for (size_t vertex = 0; vertex < mesh.skin.size(); ++vertex) {
        const auto& skin = mesh.skin[vertex];
        for (size_t weight = 0; weight < skin.weights.size(); ++weight)
            if (skin.weights[weight])
                extend_bounds(by_joint[skin.joints[weight]], mesh.positions[vertex]);
    }
    std::vector<JointRestBounds> used;
    for (uint32_t joint = 0; joint < mesh.joint_count; ++joint)
        if (by_joint[joint].lo[0] <= by_joint[joint].hi[0]) used.push_back({joint, by_joint[joint]});
    return used;
}

struct CachedBounds {
    std::uint32_t mesh = UINT32_MAX;
    std::array<float, 12> model{};
    WorldBounds affine{};
    WorldBounds world{};
    bool visible{};
};

Interval fit_shadow_interval(Interval casters, Interval previous, uint32_t texels) {
    const double padding = std::max(0.01, (casters.hi - casters.lo) * 0.01);
    const Interval required{casters.lo - padding, casters.hi + padding};
    const double required_span = required.hi - required.lo;
    const double previous_span = previous.hi - previous.lo;
    const bool keep_scale = required_span * 2 >= previous_span;
    if (keep_scale && required.lo >= previous.lo && required.hi <= previous.hi)
        return previous;

    // Leave space for moving casters and anchor the new region to shadow texels.
    // Keep the old scale when a region only needs to move.
    const double padded_span = required_span * 1.125;
    const double span = keep_scale ? std::max(previous_span, padded_span) : padded_span;
    const double step = span / texels;
    const double center = std::round((required.lo + required.hi) * 0.5 / step) * step;
    return {center - span * 0.5, center + span * 0.5};
}

WorldBounds skin_world_bounds(std::span<const JointRestBounds> joints, std::span<const BoneMatrix> palette,
                              const Instance& instance) {
    constexpr double inf = std::numeric_limits<double>::infinity();
    if (joints.empty()) return {};
    std::array<double, 3> lo{inf, inf, inf}, hi{-inf, -inf, -inf}, magnitude{};
    for (const auto& rest : joints) {
        const auto joint = affine_bounds(rest.bounds, palette[rest.joint]);
        for (size_t axis = 0; axis < lo.size(); ++axis) {
            lo[axis] = std::min(lo[axis], joint.lo[axis]);
            hi[axis] = std::max(hi[axis], joint.hi[axis]);
            magnitude[axis] = std::max(magnitude[axis], joint.magnitude[axis]);
        }
    }
    if (std::ranges::max(magnitude) > bounds_magnitude_limit) return {};
    Bounds local{};
    // Positive normalized weights keep each posed vertex within the envelope
    // of its influencing joints. Pad before casting to float for the dot and blend.
    for (size_t axis = 0; axis < lo.size(); ++axis) {
        const double margin = 4e-6 * magnitude[axis] + 1e-6;
        local.lo[axis] = static_cast<float>(lo[axis] - margin);
        local.hi[axis] = static_cast<float>(hi[axis] + margin);
    }
    auto world = affine_bounds(local, instance.model);
    world.bounded = std::ranges::max(world.magnitude) <= bounds_magnitude_limit;
    return world;
}

struct SurfaceEmissionBinding {
    uint32_t texture, material, shape;
    uint32_t normal = UINT32_MAX;
    std::optional<uint32_t> opacity;
    VkDescriptorSet maps{};

    bool operator==(const SurfaceEmissionBinding&) const = default;
};

struct SurfaceEmissionDraw {
    uint32_t instance, material;
};

struct ResidentFaceBinding {
    uint32_t albedo, mix, normal, material;
    VkDescriptorSet maps{};
};

struct ParkSurfaceBinding {
    uint32_t albedo, normal, mix;
    float dielectric_f0;
    uint32_t grazing_profile;
    float probe_roughness_floor;
    VkDescriptorSet maps{};
    std::optional<float> indoor_roughness_scale;
    bool indoor_probe_required;
    std::optional<ParkEquipmentMaterial> equipment;
    std::optional<uint32_t> opacity;
    std::optional<float> indoor_environment_intensity;
    std::optional<ParkSurfaceMaterial::IndoorSkylight> indoor_skylight;
    bool indoor_light_mask{};
    std::optional<uint32_t> emission;
    float emission_intensity{};
    bool indexed_emission{};
    bool alpha_roughness{};  // An RGBA BC7 mix keeps roughness in alpha rather than blue.
    std::optional<ParkSurfaceMaterial::Tint> tint;

    bool wearable() const {
        return equipment && (equipment->profile == ParkEquipmentProfile::opaque_wearable ||
                             equipment->profile == ParkEquipmentProfile::masked_wearable ||
                             equipment->profile == ParkEquipmentProfile::masked_hair);
    }
    bool masked_hair() const {
        return equipment && equipment->profile == ParkEquipmentProfile::masked_hair;
    }
};

struct alignas(16) IndoorSurfaceScene {
    std::array<float, 4> eye, hemisphere_top, hemisphere_bottom, light_rgb, light_travel, room_controls;
    std::array<float, 4> probe_eye_gain, probe_controls;
    RoomShadeRows shade_rows{};
    std::array<float, 4> shade_falloff{}, shade_controls{};
    std::array<std::array<float, 4>, 2> grass_projection{};
    std::array<float, 4> grass_controls{}, feature_targets{}, grass_reflection_controls{};
};
static_assert(sizeof(IndoorSurfaceScene) == 288);

struct FurnishingGradientBinding {
    uint32_t mix, normal, material;
    VkDescriptorSet maps{};
};

struct MeshOffsets {
    std::int32_t first_vertex;
    std::uint32_t first_index;
    std::uint32_t index_count;
    std::optional<std::uint32_t> texture;
    std::optional<float> alpha_cutoff;
    std::uint32_t joint_count;
    std::optional<GrassTextures> grass;
    std::optional<FoliageTextures> foliage;
    WaterSurface water;
    bool alpha_blend;
    uint32_t geometry_batch{};
    bool front_faces_only{};
    std::optional<EmissiveMaterial> emissive;
    bool rigid_wave{};
    std::optional<SurfaceEmissionBinding> surface_emission;
    std::optional<ResidentFaceBinding> resident_face;
    std::optional<SoftDepthMaterial> soft_depth;
    std::optional<uint32_t> house_window;
    uint32_t surface_emission_shape = UINT32_MAX;
    bool room_environment{};
    bool water_mask{};
    std::optional<FurnishingWaterMaterial> furnishing_water;
    VkDescriptorSet furnishing_maps{};
    bool seabed{};
    std::optional<uint32_t> seabed_mask;
    std::optional<WispMaterial> wisp;
    VkDescriptorSet wisp_maps{};
    VkDescriptorSet particle_maps{};
    std::optional<ParkSurfaceBinding> park_surface;
    uint32_t animated_texture_shape = UINT32_MAX;
    std::optional<FurnishingGradientBinding> furnishing_gradient;
    bool casts_directional_shadow{true};
    bool directional_shadow_only{};
    bool directional_shadow_fallback{};
    VkDescriptorSet directional_shadow_opacity{};
    std::optional<MuseumWaterMaterial> museum_water;
    std::optional<ParkGrassMaterial> park_grass;
    VkDescriptorSet park_grass_set{};
    VkDescriptorSet museum_water_set{};
    std::optional<Mesh::ShorelineFoam> shoreline_foam;
    VkDescriptorSet shoreline_foam_maps{};
    std::optional<WaterfallMaterial> waterfall;
    VkDescriptorSet waterfall_maps{};
    std::optional<RiverbedMaterial> riverbed;
    VkDescriptorSet riverbed_maps{};
    std::optional<float> underwater_particle_ceiling;
    std::optional<Mesh::UnderwaterRing> underwater_ring;
    std::optional<PlantWindMaterial> plant_wind;
    std::optional<float> field_grass_height;
    FurnishingUvMotion furnishing_uv{FurnishingUvMotion::none};
    std::optional<uint32_t> furnishing_opacity;
};

void extend_field_grass_bounds(WorldBounds& bounds, const Instance& instance, float height) {
    if (!bounds.bounded) return;
    for (size_t axis = 0; axis < bounds.lo.size(); ++axis) {
        // Height retraction moves along the local Y basis. Bending moves at most one blade height in X and Y.
        const double margin = (std::abs(double(instance.model[4 * axis + 1])) + (axis < 2 ? 1.0 : 0.0)) * height;
        bounds.lo[axis] -= margin;
        bounds.hi[axis] += margin;
        bounds.magnitude[axis] += margin;
    }
}

bool casts_shadow(const MeshOffsets& mesh) {
    return mesh.casts_directional_shadow && mesh.water == WaterSurface::none && !mesh.water_mask && !mesh.furnishing_water && !mesh.museum_water &&
           !mesh.alpha_blend && !mesh.room_environment;
}

size_t plant_color_pipeline(const MeshOffsets& mesh) {
    return size_t(mesh.alpha_cutoff.has_value()) + 2 * size_t(mesh.foliage.has_value());
}

bool valid_directional_shadow_mesh(const Mesh& mesh) {
    return !mesh.directional_shadow_only ||
        (mesh.casts_directional_shadow && !mesh.directional_shadow_fallback && mesh.water == WaterSurface::none &&
         !mesh.water_mask && !mesh.furnishing_water && !mesh.museum_water && !mesh.alpha_blend && !mesh.room_environment &&
         !mesh.surface_emission && !mesh.house_window && !mesh.soft_depth);
}

using TexturedVertex = std::array<float, 3>;

bool valid_textured_vertex_colors(const Mesh& mesh) {
    if (mesh.waterfall || mesh.riverbed)
        return !mesh.joint_count && mesh.texture && !mesh.alpha_cutoff && mesh.alpha_blend == bool(mesh.waterfall) &&
               mesh.vertex_colors.size() == mesh.positions.size();
    const bool skylight = mesh.park_surface && mesh.park_surface->indoor_skylight;
    const bool light_mask = mesh.park_surface && mesh.park_surface->indoor_light_mask;
    if (light_mask)
        return !skylight && mesh.vertex_colors.empty() &&
               mesh.park_surface->indoor_environment_intensity && !mesh.joint_count && mesh.texture &&
               mesh.alpha_cutoff == 0.f && mesh.front_faces_only && mesh.indoor_light_uv.size() == mesh.positions.size() &&
               std::ranges::all_of(mesh.vertex_coverage, [](float value) { return value == 1.f; }) &&
               std::ranges::all_of(mesh.indoor_light_uv, [](const auto& coordinates) {
                   return std::ranges::none_of(coordinates, [](uint16_t value) { return (value & 0x7c00) == 0x7c00; });
               });
    if (!mesh.indoor_light_uv.empty()) return false;
    // A vertex-masked Park tint (80026a8fbed1b81a) reads vertex red as its TEV mask.
    if (mesh.park_surface && mesh.park_surface->tint && !mesh.park_surface->tint->mask)
        return !skylight && mesh.texture && mesh.vertex_colors.size() == mesh.positions.size();
    if (!skylight) return mesh.vertex_colors.empty();
    // The skylight packs the original vertex RGBA into the opaque fallback's unused coverage word.
    return mesh.park_surface->indoor_environment_intensity && !mesh.joint_count && mesh.texture &&
           mesh.alpha_cutoff == 0.f && mesh.front_faces_only && mesh.vertex_colors.size() == mesh.positions.size();
}

struct SurfaceBasis {
    std::array<float, 3> normal;
    std::array<float, 4> tangent;
};

// Foam has no normal or tangent stream. Its extra UVs use the same binding and stride.
static_assert(sizeof(Mesh::ShorelineFoamVertex) == sizeof(SurfaceBasis));
static_assert(offsetof(Mesh::ShorelineFoamVertex, origin_uv_and_indirect_scale) == offsetof(SurfaceBasis, tangent));

void upload_texcoords(std::byte* destination, const Mesh& mesh, size_t first, size_t count) {
    auto* uv = reinterpret_cast<TexturedVertex*>(destination);
    for (size_t i = first; i < first + count; ++i, ++uv) {
        if (mesh.field_grass) {
            *uv = {0.f, mesh.field_grass->retract_height ? 1.f : 0.f, mesh.field_grass->pin[i]};
            continue;
        }
        const auto coord = mesh.texcoords.empty() ? std::array<float, 2>{} : mesh.texcoords[i];
        *uv = {coord[0], coord[1], mesh.vertex_coverage.empty() ? 1.f : mesh.vertex_coverage[i]};
        if (!mesh.vertex_colors.empty())
            std::memcpy(&(*uv)[2], mesh.vertex_colors[i].data(), sizeof(float));
        if (!mesh.indoor_light_uv.empty())
            std::memcpy(&(*uv)[2], mesh.indoor_light_uv[i].data(), sizeof(float));
    }
}

void upload_texcoords(std::byte* destination, const Mesh& mesh) {
    upload_texcoords(destination, mesh, 0, mesh.positions.size());
}

bool needs_streamed_texcoords(const Mesh& mesh) {
    return mesh.texture || mesh.foliage || mesh.animated_texture_unbound || mesh.field_grass || ocean_surface(mesh.water);
}

bool needs_streamed_basis(const Mesh& mesh, bool park_surface) {
    return mesh.plant_wind || mesh.park_grass || park_surface || mesh.resident_face || mesh.furnishing_gradient || mesh.furnishing_water ||
           mesh.museum_water || mesh.wisp || mesh.waterfall || mesh.riverbed || (mesh.surface_emission && mesh.surface_emission->edge) ||
           (mesh.soft_depth && (mesh.soft_depth->view_glass || mesh.soft_depth->furnishing_flow ||
                                mesh.soft_depth->furnishing_impact == FurnishingImpact::splash));
}

struct StreamedGeometryLayout {
    VkDeviceSize uv_offset{}, skin_offset{}, surface_offset{}, index_offset{}, size{};
};

StreamedGeometryLayout streamed_geometry_layout(VkDeviceSize vertices, VkDeviceSize indices, bool skin, bool basis) {
    const auto uv = vertices * sizeof(std::array<float, 3>);
    const auto joints = uv + vertices * sizeof(TexturedVertex);
    const auto surface = joints + (skin ? vertices * sizeof(SkinInfluence) : 0);
    const auto index = surface + (basis ? vertices * sizeof(SurfaceBasis) : 0);
    return {uv, joints, surface, index, index + indices * sizeof(uint32_t)};
}

void upload_streamed_vertices(std::byte* data, const StreamedGeometryLayout& layout, const Mesh& mesh,
                              size_t base, size_t first, size_t count, bool basis) {
    const auto vertex = base + first;
    std::memcpy(data + vertex * sizeof(mesh.positions.front()), mesh.positions.data() + first,
                count * sizeof(mesh.positions.front()));
    if (needs_streamed_texcoords(mesh))
        upload_texcoords(data + layout.uv_offset + vertex * sizeof(TexturedVertex), mesh, first, count);
    if (mesh.joint_count)
        std::memcpy(data + layout.skin_offset + vertex * sizeof(SkinInfluence), mesh.skin.data() + first,
                    count * sizeof(SkinInfluence));
    if (mesh.shoreline_foam) {
        std::memcpy(data + layout.surface_offset + vertex * sizeof(SurfaceBasis), mesh.shoreline_foam_vertices.data() + first,
                    count * sizeof(Mesh::ShorelineFoamVertex));
    } else if (mesh.plant_wind) {
        auto* out = reinterpret_cast<SurfaceBasis*>(data + layout.surface_offset) + vertex;
        for (size_t i = first; i < first + count; ++i) *out++ = {{}, mesh.plant_wind->pivot_weight[i]};
    } else if (basis) {
        auto* out = reinterpret_cast<SurfaceBasis*>(data + layout.surface_offset) + vertex;
        for (size_t i = first; i < first + count; ++i)
            *out++ = {mesh.surface_normals[i], mesh.surface_tangents[i]};
    }
}

enum class MaterialPass {
    flat, textured, masked, alpha_blend, grass, grass_detail, grass_edge, foliage, masked_foliage,
    water, sprite, shadow_apply, emissive, surface_emission, surface_emission_edge, surface_emission_cutout,
    resident_face, soft_depth,
    soft_depth_multiply, view_glass, furnishing_gradient, house_entrance, house_window, room_environment, water_fish,
    river_wave, river_wave_fish,
    ocean, ocean_fish, ocean_translucent, fish_mask, furnishing_water,
    furnishing_flow, fountain_jet, furnishing_ring, swimming_wake, furnishing_splash, seabed, seabed_stock, wisp_outer, wisp_inner, wisp_flame, park_surface,
    park_wearable, park_masked_wearable, park_masked_hair, park_emissive_surface, park_indexed_emissive_surface, park_tint_surface, park_vertex_tint_surface, park_indoor_surface, park_indoor_skylight, park_indoor_light_mask,
    mapped_particle, additive_mapped_particle, depth_biased_particle, underwater_ring, museum_water,
    park_grass, shoreline_foam, waterfall, riverbed, field_grass, camera_filter, animated_furnishing_uv, rotating_furnishing_uv,
    masked_furnishing_uv
};

enum class AssetRegistrationMode { immediate, ready_only, prepare_pipelines };

struct AssetMaterialLayouts {
    bool palette{}, surface_emission{}, furnishing_gradient{}, resident_face{}, house_window{};
    bool surface_maps{}, park_grass{}, museum_water{}, waterfall{}, riverbed{};
};

struct Pipeline {
    VkShaderModule vertex{};
    VkShaderModule fragment{};
    VkPipelineLayout layout{};
    VkPipeline handle{};
};

struct VertexConstants {
    std::array<float, 16> camera;
    DrumParameters deformation;

    VertexConstants without_wave() const {
        return {camera, {{}, deformation.drum}};
    }

    VertexConstants with_particle_depth_bias(float bias) const {
        return {camera, {{bias, 0.f, 0.f, 0.f}, deformation.drum}};
    }
};

using Matrix = std::array<float, 16>;
using Point = std::array<double, 3>;

constexpr double shadow_roundoff = 16.0 * std::numeric_limits<float>::epsilon();

double instance_depth(const WorldBounds& world, const VertexConstants& constants) {
    Point center{};
    for (size_t i = 0; i < center.size(); ++i) center[i] = (world.lo[i] + world.hi[i]) * 0.5;
    const auto& [wave, drum] = constants.deformation;
    center = deform_world_point(center, wave, drum);
    const auto& m = constants.camera;
    const double w = m[12] * center[0] + m[13] * center[1] + m[14] * center[2] + m[15];
    const double depth = (m[8] * center[0] + m[9] * center[1] + m[10] * center[2] + m[11]) / w;
    return w > 0 && std::isfinite(depth) ? depth : -std::numeric_limits<double>::infinity();
}

Bounds posed_bounds(const Bounds& rest, std::span<const BoneMatrix> bones, bool include_rest = false) {
    constexpr auto infinity = std::numeric_limits<float>::infinity();
    Bounds local = include_rest ? rest : Bounds{{infinity, infinity, infinity}, {-infinity, -infinity, -infinity}};
    // A normalized skin blend stays within the envelope of the bone bounds.
    for (const auto& bone : bones) {
        const auto joint = affine_bounds(rest, bone);
        for (size_t i = 0; i < local.lo.size(); ++i) {
            local.lo[i] = static_cast<float>(std::min<double>(local.lo[i], joint.lo[i]));
            local.hi[i] = static_cast<float>(std::max<double>(local.hi[i], joint.hi[i]));
        }
    }
    return local;
}

struct ShadowUniform {
    Matrix inverse_camera, light_camera;
    std::array<float, 4> parameters;
};
static_assert(sizeof(ShadowUniform) == 144);

struct MaterialShadowUniform {
    Matrix light_camera;
    std::array<float, 4> parameters;
    // Straight-down depth of objects hanging over the ocean (stock tcb_1E), its rows and
    // (enabled, receiver bias) for the open sea.
    Matrix overhead_camera;
    std::array<float, 4> overhead_parameters;
};
static_assert(sizeof(MaterialShadowUniform) == 160);

std::optional<Matrix> inverse(const Matrix& matrix) {
    std::array<std::array<double, 8>, 4> rows{};
    for (size_t row = 0; row < rows.size(); ++row) {
        for (size_t column = 0; column < rows.size(); ++column)
            rows[row][column] = matrix[row * 4 + column];
        rows[row][row + 4] = 1;
    }
    for (size_t column = 0; column < rows.size(); ++column) {
        size_t pivot = column;
        for (size_t row = column + 1; row < rows.size(); ++row)
            if (std::abs(rows[row][column]) > std::abs(rows[pivot][column])) pivot = row;
        if (std::abs(rows[pivot][column]) < 1e-12) return std::nullopt;
        std::swap(rows[column], rows[pivot]);
        const double divisor = rows[column][column];
        for (double& element : rows[column]) element /= divisor;
        for (size_t row = 0; row < rows.size(); ++row) {
            if (row == column) continue;
            const double factor = rows[row][column];
            for (size_t entry = 0; entry < rows[row].size(); ++entry)
                rows[row][entry] -= factor * rows[column][entry];
        }
    }
    Matrix result{};
    for (size_t row = 0; row < rows.size(); ++row)
        for (size_t column = 0; column < rows.size(); ++column) {
            const auto value = static_cast<float>(rows[row][column + 4]);
            if (!std::isfinite(value)) return std::nullopt;
            result[row * 4 + column] = value;
        }
    return result;
}

std::optional<Point> shadow_receiver_error(const Matrix& camera, const Matrix& inverse_camera,
                                          const WorldBounds& receivers, VkExtent2D extent) {
    // The depth pass projects an opaque surface before the receiver shader
    // reconstructs it. Bound the round trip using the matrices on the GPU.
    const std::array world_magnitude{receivers.magnitude[0], receivers.magnitude[1], receivers.magnitude[2], 1.0};
    if (std::ranges::max(world_magnitude) > bounds_magnitude_limit) return std::nullopt;
    Interval clip_w{camera[15], camera[15]};
    for (size_t axis = 0; axis < receivers.lo.size(); ++axis)
        clip_w = sum(clip_w, scaled({receivers.lo[axis], receivers.hi[axis]}, camera[12 + axis]));
    std::array<double, 4> clip_error{};
    for (size_t row = 0; row < clip_error.size(); ++row)
        for (size_t axis = 0; axis < world_magnitude.size(); ++axis)
            clip_error[row] += std::abs(camera[row * 4 + axis]) * world_magnitude[axis] * shadow_roundoff;
    const double max_w = magnitude(clip_w) + clip_error[3];
    // Leave half a pixel for rasterization and more than the float depth ulp.
    const std::array ndc_error{1.0 / extent.width + shadow_roundoff, 1.0 / extent.height + shadow_roundoff,
                               shadow_roundoff, 0.0};
    for (size_t row = 0; row < clip_error.size(); ++row) clip_error[row] += ndc_error[row] * max_w;

    std::array<double, 4> reconstruct_error{};
    for (size_t row = 0; row < reconstruct_error.size(); ++row) {
        for (size_t col = 0; col < reconstruct_error.size(); ++col) {
            double round_trip = 0;
            for (size_t inner = 0; inner < reconstruct_error.size(); ++inner)
                round_trip += double(inverse_camera[row * 4 + inner]) * camera[inner * 4 + col];
            reconstruct_error[row] += std::abs(round_trip - double(row == col)) * world_magnitude[col];
            reconstruct_error[row] += std::abs(inverse_camera[row * 4 + col]) *
                                      (clip_error[col] + max_w * shadow_roundoff);
        }
    }
    if (reconstruct_error[3] >= .5) return std::nullopt;
    Point error{};
    for (size_t axis = 0; axis < error.size(); ++axis)
        error[axis] = (reconstruct_error[axis] + world_magnitude[axis] * reconstruct_error[3]) /
                      (1 - reconstruct_error[3]) + 2 * world_magnitude[axis] * shadow_roundoff;
    return error;
}

std::array<Interval, 3> shadow_receiver_region(const WorldBounds& world, const std::array<Point, 3>& axes,
                                               const Matrix& camera, VkExtent2D extent) {
    std::array<Interval, 3> enclosing{};
    for (size_t row = 0; row < axes.size(); ++row)
        for (size_t axis = 0; axis < axes.size(); ++axis)
            enclosing[row] = sum(enclosing[row], scaled({world.lo[axis], world.hi[axis]}, axes[row][axis]));
    const auto view = clip_planes(camera);
    double screen_guard = std::abs(camera[15]);
    for (size_t axis = 0; axis < axes.size(); ++axis)
        screen_guard += std::abs(camera[12 + axis]) * world.magnitude[axis];
    screen_guard /= std::min(extent.width, extent.height);

    std::array<std::array<double, 4>, 6> light_planes{};
    for (size_t plane = 0; plane < view.size(); ++plane) {
        const auto& p = view[plane].coefficient;
        const auto& e = view[plane].error_weight;
        double scale = e[3];
        for (size_t axis = 0; axis < axes.size(); ++axis) scale += e[axis] * world.magnitude[axis];
        auto& light_plane = light_planes[plane];
        light_plane[3] = p[3] + 1e-5 * scale + screen_guard + 1e-6;
        for (size_t row = 0; row < axes.size(); ++row)
            for (size_t axis = 0; axis < axes.size(); ++axis)
                light_plane[row] += p[axis] * axes[row][axis];
    }

    // Clip the enclosing box in light space. For each dimension use the
    // maximum support of the other two, so no point inside the view is lost.
    auto region = enclosing;
    for (int pass = 0; pass < 3; ++pass) {
        for (const auto& plane : light_planes) {
            for (size_t row = 0; row < region.size(); ++row) {
                if (std::abs(plane[row]) < 1e-14) continue;
                double support = plane[3];
                for (size_t axis = 0; axis < region.size(); ++axis)
                    if (axis != row) support += scaled(region[axis], plane[axis]).hi;
                const double cut = -support / plane[row];
                auto& interval = region[row];
                if (plane[row] > 0) interval.lo = std::max(interval.lo, cut);
                else interval.hi = std::min(interval.hi, cut);
                if (interval.lo > interval.hi) return enclosing;
            }
        }
    }
    return region;
}

Point cross(const Point& a, const Point& b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}

Point normalized(Point point) {
    const double length = std::hypot(point[0], point[1], point[2]);
    for (double& axis : point) axis /= length;
    return point;
}

using LightConstants = std::array<uint32_t, 4>;
struct EmissionConstants {
    std::array<float, 4> static_uv;
    std::array<float, 3> glow;
    uint32_t animated_mask;
};
static_assert(sizeof(EmissionConstants) == 32);
struct alignas(16) SurfaceEmissionConstants {
    std::array<float, 4> uv_transform;
    float intensity;
    float edge_sharpness{};
    float edge_intensity{};
    float alpha_cutoff{};
    alignas(16) std::array<float, 4> alpha_mask_color{};
};
static_assert(sizeof(SurfaceEmissionConstants) == 48);
struct alignas(16) ResidentFaceConstants {
    std::array<float, 4> skin_and_eye, rim, iris;
};
static_assert(sizeof(ResidentFaceConstants) == 48);
struct SoftDepthConstants {
    float fade_range, alpha_reference;
    uint32_t color_mode;
    float effect_control;
};
struct FurnishingWaterConstants {
    uint32_t transmission, fog_color;
    float fog_start, fog_end, fog_alpha, fog_ramp_position;
};
struct alignas(16) FurnishingWaterView {
    std::array<float, 4> clip_to_world_w;
    std::array<float, 2> inverse_extent;
    float orthographic_scale{}, valid{};
    std::array<float, 4> eye, layer_origin, impact;
    std::array<float, 4> screen_right, screen_down;
    OceanWaves ocean_waves{};
    std::array<float, 4> ocean_base_uv{}, ocean_base_controls{};
    StockWaterMaterial stock_water{};
    std::array<float, 4> stock_water_scene{};  // Common[80].xyz scatter origin, Common[29].x slope fade distance
};
struct alignas(16) RiverWaveView {
    OceanWaves waves{};
    std::array<float, 4> transmission{}, day_fog{}, night_fog{}, fog_limits{};
    StockWaterMaterial stock_water{};
    std::array<float, 4> stock_water_scene{};
};
static_assert(sizeof(RiverWaveView) == 288);
// The stock water fades its wave slopes with radial depth below the evaluated scatter origin
// (Common[80]) over Common[29].x. The captured outdoor value of that distance is 250.
constexpr float stock_water_slope_fade_distance = 250.f;
std::array<float, 4> stock_water_scene(const std::optional<ParkProbeSkyState>& probe) {
    if (!probe) return {};
    const auto& origin = probe->scatter_origin;
    return {origin[0], origin[1], origin[2], stock_water_slope_fade_distance};
}
struct alignas(16) MuseumWaterConstants {
    std::array<std::array<float, 4>, 4> uv_rows;
    std::array<float, 4> color0, color1, optics, fresnel;
};
static_assert(sizeof(FurnishingWaterView) == 368 && offsetof(FurnishingWaterView, screen_right) == 80 &&
              sizeof(FurnishingWaterConstants) == 24 && sizeof(MuseumWaterConstants) == 128);
struct alignas(16) SoftDepthView {
    std::array<float, 4> clip_to_world_w;
    std::array<float, 2> inverse_extent;
    float orthographic_scale{};
    uint32_t valid{};
    std::array<float, 4> eye{};
    HouseEntranceEnvironment entrance_environment{};
    HouseEntranceMaterial entrance_material{};
    std::array<float, 12> clip_to_world_rows{};
    std::array<float, 4> drum{};
};
static_assert(sizeof(SoftDepthConstants) == 16 && offsetof(SoftDepthView, eye) == 32 &&
              sizeof(HouseEntranceMaterial) == 112 && offsetof(SoftDepthView, clip_to_world_rows) == 288 &&
              sizeof(SoftDepthView) == 352);
struct FurnishingGradientConstants {
    std::array<float, 2> indirect_scale;
    float row, mix_blue_scale;
    float emission_u_scale, emission_exponent, diffuse_probe_gain, emission_intensity;
};
static_assert(sizeof(FurnishingGradientConstants) == 32);

// One slot at the front of the buffer holds the current eye or view direction.
constexpr uint32_t surface_frame_slots = 1;
constexpr uint32_t water_kind_offset = 100, water_phase_offset = 104, front_faces_only_offset = 108;
constexpr uint32_t light_offset = 112;

constexpr float outdoor_light_exposure = 0.1f;
constexpr uint32_t stock_scene_light_bit = 0x40000000u;
// The diffuse level of the outdoor reflection atlas sampled by the Park material.
constexpr uint32_t probe_ambient_level = 4;
constexpr uint32_t probe_ambient_width = park_probe_atlas_width >> probe_ambient_level;
constexpr uint32_t probe_ambient_height = park_probe_atlas_height >> probe_ambient_level;
constexpr VkDeviceSize probe_ambient_bytes = VkDeviceSize(probe_ambient_width) * probe_ambient_height * 8;

// Sky (+Y) and ground (-Y) radiance of the diffuse reflection level.
struct ProbeAmbient {
    std::array<float, 3> sky, ground;
};

// Inputs of the stock outdoor exposure model shared with the Park material.
struct StockSceneLight {
    ProbeAmbient ambient;
    float probe_gain = 1.f;
    float log_exposure = 0.f;
};

float half_to_float(uint16_t value) {
    const uint32_t sign = uint32_t(value & 0x8000u) << 16, exponent = (value >> 10) & 0x1fu, mantissa = value & 0x3ffu;
    uint32_t bits;
    if (exponent == 0) {
        if (!mantissa) bits = sign;
        else {
            float subnormal = std::ldexp(float(mantissa), -24);
            return sign ? -subnormal : subnormal;
        }
    } else if (exponent == 31) bits = sign | 0x7f800000u | (mantissa << 13);
    else bits = sign | ((exponent + 112) << 23) | (mantissa << 13);
    float result;
    std::memcpy(&result, &bits, sizeof result);
    return result;
}

// Average the polar rows of the diffuse level. The atlas maps +Y to its first row.
std::optional<ProbeAmbient> decode_probe_ambient(const void* pixels) {
    const auto* texels = static_cast<const uint16_t*>(pixels);
    ProbeAmbient result{};
    for (uint32_t x = 0; x < probe_ambient_width; ++x)
        for (uint32_t c = 0; c < 3; ++c) {
            result.sky[c] += half_to_float(texels[x * 4 + c]) / probe_ambient_width;
            result.ground[c] += half_to_float(texels[((probe_ambient_height - 1) * probe_ambient_width + x) * 4 + c]) /
                                probe_ambient_width;
        }
    for (uint32_t c = 0; c < 3; ++c)
        if (!(result.sky[c] >= 0.f && result.sky[c] < 1.e4f && result.ground[c] >= 0.f && result.ground[c] < 1.e4f))
            return std::nullopt;
    return result;
}

LightConstants light_constants(const std::optional<OutdoorLighting>& lighting,
                               const std::optional<StockSceneLight>& stock = std::nullopt) {
    if (!lighting) return {};
    if (!valid_outdoor_lighting(*lighting)) throw std::invalid_argument("invalid outdoor lighting");
    const auto pack = [](const std::array<float, 3>& color) {
        uint32_t packed = 0;
        for (size_t i = 0; i < 3; ++i) {
            // Square-root encoding preserves precision for low night-time intensities.
            const float scaled = std::sqrt(std::clamp(color[i], 0.f, 16.f)) * (1023.0f / 4.0f);
            packed |= uint32_t(std::round(scaled)) << (10 * i);
        }
        return packed;
    };
    const auto scaled = [](const auto& color, float scale) {
        return std::array{color[0] * scale, color[1] * scale, color[2] * scale};
    };
    uint32_t direction = 0;
    for (size_t i = 0; i < 3; ++i) {
        const float component = std::clamp(-lighting->direction[i], -1.0f, 1.0f);
        direction |= uint32_t(std::round((component + 1.0f) * (1023.0f / 2.0f))) << (10 * i);
    }
    if (stock) {
        // Match the Park material: the sun's Lambert term divided by pi, the diffuse
        // probe with its archive and material gain, and the evaluated exposure.
        constexpr float archive_probe_gain = 0.9523809552f, dielectric_transmission = 0.96f;
        const float exposure = std::exp(stock->log_exposure);
        const float probe = archive_probe_gain * dielectric_transmission * stock->probe_gain * exposure;
        const auto sun = scaled(lighting->direct_color, lighting->direct_intensity * exposure / std::numbers::pi_v<float>);
        auto sky = scaled(stock->ambient.sky, probe), ground = scaled(stock->ambient.ground, probe);
        for (size_t i = 0; i < 3; ++i) {
            sky[i] += lighting->sky_color[i] * lighting->hemisphere_intensity * exposure;
            ground[i] += lighting->ground_color[i] * lighting->hemisphere_intensity * exposure;
        }
        return {pack(sun), pack(sky), pack(ground), direction | stock_scene_light_bit};
    }
    // Without the probe, the game's HDR light intensities use a fixed exposure so the
    // player's adaptation does not cancel the day-to-night change.
    return {pack(scaled(lighting->direct_color, lighting->direct_intensity * outdoor_light_exposure)),
            pack(scaled(lighting->sky_color, lighting->hemisphere_intensity * outdoor_light_exposure)),
            pack(scaled(lighting->ground_color, lighting->hemisphere_intensity * outdoor_light_exposure)), direction};
}

struct GrassUniform {
    GrassParameters parameters;
    std::array<float, 3> padding{};
    std::array<float, 4> eye_and_edge{};
};
struct FieldGrassUniform {
    RoomProbeProcGrassWind wind{};
    std::array<float, 4> height{};
};
static_assert(sizeof(FieldGrassUniform) == 64);
static_assert(sizeof(GrassUniform) == 96 && offsetof(GrassUniform, eye_and_edge) == 80 &&
              offsetof(GrassParameters, season) == 64);

static_assert(sizeof(VertexConstants) == 96 && offsetof(VertexConstants, deformation) == 64 &&
              offsetof(DrumParameters, drum) == 16);
static_assert(light_offset + sizeof(LightConstants) == 128);
static_assert(sizeof(std::array<float, 3>) == 3 * sizeof(float));
static_assert(sizeof(std::array<float, 2>) == 2 * sizeof(float));

template<std::size_t N>
bool finite(const std::array<float, N>& values) {
    return std::ranges::all_of(values, [](float value) { return std::isfinite(value); });
}

bool valid_surface_basis(const Mesh& mesh) {
    return mesh.surface_normals.size() == mesh.positions.size() &&
           mesh.surface_tangents.size() == mesh.positions.size() &&
           std::ranges::all_of(mesh.surface_normals, finite<3>) &&
           std::ranges::all_of(mesh.surface_tangents, [](const auto& tangent) {
               return finite(tangent) && tangent[3] != 0.f;
           });
}

std::optional<std::array<float, 4>> surface_view(const Matrix& camera) {
    // Under a perspective projection the eye maps to (0, 0, z, 0).
    // The same inverse column yields a direction for an orthographic projection.
    if (const auto world = inverse(camera)) {
        const auto& m = *world;
        if (m[14] != 0.f) {
            const std::array eye{m[2] / m[14], m[6] / m[14], m[10] / m[14], 1.f};
            if (finite(eye)) return eye;
        } else {
            const auto direction = normalized({-double(m[2]), -double(m[6]), -double(m[10])});
            const std::array view{float(direction[0]), float(direction[1]), float(direction[2]), 0.f};
            if (finite(view)) return view;
        }
    }
    return std::nullopt;
}

}  // namespace

struct OffscreenRenderer::Impl {
public:
    Impl(std::uint32_t width, std::uint32_t height, RenderOptions options,
         std::optional<VulkanDeviceContext> borrowed = std::nullopt)
        : extent_{width, height}, options_(options), borrowed_(borrowed) {}
    ~Impl();
    Impl(const Impl&) = delete;
    Impl& operator=(const Impl&) = delete;

    void initialize(std::span<const Mesh> meshes, std::span<const Texture> textures);
    std::optional<uint32_t> register_asset(const Scene& asset, bool resident_materials,
                                           std::span<const StreamedTextureDigest> digests = {},
                                           AssetRegistrationMode mode = AssetRegistrationMode::immediate,
                                           uint64_t geometry_ticket = 0);
    StreamedGeometryStage stage_asset_geometry(std::span<const Mesh> meshes, uint64_t ticket, size_t byte_budget);
    void discard_staged_asset_geometry(uint64_t ticket);
    StreamedTextureStage stage_asset_textures(std::span<const Texture> textures,
                                              std::span<const StreamedTextureDigest> digests, size_t byte_budget);
    void discard_texture_uploads(std::optional<std::span<const StreamedTextureDigest>> digests = std::nullopt);
    bool asset_materials_ready(std::span<const MeshOffsets> meshes, const AssetMaterialLayouts& layouts, bool create);
    uint64_t asset_material_generation() const noexcept { return asset_material_generation_; }
    StreamedAssetCacheUsage streamed_asset_usage() const noexcept { return {live_asset_bytes_, reused_live_textures_}; }
    uint32_t register_terrain(std::span<Mesh> geometry, std::span<const uint32_t> placeholders);
    uint32_t register_texture(const Texture& texture, bool allow_block_texture = false);
    std::optional<uint32_t> register_staged_texture(const Texture& texture, const StreamedTextureDigest& digest);
    uint32_t register_shadow_suppressed_view(uint32_t mesh);
    uint32_t register_animated_texture_view(uint32_t mesh, uint32_t shape, AnimatedTextureTarget target,
                                            const Texture& texture);
    std::string_view device_name() const noexcept { return properties_.deviceName; }
    bool supports_streamed_block_texture(const Texture& texture) const;
    VulkanSceneImage gpu_image() const;
    std::optional<GpuRenderTiming> completed_gpu_timing() const;
    RenderReport render_opaque_hud(std::span<const Sprite> sprites);
    RenderedFrame render(const std::array<float, 16>& camera, std::span<const Instance> instances,
                         const std::optional<DrumParameters>& drum, std::span<const BoneMatrix> palette,
                         const std::optional<GrassParameters>& grass, std::span<const Sprite> sprites,
                         const std::optional<GrassEdgeParameters>& grass_edge,
                         const std::optional<OutdoorLighting>& lighting, uint64_t source_frame,
                         std::span<const SurfaceEmissionMotion> surface_emission_motion,
                         std::optional<HouseEntranceEnvironment> entrance,
                         std::optional<ParkSkyAtmosphere> park_sky,
                         const std::optional<ParkCloudState>& park_clouds, std::optional<SceneTone> scene_tone,
                         const std::optional<VrMoonState>& moon, const std::optional<ParkProbeSkyState>& probe,
                         const std::optional<ParkProbeSurfaceState>& probe_surface,
                         const std::optional<ParkFacadeControls>& park_facade,
                         std::span<const ParticleMaterialMotion> particle_material_motion,
                         const std::optional<RoomProbeFrame>& room_probe,
                         const std::optional<IndoorLighting>& indoor_lighting,
                         const std::optional<IndoorSurfaceEnvironment>& indoor_surface,
                         const HomeRoomProbeScene* home_room_probe,
                         const std::optional<ParkGroundLight>& ground_light,
                         const std::optional<RoomShadeProjection>& room_shade, const RoomProbeScene* greenhouse_probe,
                         const std::array<float, 4>& waterfall_flow,
                         const IndoorLocalLights* indoor_local_lights, const std::optional<OceanWaves>& ocean_waves,
                         const PlantWindFrame* plant_wind, const std::optional<FieldGrassWind>& field_grass_wind,
                         std::optional<CameraFilter> camera_filter, const MenuPreviewDraw* menu_preview);
    void register_room_projection_texture(const Texture& texture);
    void register_park_clouds(const ParkCloudAsset& asset);
    void register_river_surface(const InlandRiverSurface& surface);
    void register_vr_moon(const VrMoonAsset& asset);
    void register_park_probe_terrain(ProbeTerrainAsset asset);
    void register_room_probe_proxy(RoomProbeProxyId id, const RoomProbeProxySource& source);
    RoomProbeOpaqueHandle register_room_probe_opaque(RoomProbeOpaqueAssetKey key,
        const RoomProbeOpaqueSource& source, const RoomProbeSubmeshes* submeshes = nullptr);
    void register_room_probe_scene_material(RoomProbeOpaqueAssetKey key, const RoomProbeOpaqueSource& source,
                                            RoomProbeSubmeshes submeshes);
    void register_room_probe_scene_windows(const RoomProbeWindowAsset& source,
                                           std::array<RoomProbeSubmeshes, room_probe_window_shapes.size()> submeshes);
    void register_room_probe_scene_grass(RoomProbeOpaqueAssetKey key, const RoomProbeGrassSource& source);
    void register_room_probe_scene_soil_road(RoomProbeOpaqueAssetKey key, const RoomProbeSoilRoadSource& source);
    void register_room_probe_scene_cliff_fringe(RoomProbeOpaqueAssetKey key, const RoomProbeCliffFringeSource& source);
    void register_room_probe_scene_proc_grass(RoomProbeOpaqueAssetKey key, const RoomProbeProcGrassSource& source);
    void register_room_probe_scene_grass_xlu(RoomProbeOpaqueAssetKey key, const RoomProbeGrassXluSource& source);
    void prewarm_room_probe_scene();
    OutdoorPrewarmResult prewarm_outdoor_scene(const std::array<float, 16>& camera,
        const ParkProbeTerrainInputs& inputs, const std::optional<ParkCloudState>& clouds,
        const std::optional<ParkFacadeControls>& facade);
    std::optional<RenderReport> advance_outdoor_probe(const ParkProbeTerrainInputs& inputs,
        const std::optional<ParkCloudState>& clouds, uint64_t source_frame);
    bool verify_room_probe_background(const RoomProbeScene& scene, size_t face,
                                      std::span<const RoomProbeOpaqueRange> ranges) const;
    void register_room_probe_ground(RoomProbeOpaqueAssetKey key, RoomProbeOpaqueProfile profile,
        std::span<const std::byte> vertices, std::span<const uint32_t> indices, RoomProbeSubmeshes submeshes,
        std::span<const std::byte> material, std::span<const Texture> textures);
    void register_home_room_probe_black(const RoomProbeProxySource& source);
    uint32_t register_home_room_probe_surface(const HomeRoomProbeSurfaceKey& key, const HomeRoomProbeSurface& source);
    uint32_t register_home_room_probe_shell(const HomeRoomProbeShellKey& key, const HomeRoomProbeShellSource& source);
    uint32_t register_home_room_probe_environment(uint32_t binding, const HomeRoomProbeEnvironmentSource& source);

private:
    void create_device(std::span<const Texture> textures);
    void use_existing_device(std::span<const Texture> textures);
    bool supports_scene(VkPhysicalDevice device, const VkPhysicalDeviceProperties& properties,
                        std::span<const Texture> textures) const;
    bool supports_image(VkPhysicalDevice device, VkFormat format, VkImageUsageFlags usage,
                        VkExtent2D extent) const;
    bool supports_textures(VkPhysicalDevice device, std::span<const Texture> textures) const;
    VkDeviceMemory allocate(VkMemoryRequirements requirements, VkMemoryPropertyFlags properties) const;
    void create_buffer(Buffer& buffer, VkDeviceSize size, VkBufferUsageFlags usage);
    void create_image(Image& image, VkFormat format, VkImageUsageFlags usage,
                      VkImageAspectFlags aspect, VkExtent2D extent, uint32_t levels = 1);
    VkDeviceSize prepare_geometry(std::span<const Mesh> meshes, std::span<const Texture> textures);
    void upload_geometry(std::span<const Mesh> meshes, VkDeviceSize bytes);
    bool grow_upload(Buffer& buffer, void*& mapping, std::uint32_t& used_capacity, std::uint32_t count,
                     std::uint32_t limit, VkDeviceSize element_size, VkBufferUsageFlags usage);
    void upload_instances(std::span<const Instance> instances, std::span<const Instance> after = {});
    void upload_palette(std::span<const BoneMatrix> palette, std::span<const BoneMatrix> after = {});
    void upload_surface_emission(std::span<const SurfaceEmissionConstants> materials);
    void upload_furnishing_gradients(std::span<const FurnishingGradientConstants> materials);
    void upload_resident_faces(std::span<const ResidentFaceConstants> materials);
    void upload_house_windows(std::span<const HouseWindowMaterial> materials);
    void upload_textures(std::span<const Texture> textures, VkDeviceSize bytes,
                         std::span<const uint32_t> image_sources = {},
                         std::span<const StreamedTextureDigest> digests = {});
    void upload_texture_images(std::span<const Texture> textures, std::span<Image> images, VkDeviceSize bytes,
                               std::span<const uint32_t> image_sources = {});
    template<class Upload>
    void upload_texture_payloads(std::span<const Upload> textures, std::span<Image> images, VkDeviceSize bytes,
                                  std::span<const uint32_t> image_sources = {});
    void validate_streamed_asset_texture(const Texture& texture) const;
    VkDeviceSize staged_texture_bytes() const;
    bool poll_texture_upload();
    size_t upload_texture_slice(const Texture& texture, const StreamedTextureKey& key, size_t budget);
    void destroy_texture_upload();
    void bind_geometry(uint32_t batch, VkBuffer instances);
    void create_texture_descriptors(std::span<const Texture> textures);
    void append_texture_descriptors(std::span<const Texture> textures);
    void append_surface_maps(std::span<MeshOffsets> meshes, std::span<const Texture> textures,
                             uint32_t first_texture, uint32_t count);
    VkSampler sampler_for(const Texture& texture) const;
    void create_descriptor(std::span<const VkDescriptorSetLayoutBinding> bindings, VkDescriptorSetLayout& layout,
                           VkDescriptorPool& pool, VkDescriptorSet& set);
    void write_buffer_descriptor(VkDescriptorSet set, VkDescriptorType type, const Buffer& buffer, VkDeviceSize size,
                                 uint32_t binding = 0);
    const Buffer& wearable_edge_uniform(const ParkEquipmentMaterial& material);
    const Buffer& park_vec4_uniform(const std::array<float, 4>& value);
    void write_texture_descriptor(VkDescriptorSet set, std::uint32_t binding, std::uint32_t texture, VkSampler sampler);
    void create_targets();
    void create_sampled_depth_target(Image& image, VkRenderPass& pass, VkFramebuffer& framebuffer, VkExtent2D size);
    void create_shadow_targets();
    void write_material_shadow_descriptors(VkDescriptorSet set, uint32_t map_binding, uint32_t uniform_binding);
    void write_overhead_descriptor(VkDescriptorSet set, uint32_t binding, VkSampler sampler = VK_NULL_HANDLE);
    void create_fish_targets();
    void create_soft_depth_resources();
    void create_furnishing_water_resources();
    void copy_furnishing_water_inputs();
    void create_park_grass_resources();
    void append_park_grass_materials(std::span<MeshOffsets> meshes, std::span<const Texture> textures,
                                      uint32_t first_texture, uint32_t count);
    void append_museum_water_materials(std::span<MeshOffsets> meshes, std::span<const Texture> textures,
                                        uint32_t first_texture, uint32_t count);
    void append_waterfall_materials(std::span<MeshOffsets> meshes, std::span<const Texture> textures,
                                     uint32_t first_texture, uint32_t count);
    void append_riverbed_materials(std::span<MeshOffsets> meshes, uint32_t count);
    void create_shadow_pipelines();
    bool shadow_caster_ready(const MeshOffsets& mesh, bool create);
    Pipeline& shadow_caster_pipeline(const MeshOffsets& mesh);
    void create_sky_resources();
    void create_sky_display_pipeline();
    void record_sky_atlas(const SkyScatterParameters& parameters);
    void create_park_probe_targets();
    void create_park_probe_terrain();
    void create_park_probe_cloud();
    void record_park_probe(bool sky_ready, const ParkProbeTerrainInputs& probe, const std::optional<ParkCloudState>& clouds,
                           uint64_t source_frame, RenderReport& report);
    void record_park_probe_step(const ParkProbeTerrainInputs& inputs, const std::optional<ParkCloudState>& clouds,
                                RenderReport& report);
    struct RoomProxyGeometry;
    void upload_room_probe_proxy(RoomProxyGeometry& proxy, const RoomProbeProxySource& source);
    void create_room_probe_proxy_pipeline(Pipeline& program, VkRenderPass pass, VkBool32 write_depth);
    void create_room_probe_pipeline();
    void record_room_probe(const std::optional<RoomProbeFrame>& frame, uint64_t source_frame, RenderReport& report);
    std::optional<HomeRoomProbeIndexRange> resolve_home_room_probe_surface(const HomeRoomProbeSurfaceKey& key,
                                                                           const std::array<float, 12>& model) const;
    std::optional<HomeRoomProbeIndexRange> resolve_home_room_probe_shell(const HomeRoomProbeShellKey& key,
                                                                         const std::array<float, 12>& model) const;
    std::optional<HomeRoomProbeIndexRange> resolve_home_room_probe_environment(uint32_t binding,
                                                                               const std::array<float, 12>& model) const;
    bool prepare_home_room_probe_face(VkRenderPass pass, std::span<const HomeRoomProbeRange> ranges,
        const VkDescriptorImageInfo& prior, const IndoorLighting& lighting,
        const IndoorSurfaceEnvironment& environment, const std::array<float, 3>& eye);
    void record_home_room_probe_draw(VkCommandBuffer command, const HomeRoomProbeRange& range,
                                     const HomeRoomProbeClip& clip_from_world, size_t draw_index, VkPipeline& bound);
    void create_home_room_probe_pipelines(VkRenderPass pass);
    std::optional<HomeRoomProbeIndexRange> resolve_home_room_probe_black(
        const HomeRoomProbeAssetRef& asset, const std::array<float, 12>& world_from_model) const;
    bool prepare_home_room_probe_black(VkRenderPass pass);
    void record_home_room_probe_black(VkCommandBuffer command, const HomeRoomProbeIndexRange& range,
                                      const HomeRoomProbeClip& clip_from_world);
    void destroy_home_room_probe() noexcept;
    struct RoomProbeOpaqueGpuAsset;
    bool room_probe_opaque_ready(std::span<const RoomProbeOpaqueRange> ranges) const;
    void create_room_probe_opaque_pipelines(VkRenderPass pass, uint32_t requested);
    VkDescriptorSet room_probe_opaque_descriptor(RoomProbeOpaqueGpuAsset& asset, const VkDescriptorImageInfo& prior);
    // Prepare lighting and descriptors before beginning the compatible Park cube face render pass.
    bool prepare_room_probe_opaque_face(VkRenderPass pass, std::span<const RoomProbeOpaqueRange> ranges,
        const VkDescriptorImageInfo& prior, const RoomProbeSceneEnvironment& environment, const RoomProbePoint& eye);
    void record_room_probe_opaque_face(VkCommandBuffer command, std::span<const RoomProbeOpaqueRange> ranges,
        const std::array<RoomProbeOpaqueRow, 4>& clip_from_world, const std::array<float, 3>& probe_eye,
        const VkDescriptorImageInfo& prior, const RoomProbeWindowControls* window_lighting = nullptr);
    void destroy_room_probe_opaque() noexcept;
    std::optional<std::vector<RoomProbeOpaqueRange>> resolve_room_probe_scene_face(
        const RoomProbeScene& scene, const RoomProbeSceneFace& face) const;
    void create_room_probe_scene_targets();
    void record_room_probe_scene(const RoomProbeScene* scene, uint64_t source_frame, RenderReport& report);
    void record_home_room_probe(const HomeRoomProbeScene* scene, uint64_t source_frame, RenderReport& report);
    void create_park_surface_layout();
    void create_park_surface_scene();
    bool prepare_park_surface_pipelines();
    void create_park_emissive_map_layout();
    void create_indoor_surface_scene();
    void record_indoor_surface(std::optional<IndoorSurfaceScene> scene,
                               const std::optional<VkDescriptorImageInfo>& probe, const IndoorLocalLights* local_lights);
    void record_park_surface(const std::optional<SkyAtmosphereDraw>& sky, const ParkProbeTerrainInputs& probe,
                             const std::optional<ParkFacadeControls>& facade,
                             const std::optional<SceneTone>& tone);
    void draw_park_surface(const VertexConstants& constants, const MeshOffsets& mesh,
                           uint32_t count, uint32_t first, RenderReport& report, uint32_t emission_material = 0);
    void draw_sky(bool linear);
    void create_sky_tone();
    void resolve_sky(SceneTone tone);
    void destroy_sky_tone();
    void destroy_sky_resources();
    void create_park_cloud_pipeline();
    std::optional<size_t> ready_park_cloud_seed(const std::optional<ParkCloudState>& cloud) const;
    void select_park_cloud_seed(size_t seed);
    void draw_park_clouds(ParkCloudModel model, bool linear);
    void destroy_park_clouds();
    void create_vr_moon_pipeline();
    void draw_vr_moon(size_t phase, bool linear);
    void destroy_vr_moon();
    bool reads_opaque_depth() const { return options_.shadows || options_.soft_depth; }
    VkFormat opaque_depth_format() const { return material_shadows_ ? material_shadow_depth_format : depth_format; }
    void create_pipeline(Pipeline& program, MaterialPass material, bool skinned = false, bool caster = false,
                         bool plant = false, bool field = false);
    void ensure_pipeline(Pipeline& program, MaterialPass material, bool skinned = false, bool caster = false,
                         bool plant = false, bool field = false);
    VkShaderModule create_shader(std::span<const std::uint32_t> bytecode) const;
    void create_commands();
    void begin_frame_commands();
    Clock::time_point submit_commands(bool wait = true);
    void wait_for_submission();
    double submit(const VertexConstants& constants, std::span<const Instance> instances,
                  std::span<const Sprite> sprites, std::optional<uint32_t> edge_texture,
                  const LightConstants& lighting, float water_phase, uint32_t opaque_count, uint32_t ring_count,
                  uint32_t refraction_count, uint32_t translucent_ocean_count,
                  const std::optional<VertexConstants>& shadow, std::span<const SurfaceEmissionDraw> surface_emission,
                  const std::optional<SkyAtmosphereDraw>& sky, std::optional<ParkCloudModel> clouds,
                  const std::optional<SceneTone>& scene_tone, std::optional<size_t> moon_phase,
                  const ParkProbeTerrainInputs& probe, const std::optional<ParkCloudState>& probe_clouds,
                  const std::optional<ParkFacadeControls>& park_facade, const std::optional<RoomProbeFrame>& room_probe,
                  const HomeRoomProbeScene* home_room_probe, const RoomProbeScene* greenhouse_probe,
                  const std::optional<IndoorSurfaceScene>& indoor_scene, const IndoorLocalLights* indoor_local_lights,
                  uint64_t source_frame, RenderReport& report,
                  const std::array<float, 4>& waterfall_flow, std::optional<CameraFilter> camera_filter,
                  const MenuPreviewDraw* menu_preview, uint32_t preview_opaque_count);
    void copy_postprocess_color();
    void draw_instances(const VertexConstants& constants, std::span<const Instance> instances, uint32_t first_instance,
                        std::optional<uint32_t> edge_texture, const LightConstants& lighting,
                        std::span<const SurfaceEmissionDraw> surface_emission, RenderReport& report,
                        uint64_t source_frame = 0, const std::array<float, 4>& waterfall_flow = {});
    void upload_sprites(std::span<const Sprite> sprites);
    void draw_sprites(std::span<const Sprite> sprites, RenderReport& report);
    void prepare_overhead(const VertexConstants& constants, std::span<const Instance> instances,
                          std::span<const BoneMatrix> palette);
    void draw_casters(VkFramebuffer framebuffer, std::span<const Instance> casters, VkBuffer instance_buffer,
                      const VertexConstants& constants, RenderReport* report);
    std::optional<VertexConstants> prepare_shadows(const VertexConstants& constants, std::span<const Instance> instances,
        std::span<const BoneMatrix> palette, const OutdoorLighting& lighting, const WorldBounds& receivers,
        std::span<const SurfaceEmissionMotion> emission_motion, RenderReport& report);
    void draw_shadows(const VertexConstants& constants, RenderReport& report);
    bool draw_fish_mask(const VertexConstants& constants, std::span<const Instance> instances);
    std::optional<GpuRenderTiming> gpu_timing() const;
    void destroy_buffer(const Buffer& buffer) const;
    void destroy_image(const Image& image) const;
    void destroy_pipeline(const Pipeline& pipeline) const;

    const VkExtent2D extent_;
    const RenderOptions options_;
    const std::optional<VulkanDeviceContext> borrowed_;
    VkInstance instance_{};
    VkPhysicalDevice physical_{};
    VkPhysicalDeviceProperties properties_{};
    VkPhysicalDeviceMemoryProperties memory_{};
    VkDevice device_{};
    VkQueue queue_{};
    bool bc_compression_{};
    bool sampler_anisotropy_{};
    std::uint32_t queue_family_{};
    std::uint32_t timestamp_bits_{};
    VkQueryPool timestamps_{};
    VkCommandPool command_pool_{};
    VkCommandBuffer commands_{};
    VkFence finished_{};
    VkRenderPass render_pass_{};
    VkFramebuffer framebuffer_{};
    Pipeline flat_;
    Pipeline water_, river_wave_, river_wave_fish_;
    Pipeline water_fish_, ocean_, ocean_fish_, ocean_translucent_, shoreline_foam_, waterfall_, riverbed_;
    Pipeline seabed_, seabed_stock_;
    Pipeline fish_mask_;
    Pipeline furnishing_water_, skinned_furnishing_water_;
    Pipeline park_grass_;
    VkDescriptorSetLayout park_grass_material_layout_{};
    std::vector<Buffer> park_grass_material_buffers_;
    Pipeline museum_water_;
    VkDescriptorSetLayout museum_water_layout_{};
    std::vector<Buffer> museum_water_buffers_;
    VkDescriptorSetLayout waterfall_layout_{};
    std::vector<Buffer> waterfall_buffers_;
    VkDescriptorSetLayout riverbed_layout_{};
    std::vector<Buffer> riverbed_buffers_;
    VkSampler riverbed_mirror_v_sampler_{};
    bool riverbed_projection_active_{};
    Pipeline furnishing_flow_, fountain_jet_;
    Pipeline furnishing_ring_, swimming_wake_, furnishing_splash_;
    VkRenderPass furnishing_prepare_pass_{}, furnishing_resume_pass_{}, postprocess_resume_pass_{}, menu_preview_pass_{};
    VkRenderPass furnishing_ring_pass_{};
    VkFramebuffer furnishing_ring_target_{};
    VkExtent2D furnishing_ring_extent_{};
    bool furnishing_ring_ready_{};
    Image furnishing_color_, furnishing_depth_, furnishing_ring_height_;
    VkDescriptorSetLayout furnishing_layout_{};
    VkDescriptorPool furnishing_pool_{};
    VkDescriptorSet furnishing_set_{};
    VkSampler furnishing_color_sampler_{}, furnishing_depth_sampler_{};
    Buffer furnishing_uniform_;
    bool ocean_normal_maps_ready_{}, ocean_waves_active_{};
    std::optional<OceanBaseWave> ocean_base_wave_;
    // Authored rows for the stock water lighting; available once the materials decode.
    std::optional<StockWaterMaterial> ocean_stock_water_, river_stock_water_;
    // Water pipelines that light with the stock model and bind the Park scene as set 3.
    Pipeline ocean_stock_, ocean_fish_stock_, ocean_translucent_stock_, river_wave_stock_, river_wave_fish_stock_;
    bool stock_water_variant_{};
    void prepare_stock_water_pipelines();
    VkDescriptorSetLayout river_wave_layout_{};
    VkDescriptorPool river_wave_pool_{};
    VkDescriptorSet river_wave_set_{};
    Buffer river_wave_uniform_;
    void* river_wave_mapping_{};
    RiverWaveView river_wave_view_{};
    bool river_waves_active_{};
    void* furnishing_mapping_{};
    Image fish_depth_;
    VkRenderPass fish_pass_{};
    VkFramebuffer fish_framebuffer_{};
    VkSampler fish_sampler_{};
    VkDescriptorSetLayout fish_layout_{};
    VkDescriptorPool fish_pool_{};
    VkDescriptorSet fish_set_{};
    bool fish_mask_active_{};
    Pipeline textured_;
    Pipeline masked_;
    Pipeline alpha_blend_;
    Pipeline emissive_;
    Pipeline surface_emission_;
    Pipeline skinned_surface_emission_;
    Pipeline surface_emission_edge_;
    Pipeline skinned_surface_emission_edge_;
    Pipeline surface_emission_cutout_;
    Pipeline skinned_surface_emission_cutout_;
    Pipeline resident_face_;
    Pipeline skinned_resident_face_;
    Pipeline soft_depth_;
    Pipeline skinned_soft_depth_;
    Pipeline view_glass_, skinned_view_glass_;
    Pipeline furnishing_gradient_, skinned_furnishing_gradient_;
    Pipeline depth_biased_particle_;
    Pipeline wisp_outer_, wisp_inner_;
    Pipeline wisp_flame_;
    Pipeline mapped_particle_, additive_mapped_particle_;
    Pipeline underwater_ring_;
    Pipeline soft_depth_multiply_;
    Pipeline house_entrance_;
    bool house_entrance_ready_{};
    Pipeline house_window_;
    Pipeline room_environment_;
    Pipeline skinned_textured_;
    std::array<std::array<Pipeline, 2>, 2> furnishing_uv_pipelines_;
    std::array<Pipeline, 2> masked_furnishing_uv_;
    Pipeline skinned_masked_;
    Pipeline skinned_alpha_blend_;
    Pipeline grass_;
    Pipeline grass_detail_;
    Pipeline grass_edge_;
    Pipeline foliage_;
    Pipeline masked_foliage_;
    Pipeline field_grass_, field_grass_shadow_;
    std::array<Pipeline, 3> field_grass_material_;
    std::array<Pipeline, 4> plant_color_;
    std::array<Pipeline, 2> plant_depth_;
    std::vector<Instance> plant_instances_;
    Pipeline skinned_foliage_;
    Pipeline skinned_masked_foliage_;
    Pipeline sprite_;
    static constexpr VkExtent2D sky_atlas_extent_{256, 128};
    Image sky_atlas_;
    Buffer sky_uniform_;
    void* sky_mapping_{};
    VkSampler sky_sampler_{};
    VkDescriptorSetLayout sky_descriptor_layout_{};
    VkDescriptorPool sky_descriptor_pool_{};
    VkDescriptorSet sky_descriptor_{};
    VkPipeline sky_compute_{};
    Pipeline sky_graphics_;
    VkPipeline sky_linear_{};
    struct SkyToneGpu {
        Image color;
        VkRenderPass pass{};
        VkFramebuffer framebuffer{};
        VkSampler sampler{};
        VkDescriptorSetLayout descriptors{};
        VkDescriptorPool pool{};
        VkDescriptorSet set{};
        Pipeline resolve;
    } sky_tone_;
    std::optional<SkyScatterParameters> sky_atlas_parameters_;
    std::unique_ptr<ParkProbeCube> probe_cube_;
    std::unique_ptr<ParkProbeAtlas> probe_atlas_;
    struct RoomProxyGeometry {
        Buffer geometry;
        VkDeviceSize index_offset{};
        uint32_t index_count{};
        std::array<float, 4> color{};
    };
    std::array<RoomProxyGeometry, max_room_probe_placements> room_probe_proxies_{};
    RoomProbeCycle room_probe_cycle_;
    HomeRoomProbeCycle home_room_probe_cycle_;
    std::unique_ptr<ParkProbeCube> home_room_probe_cube_;
    std::unique_ptr<ParkProbeAtlas> home_room_probe_atlas_;
    std::vector<HomeRoomProbeRange> home_room_probe_ranges_;
    std::vector<std::variant<size_t, HomeRoomProbeIndexRange>> home_room_probe_draws_;
    std::unique_ptr<ParkProbeCube> room_probe_cube_;
    std::unique_ptr<ParkProbeAtlas> room_probe_atlas_;
    Pipeline room_probe_pipeline_;
    RoomProbeSceneCycle room_probe_scene_cycle_;
    std::unique_ptr<ParkProbeCube> room_probe_scene_cube_;
    std::unique_ptr<ParkProbeAtlas> room_probe_scene_atlas_;
    VkDescriptorImageInfo room_probe_scene_seed_{};
    std::vector<std::optional<RoomProbeSubmeshes>> room_probe_scene_submeshes_;
    struct RoomProbeSceneReadiness {
        uint64_t room, revision, asset_epoch;
        bool ready, coverage_claimed, background_observed, verified;
    };
    std::optional<RoomProbeSceneReadiness> room_probe_scene_readiness_;
    uint64_t room_probe_scene_asset_epoch_{};
    struct RoomProbeOpaqueGpuAsset {
        struct Descriptor {
            VkDescriptorImageInfo prior;
            VkDescriptorSet handle;
        };
        Buffer geometry, material;
        VkDeviceSize index_offset{};
        uint32_t index_count{};
        std::vector<RoomProbeGeometryRadius> geometry_radii;
        RoomProbeOpaqueProfile profile{};
        VkDeviceSize material_size{};
        float window_intensity{};
        std::array<VkDescriptorImageInfo, 6> maps{};
        std::vector<Descriptor> descriptors;
    };
    struct RoomProbeOpaqueGpu {
        std::array<VkPipeline, static_cast<size_t>(RoomProbeOpaqueProfile::grass_xlu) + 1> pipelines{};
        VkPipelineLayout layout{};
        VkDescriptorSetLayout descriptor_layout{};
        Buffer lighting, grass_lighting, proc_grass_lighting;
        std::optional<std::array<VkDescriptorImageInfo, 6>> grass_maps, cliff_fringe_maps;
        std::vector<VkDescriptorPool> pools;
        uint32_t pool_used{};
        std::unique_ptr<RoomProbeOpaqueTextures> textures;
        std::map<std::tuple<std::string, std::string, uint32_t>, RoomProbeOpaqueHandle> handles;
        std::vector<RoomProbeOpaqueGpuAsset> assets;
    } room_probe_opaque_;
    RoomProxyGeometry home_room_probe_black_{};
    Pipeline home_room_probe_black_pipeline_;
    VkRenderPass home_room_probe_black_pass_{};
    struct HomeRoomProbeGpuAsset {
        Buffer geometry;
        VkDeviceSize index_offset{};
        uint32_t index_count{};
        bool floor{};
        std::array<HomeRoomProbeRow, 5> material{};
        std::optional<HomeRoomProbeShellProfile> shell;
        HomeRoomProbeRow shell_controls{};
        std::vector<GameSkinBinding> skin_bindings;
        std::array<VkDescriptorImageInfo, 5> maps{};
        std::vector<std::pair<VkDescriptorImageInfo, VkDescriptorSet>> descriptors;
    };
    struct HomeRoomProbeGpuFinish {
        std::array<Image, 5> images{};
        std::array<VkDescriptorImageInfo, 5> maps{};
    };
    struct HomeRoomProbeGpu {
        VkDescriptorSetLayout descriptor_layout{};
        VkPipelineLayout layout{};
        std::array<VkPipeline, 4> pipelines{};
        std::vector<VkDescriptorPool> pools;
        uint32_t pool_used{};
        Buffer materials, lighting;
        VkDeviceSize material_alignment{};
        std::vector<std::byte> material_rows;
        Image seed_image;
        VkDescriptorImageInfo seed{};
        std::map<HomeRoomProbeSurfaceKey, uint32_t> handles;
        std::map<std::tuple<std::string, std::array<uint16_t, 2>, HomeRoomProbeFloorAo>, HomeRoomProbeGpuFinish> finishes;
        std::map<HomeRoomProbeShellKey, uint32_t> shell_handles;
        std::map<HomeRoomProbeShellKey, HomeRoomProbeGpuFinish> shell_finishes;
        std::map<uint32_t, uint32_t> environment_handles;
        std::array<Image, room_environment::texture_count> environment_images{};
        std::vector<HomeRoomProbeGpuAsset> assets;
        std::vector<VkDescriptorSet> face_descriptors;
        std::vector<uint32_t> face_offsets;
    } home_room_probe_;
    std::unique_ptr<ParkProbeCloud> probe_cloud_;
    std::unique_ptr<ParkProbeTerrain> probe_terrain_;
    std::optional<ProbeTerrainAsset> probe_terrain_asset_;
    bool probe_face_has_terrain_{};
    std::optional<std::pair<ParkCloudModel, size_t>> probe_face_clouds_;
    std::optional<uint64_t> probe_last_frame_;
    std::optional<uint64_t> probe_after_present_frame_;
    uint32_t probe_next_face_{}, probe_next_atlas_{};
    std::array<bool, 2> probe_atlas_initialized_{};
    // Host copy of the diffuse atlas level. Path-B outdoor materials use its polar rows
    // as the sky and ground light, with the stock exposure and tone of the Park material.
    Buffer probe_ambient_readback_;
    void* probe_ambient_mapping_{};
    bool probe_ambient_pending_{};
    std::optional<ProbeAmbient> probe_ambient_;
    bool stock_scene_light_active_{};
    std::optional<uint32_t> park_surface_atlas_, park_surface_slot_;
    VkDescriptorSetLayout park_surface_scene_layout_{};
    VkDescriptorPool park_surface_pool_{};
    std::array<VkDescriptorSet, 2> park_surface_sets_{};
    Buffer park_surface_uniform_;
    std::vector<ParkSurfaceGrazing> park_surface_grazing_;
    size_t uploaded_park_surface_grazing_{};
    Pipeline park_surface_, skinned_park_surface_;
    // Exterior Park surfaces with an emission map (stock bc449fbb2be39f27).
    Pipeline park_emissive_surface_, skinned_park_emissive_surface_;
    Pipeline park_indexed_emissive_surface_, skinned_park_indexed_emissive_surface_;
    // Exterior Park surfaces with a TEV albedo tint (stock 8fd3c4f2e0249eda).
    Pipeline park_tint_surface_, skinned_park_tint_surface_;
    Pipeline park_vertex_tint_surface_, skinned_park_vertex_tint_surface_;
    VkDescriptorSetLayout park_emissive_map_layout_{};
    struct ParkWearablePipelines {
        std::array<Pipeline, 2> pipeline;
        std::array<bool, 2> used{};
    };
    std::array<ParkWearablePipelines, 3> park_wearables_;  // Opaque, masked by opacity, masked hair.
    VkDescriptorSetLayout park_wearable_map_layout_{};
    std::vector<std::pair<std::array<float, 4>, Buffer>> wearable_edge_uniforms_;
    Pipeline indoor_surface_, skinned_indoor_surface_, indoor_skylight_, indoor_light_mask_;
    VkDescriptorSetLayout indoor_surface_layout_{};
    VkDescriptorPool indoor_surface_pool_{};
    VkDescriptorSet indoor_surface_set_{};
    VkDescriptorImageInfo room_projection_{};
    VkImageView indoor_surface_shade_view_{};
    bool indoor_projected_shade_active_{};
    Buffer indoor_surface_uniform_;
    Buffer indoor_local_lights_buffer_;
    std::optional<IndoorLocalLights> cached_indoor_local_lights_;
    bool indoor_local_lights_active_{};
    VkImageView indoor_surface_probe_view_{};
    bool indoor_surface_ready_{}, indoor_surface_probe_ready_{}, indoor_surface_initialized_{};
    bool has_park_surfaces_{}, has_park_emission_{}, has_park_indexed_emission_{}, has_park_tint_{}, has_park_vertex_tint_{};
    struct ParkCloudResources {
        struct Geometry {
            Buffer vertices, indices;
            uint32_t index_count{};
        };
        std::array<Geometry, park_cloud_names.size()> geometry;
        std::array<Image, park_cloud_texture_names.size()> textures;
        std::array<uint64_t, park_cloud_texture_names.size()> fingerprints{};
        std::array<ParkCloudWrapV, park_cloud_names.size()> clamp_v{};
        std::vector<Image> weather_seeds;
        std::vector<uint64_t> weather_seed_fingerprints;
        size_t active_seed{};
        std::array<VkSampler, 2> samplers{};
        Buffer uniform;
        void* mapping{};
        VkDescriptorSetLayout descriptor_layout{};
        VkDescriptorPool descriptor_pool{};
        std::array<VkDescriptorSet, park_cloud_names.size()> descriptors{};
        Pipeline pipeline;
        VkPipeline linear{};
    } park_cloud_;
    struct VrMoonResources {
        Buffer vertices, indices, uniform;
        std::array<Image, vr_moon_fixed.size() + vr_moon_phase_count> textures;
        std::array<uint64_t, vr_moon_fixed.size() + vr_moon_phase_count> texture_keys{};
        void* mapping{};
        VkSampler sampler{};
        VkDescriptorSetLayout layout{};
        VkDescriptorPool pool{};
        std::array<VkDescriptorSet, vr_moon_phase_count> sets{};
        Pipeline pipeline;
        VkPipeline linear{};
    } vr_moon_;
    Pipeline shadow_flat_;
    Pipeline shadow_masked_;
    Pipeline shadow_skinned_;
    Pipeline shadow_skinned_masked_;
    Pipeline shadow_apply_;
    Pipeline camera_filter_;
    Image shadow_depth_;
    VkRenderPass shadow_pass_{};
    VkFramebuffer shadow_framebuffer_{};
    VkSampler shadow_sampler_{};
    VkDescriptorSetLayout shadow_layout_{};
    VkDescriptorPool shadow_pool_{};
    VkDescriptorSet shadow_set_{};
    Buffer shadow_uniform_;
    void* shadow_mapping_{};
    Buffer shadow_instances_;
    void* shadow_instance_mapping_{};
    std::uint32_t shadow_instance_capacity_{};
    std::vector<Instance> shadow_casters_;
    std::vector<std::array<Interval, 3>> shadow_caster_regions_;
    Image overhead_depth_;
    VkFramebuffer overhead_framebuffer_{};
    Buffer overhead_instances_;
    void* overhead_instance_mapping_{};
    std::uint32_t overhead_instance_capacity_{};
    std::vector<Instance> overhead_casters_;
    std::optional<VertexConstants> overhead_;
    float overhead_bias_{}, overhead_top_{}, overhead_span_{};
    bool overhead_initialized_{};
    std::array<Interval, 3> shadow_light_region_{};
    Buffer material_shadow_uniform_{};
    void* material_shadow_mapping_{};
    float shadow_depth_bias_{};
    bool material_shadows_{};
    bool material_shadow_ready_{};
    bool shadow_image_initialized_{};
    std::vector<Instance> ordered_instances_;
    struct BlendedPlacement { const Instance* instance; double depth; };
    struct UnderwaterParticleState {
        uint32_t instance, color;
        float opacity{};
        uint32_t texture_offsets{};
    };
    std::vector<BlendedPlacement> blended_placements_;
    bool has_alpha_blend_{};
    VkDescriptorSetLayout texture_layout_{};
    VkDescriptorPool texture_pool_{};
    VkSampler texture_sampler_{};
    VkSampler repeat_anisotropic_sampler_{};
    VkSampler clamp_anisotropic_sampler_{};
    VkSampler wearable_opacity_sampler_{};
    VkSampler clamp_sampler_{};
    VkSampler clamp_u_sampler_{};
    VkSampler clamp_v_sampler_{};
    VkSampler clamp_v_anisotropic_sampler_{};
    std::vector<Image> texture_images_;
    std::vector<VkDescriptorSet> texture_sets_;
    std::vector<bool> edge_atlases_;
    Buffer texture_upload_;
    Image color_;
    Image depth_;
    Buffer geometry_;
    struct GeometryBatch {
        Buffer buffer;
        VkDeviceSize uv_offset, skin_offset, surface_offset, index_offset;
    };
    struct GeometrySource {
        const void* positions;
        const void* indices;
        size_t vertex_count, index_count;
        bool operator==(const GeometrySource&) const = default;
    };
    static GeometrySource geometry_source(const Mesh& mesh) {
        return {mesh.positions.data(), mesh.indices.data(), mesh.positions.size(), mesh.indices.size()};
    }
    struct PendingGeometry {
        StreamedGeometryLayout layout;
        Buffer buffer{};
        std::byte* mapping{};
        std::vector<GeometrySource> sources;
        size_t mesh{}, vertex{}, index{}, first_vertex{}, first_index{};
        bool ready() const { return mesh == sources.size(); }
    };
    std::vector<GeometryBatch> geometry_batches_;
    std::map<uint64_t, PendingGeometry> staged_geometry_;
    VkDeviceSize staged_geometry_bytes_{};
    uint64_t next_geometry_ticket_{};
    std::vector<VkDescriptorPool> asset_descriptor_pools_;
    VkDeviceSize live_asset_bytes_{};
    uint64_t asset_material_generation_{};
    uint64_t reused_live_textures_{};
    std::map<StreamedTextureKey, uint32_t> streamed_texture_images_;
    struct PendingTextureUpload {
        Image image{};
        size_t bytes{};
        uint32_t mip{}, row{};
        bool complete{};
    };
    struct StagedTextureImage {
        Image image;
        size_t bytes;
    };
    VkCommandPool texture_slice_pool_{};
    VkCommandBuffer texture_slice_commands_{};
    VkFence texture_slice_fence_{};
    Buffer texture_slice_staging_{};
    void* texture_slice_mapping_{};
    size_t texture_slice_capacity_{};
    bool texture_slice_discard_{};
    std::optional<StreamedTextureKey> submitted_texture_slice_;
    std::map<StreamedTextureKey, PendingTextureUpload> pending_texture_uploads_;
    std::map<StreamedTextureKey, StagedTextureImage> staged_texture_images_;
    VkDeviceSize texcoords_offset_{};
    VkDeviceSize skin_offset_{};
    VkDeviceSize index_offset_{};
    bool has_texcoords_{};
    bool has_skin_{};
    bool has_water_{};
    bool has_grass_{};
    bool has_grass_normal_{};
    bool has_foliage_{};
    bool has_masked_foliage_{};
    Buffer instances_;
    void* instance_mapping_{};
    std::uint32_t instance_capacity_{};
    Buffer sprites_;
    void* sprite_mapping_{};
    std::uint32_t sprite_capacity_{};
    VkDescriptorSetLayout palette_layout_{};
    VkDescriptorPool palette_pool_{};
    VkDescriptorSet palette_set_{};
    Buffer palette_buffer_;
    void* palette_mapping_{};
    std::uint32_t palette_capacity_{};
    VkDescriptorSetLayout surface_emission_layout_{};
    VkDescriptorPool surface_emission_pool_{};
    VkDescriptorSet surface_emission_set_{};
    VkDescriptorSetLayout surface_map_layout_{};
    Buffer surface_emission_buffer_;
    void* surface_emission_mapping_{};
    uint32_t surface_emission_capacity_{};
    std::vector<SurfaceEmissionConstants> surface_emission_materials_;
    VkDescriptorSetLayout furnishing_gradient_layout_{};
    VkDescriptorPool furnishing_gradient_pool_{};
    VkDescriptorSet furnishing_gradient_set_{};
    Buffer furnishing_gradient_buffer_;
    void* furnishing_gradient_mapping_{};
    uint32_t furnishing_gradient_capacity_{};
    std::vector<FurnishingGradientConstants> furnishing_gradient_materials_;
    VkDescriptorSetLayout resident_face_layout_{};
    VkDescriptorPool resident_face_pool_{};
    VkDescriptorSet resident_face_set_{};
    Buffer resident_face_buffer_;
    void* resident_face_mapping_{};
    uint32_t resident_face_capacity_{};
    std::vector<ResidentFaceConstants> resident_face_materials_;
    VkDescriptorSetLayout house_window_layout_{};
    VkDescriptorPool house_window_pool_{};
    VkDescriptorSet house_window_set_{};
    Buffer house_window_buffer_;
    void* house_window_mapping_{};
    uint32_t house_window_capacity_{};
    std::vector<HouseWindowMaterial> house_window_materials_;
    VkDescriptorSetLayout soft_depth_layout_{};
    VkDescriptorPool soft_depth_pool_{};
    VkDescriptorSet soft_depth_set_{};
    Buffer soft_depth_uniform_;
    void* soft_depth_mapping_{};
    Buffer particle_material_buffer_;
    void* particle_material_mapping_{};
    std::vector<uint32_t> particle_material_instances_;
    std::vector<UnderwaterParticleState> underwater_particles_;
    VkDescriptorSetLayout grass_layout_{};
    VkDescriptorPool grass_pool_{};
    VkDescriptorSet grass_set_{};
    std::optional<std::uint32_t> bound_grass_edge_;
    Buffer grass_buffer_;
    void* grass_mapping_{};
    VkDescriptorSetLayout field_grass_layout_{};
    VkDescriptorPool field_grass_pool_{};
    VkDescriptorSet field_grass_set_{};
    Buffer field_grass_buffer_;
    void* field_grass_mapping_{};
    bool field_grass_wind_active_{};
    Buffer readback_;
    void* readback_mapping_{};
    std::vector<MeshOffsets> offsets_;
    std::vector<Bounds> bounds_;
    std::vector<std::vector<JointRestBounds>> skin_bounds_;
    std::vector<CachedBounds> world_bounds_;
    std::array<float, 16> bounded_camera_{};
    DrumParameters bounded_drum_{};
    std::vector<Instance> visible_;
    std::vector<Instance> refractive_placements_;
    std::vector<Instance> translucent_ocean_placements_;
    std::vector<Instance> furnishing_rings_;
    bool submission_unfinished_{};
    bool image_ready_{};
    bool timed_shadows_{};
};

namespace {
constexpr VkSpecializationMapEntry linear_sky_entry{0, 0, sizeof(VkBool32)};
constexpr VkBool32 linear_sky_enabled = VK_TRUE;
constexpr VkSpecializationInfo linear_sky_stage{1, &linear_sky_entry, sizeof(linear_sky_enabled), &linear_sky_enabled};
}

#include "sky_capture/atmosphere_vulkan.inc"
#include "sky_capture/park_probe_vulkan.inc"
#include "sky_capture/room_probe_vulkan.inc"
#include "sky_capture/room_probe_opaque_vulkan.inc"
#include "sky_capture/home_room_probe_black_vulkan.inc"
#include "sky_capture/home_room_probe_finish_vulkan.inc"
#include "sky_capture/home_room_probe_shell_vulkan.inc"
#include "sky_capture/home_room_probe_vulkan.inc"
#include "park_surface_vulkan.inc"
#include "sky_capture/park_cloud_vulkan.inc"
#include "sky_capture/vr_moon_vulkan.inc"
#include "sky_capture/sky_tone_vulkan.inc"

OffscreenRenderer::Impl::~Impl() {
    if (device_) {
        if (!borrowed_)
            vkDeviceWaitIdle(device_);
        else if (submission_unfinished_)
            vkWaitForFences(device_, 1, &finished_, VK_TRUE, UINT64_MAX);
        destroy_texture_upload();
        vkDestroyCommandPool(device_, command_pool_, nullptr);
        vkDestroyFence(device_, finished_, nullptr);
        vkDestroyQueryPool(device_, timestamps_, nullptr);
        probe_cloud_.reset();
        probe_terrain_.reset();
        destroy_park_clouds();
        destroy_vr_moon();
        destroy_sky_tone();
        destroy_pipeline(skinned_indoor_surface_);
        destroy_pipeline(indoor_surface_);
        destroy_pipeline(indoor_skylight_);
        destroy_pipeline(indoor_light_mask_);
        vkDestroyDescriptorPool(device_, indoor_surface_pool_, nullptr);
        vkDestroyDescriptorSetLayout(device_, indoor_surface_layout_, nullptr);
        vkDestroySampler(device_, room_projection_.sampler, nullptr);
        destroy_buffer(indoor_surface_uniform_);
        destroy_buffer(indoor_local_lights_buffer_);
        destroy_pipeline(skinned_park_surface_);
        destroy_pipeline(park_surface_);
        destroy_pipeline(skinned_park_emissive_surface_);
        destroy_pipeline(skinned_park_indexed_emissive_surface_);
        destroy_pipeline(park_indexed_emissive_surface_);
        destroy_pipeline(skinned_park_tint_surface_);
        destroy_pipeline(park_tint_surface_);
        destroy_pipeline(skinned_park_vertex_tint_surface_);
        destroy_pipeline(park_vertex_tint_surface_);
        destroy_pipeline(park_emissive_surface_);
        vkDestroyDescriptorSetLayout(device_, park_emissive_map_layout_, nullptr);
        for (auto& material : park_wearables_)
            for (auto& pipeline : material.pipeline) destroy_pipeline(pipeline);
        vkDestroyDescriptorPool(device_, park_surface_pool_, nullptr);
        vkDestroyDescriptorSetLayout(device_, park_surface_scene_layout_, nullptr);
        destroy_buffer(park_surface_uniform_);
        probe_atlas_.reset();
        probe_cube_.reset();
        destroy_home_room_probe();
        destroy_pipeline(home_room_probe_black_pipeline_);
        destroy_buffer(home_room_probe_black_.geometry);
        destroy_pipeline(room_probe_pipeline_);
        destroy_room_probe_opaque();
        room_probe_scene_atlas_.reset();
        room_probe_scene_cube_.reset();
        home_room_probe_atlas_.reset();
        home_room_probe_cube_.reset();
        room_probe_atlas_.reset();
        room_probe_cube_.reset();
        for (const auto& proxy : room_probe_proxies_) destroy_buffer(proxy.geometry);
        destroy_sky_resources();
        destroy_pipeline(grass_);
        destroy_pipeline(grass_detail_);
        destroy_pipeline(grass_edge_);
        destroy_pipeline(foliage_);
        destroy_pipeline(masked_foliage_);
        destroy_pipeline(field_grass_);
        destroy_pipeline(field_grass_shadow_);
        for (auto& pipeline : field_grass_material_) destroy_pipeline(pipeline);
        for (auto& pipeline : plant_color_) destroy_pipeline(pipeline);
        for (auto& pipeline : plant_depth_) destroy_pipeline(pipeline);
        destroy_pipeline(skinned_foliage_);
        destroy_pipeline(skinned_masked_foliage_);
        destroy_pipeline(sprite_);
        destroy_pipeline(camera_filter_);
        destroy_pipeline(skinned_alpha_blend_);
        destroy_pipeline(skinned_masked_);
        destroy_pipeline(skinned_textured_);
        destroy_pipeline(masked_);
        destroy_pipeline(alpha_blend_);
        destroy_pipeline(emissive_);
        destroy_pipeline(surface_emission_);
        destroy_pipeline(skinned_surface_emission_);
        destroy_pipeline(surface_emission_edge_);
        destroy_pipeline(skinned_surface_emission_edge_);
        destroy_pipeline(surface_emission_cutout_);
        destroy_pipeline(skinned_surface_emission_cutout_);
        destroy_pipeline(resident_face_);
        destroy_pipeline(skinned_resident_face_);
        destroy_pipeline(soft_depth_);
        destroy_pipeline(skinned_furnishing_gradient_);
        destroy_pipeline(furnishing_gradient_);
        destroy_pipeline(skinned_view_glass_);
        destroy_pipeline(view_glass_);
        destroy_pipeline(skinned_soft_depth_);
        destroy_pipeline(depth_biased_particle_);
        destroy_pipeline(wisp_outer_);
        destroy_pipeline(wisp_inner_);
        destroy_pipeline(wisp_flame_);
        destroy_pipeline(mapped_particle_);
        destroy_pipeline(additive_mapped_particle_);
        destroy_pipeline(underwater_ring_);
        destroy_pipeline(soft_depth_multiply_);
        destroy_pipeline(house_entrance_);
        destroy_pipeline(house_window_);
        destroy_pipeline(room_environment_);
        for (const auto& family : furnishing_uv_pipelines_)
            for (const auto& pipeline : family) destroy_pipeline(pipeline);
        for (const auto& pipeline : masked_furnishing_uv_) destroy_pipeline(pipeline);
        destroy_pipeline(textured_);
        destroy_pipeline(flat_);
        destroy_pipeline(water_);
        destroy_pipeline(river_wave_);
        destroy_pipeline(river_wave_fish_);
        destroy_pipeline(water_fish_);
        destroy_pipeline(ocean_);
        destroy_pipeline(ocean_fish_);
        destroy_pipeline(ocean_translucent_);
        for (auto* stock : {&ocean_stock_, &ocean_fish_stock_, &ocean_translucent_stock_, &river_wave_stock_,
                            &river_wave_fish_stock_})
            destroy_pipeline(*stock);
        destroy_pipeline(shoreline_foam_);
        destroy_pipeline(waterfall_);
        destroy_pipeline(riverbed_);
        destroy_pipeline(seabed_);
        destroy_pipeline(seabed_stock_);
        destroy_pipeline(fish_mask_);
        destroy_pipeline(furnishing_water_);
        destroy_pipeline(skinned_furnishing_water_);
        destroy_pipeline(park_grass_);
        vkDestroyDescriptorSetLayout(device_, park_grass_material_layout_, nullptr);
        for (const auto& buffer : park_grass_material_buffers_) destroy_buffer(buffer);
        destroy_pipeline(museum_water_);
        destroy_pipeline(furnishing_flow_);
        destroy_pipeline(fountain_jet_);
        destroy_pipeline(furnishing_ring_);
        destroy_pipeline(swimming_wake_);
        destroy_pipeline(furnishing_splash_);
        vkDestroyDescriptorPool(device_, furnishing_pool_, nullptr);
        vkDestroyDescriptorSetLayout(device_, furnishing_layout_, nullptr);
        vkDestroyDescriptorSetLayout(device_, museum_water_layout_, nullptr);
        for (const auto& buffer : museum_water_buffers_) destroy_buffer(buffer);
        vkDestroyDescriptorSetLayout(device_, waterfall_layout_, nullptr);
        vkDestroyDescriptorSetLayout(device_, riverbed_layout_, nullptr);
        vkDestroySampler(device_, riverbed_mirror_v_sampler_, nullptr);
        for (const auto& buffer : waterfall_buffers_) destroy_buffer(buffer);
        for (const auto& buffer : riverbed_buffers_) destroy_buffer(buffer);
        vkDestroySampler(device_, furnishing_color_sampler_, nullptr);
        vkDestroySampler(device_, furnishing_depth_sampler_, nullptr);
        vkDestroyRenderPass(device_, furnishing_prepare_pass_, nullptr);
        vkDestroyRenderPass(device_, furnishing_resume_pass_, nullptr);
        vkDestroyRenderPass(device_, postprocess_resume_pass_, nullptr);
        vkDestroyRenderPass(device_, menu_preview_pass_, nullptr);
        vkDestroyFramebuffer(device_, furnishing_ring_target_, nullptr);
        vkDestroyRenderPass(device_, furnishing_ring_pass_, nullptr);
        destroy_image(furnishing_color_);
        destroy_image(furnishing_depth_);
        destroy_image(furnishing_ring_height_);
        if (furnishing_mapping_) vkUnmapMemory(device_, furnishing_uniform_.memory);
        destroy_buffer(furnishing_uniform_);
        if (river_wave_mapping_) vkUnmapMemory(device_, river_wave_uniform_.memory);
        destroy_buffer(river_wave_uniform_);
        vkDestroyDescriptorPool(device_, river_wave_pool_, nullptr);
        vkDestroyDescriptorSetLayout(device_, river_wave_layout_, nullptr);
        vkDestroyDescriptorPool(device_, fish_pool_, nullptr);
        vkDestroyDescriptorSetLayout(device_, fish_layout_, nullptr);
        vkDestroySampler(device_, fish_sampler_, nullptr);
        vkDestroyFramebuffer(device_, fish_framebuffer_, nullptr);
        vkDestroyRenderPass(device_, fish_pass_, nullptr);
        destroy_image(fish_depth_);
        destroy_pipeline(shadow_apply_);
        destroy_pipeline(shadow_skinned_masked_);
        destroy_pipeline(shadow_skinned_);
        destroy_pipeline(shadow_masked_);
        destroy_pipeline(shadow_flat_);
        vkDestroyDescriptorPool(device_, shadow_pool_, nullptr);
        vkDestroyDescriptorSetLayout(device_, shadow_layout_, nullptr);
        vkDestroySampler(device_, shadow_sampler_, nullptr);
        vkDestroyFramebuffer(device_, shadow_framebuffer_, nullptr);
        vkDestroyFramebuffer(device_, overhead_framebuffer_, nullptr);
        destroy_image(overhead_depth_);
        vkDestroyRenderPass(device_, shadow_pass_, nullptr);
        destroy_image(shadow_depth_);
        if (material_shadow_mapping_) vkUnmapMemory(device_, material_shadow_uniform_.memory);
        destroy_buffer(material_shadow_uniform_);
        for (auto pool : asset_descriptor_pools_)
            vkDestroyDescriptorPool(device_, pool, nullptr);
        for (auto& entry : wearable_edge_uniforms_) destroy_buffer(entry.second);
        vkDestroyDescriptorSetLayout(device_, park_wearable_map_layout_, nullptr);
        vkDestroyDescriptorPool(device_, texture_pool_, nullptr);
        vkDestroyDescriptorSetLayout(device_, texture_layout_, nullptr);
        vkDestroyDescriptorPool(device_, palette_pool_, nullptr);
        vkDestroyDescriptorSetLayout(device_, palette_layout_, nullptr);
        vkDestroyDescriptorPool(device_, surface_emission_pool_, nullptr);
        vkDestroyDescriptorSetLayout(device_, surface_emission_layout_, nullptr);
        vkDestroyDescriptorSetLayout(device_, surface_map_layout_, nullptr);
        vkDestroyDescriptorPool(device_, furnishing_gradient_pool_, nullptr);
        vkDestroyDescriptorSetLayout(device_, furnishing_gradient_layout_, nullptr);
        vkDestroyDescriptorPool(device_, resident_face_pool_, nullptr);
        vkDestroyDescriptorSetLayout(device_, resident_face_layout_, nullptr);
        vkDestroyDescriptorPool(device_, house_window_pool_, nullptr);
        vkDestroyDescriptorSetLayout(device_, house_window_layout_, nullptr);
        vkDestroyDescriptorPool(device_, soft_depth_pool_, nullptr);
        vkDestroyDescriptorSetLayout(device_, soft_depth_layout_, nullptr);
        vkDestroyDescriptorPool(device_, grass_pool_, nullptr);
        vkDestroyDescriptorSetLayout(device_, grass_layout_, nullptr);
        vkDestroyDescriptorPool(device_, field_grass_pool_, nullptr);
        vkDestroyDescriptorSetLayout(device_, field_grass_layout_, nullptr);
        vkDestroySampler(device_, texture_sampler_, nullptr);
        vkDestroySampler(device_, repeat_anisotropic_sampler_, nullptr);
        vkDestroySampler(device_, clamp_anisotropic_sampler_, nullptr);
        vkDestroySampler(device_, wearable_opacity_sampler_, nullptr);
        vkDestroySampler(device_, clamp_sampler_, nullptr);
        vkDestroySampler(device_, clamp_u_sampler_, nullptr);
        vkDestroySampler(device_, clamp_v_sampler_, nullptr);
        vkDestroySampler(device_, clamp_v_anisotropic_sampler_, nullptr);
        for (const Image& image : texture_images_)
            if (image.handle) destroy_image(image);
        destroy_buffer(texture_upload_);
        vkDestroyFramebuffer(device_, framebuffer_, nullptr);
        vkDestroyRenderPass(device_, render_pass_, nullptr);
        destroy_image(depth_);
        destroy_image(color_);
        if (readback_mapping_)
            vkUnmapMemory(device_, readback_.memory);
        if (instance_mapping_)
            vkUnmapMemory(device_, instances_.memory);
        if (sprite_mapping_)
            vkUnmapMemory(device_, sprites_.memory);
        if (palette_mapping_)
            vkUnmapMemory(device_, palette_buffer_.memory);
        if (surface_emission_mapping_)
            vkUnmapMemory(device_, surface_emission_buffer_.memory);
        if (resident_face_mapping_)
            vkUnmapMemory(device_, resident_face_buffer_.memory);
        if (house_window_mapping_)
            vkUnmapMemory(device_, house_window_buffer_.memory);
        if (soft_depth_mapping_)
            vkUnmapMemory(device_, soft_depth_uniform_.memory);
        if (particle_material_mapping_)
            vkUnmapMemory(device_, particle_material_buffer_.memory);
        if (grass_mapping_)
            vkUnmapMemory(device_, grass_buffer_.memory);
        if (field_grass_mapping_)
            vkUnmapMemory(device_, field_grass_buffer_.memory);
        if (shadow_mapping_)
            vkUnmapMemory(device_, shadow_uniform_.memory);
        if (shadow_instance_mapping_)
            vkUnmapMemory(device_, shadow_instances_.memory);
        destroy_buffer(readback_);
        if (probe_ambient_mapping_)
            vkUnmapMemory(device_, probe_ambient_readback_.memory);
        destroy_buffer(probe_ambient_readback_);
        destroy_buffer(instances_);
        destroy_buffer(sprites_);
        destroy_buffer(palette_buffer_);
        destroy_buffer(surface_emission_buffer_);
        if (furnishing_gradient_mapping_)
            vkUnmapMemory(device_, furnishing_gradient_buffer_.memory);
        destroy_buffer(furnishing_gradient_buffer_);
        destroy_buffer(resident_face_buffer_);
        destroy_buffer(house_window_buffer_);
        destroy_buffer(soft_depth_uniform_);
        destroy_buffer(particle_material_buffer_);
        destroy_buffer(grass_buffer_);
        destroy_buffer(field_grass_buffer_);
        destroy_buffer(shadow_uniform_);
        destroy_buffer(shadow_instances_);
        if (overhead_instance_mapping_) vkUnmapMemory(device_, overhead_instances_.memory);
        destroy_buffer(overhead_instances_);
        while (!staged_geometry_.empty()) discard_staged_asset_geometry(staged_geometry_.begin()->first);
        for (const auto& batch : geometry_batches_) destroy_buffer(batch.buffer);
        destroy_buffer(geometry_);
        if (!borrowed_)
            vkDestroyDevice(device_, nullptr);
    }
    if (instance_)
        vkDestroyInstance(instance_, nullptr);
}

bool OffscreenRenderer::Impl::supports_image(VkPhysicalDevice device, VkFormat format,
                                             VkImageUsageFlags usage, VkExtent2D extent) const {
    VkImageFormatProperties format_properties{};
    const VkResult result = vkGetPhysicalDeviceImageFormatProperties(
        device, format, VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL, usage, 0, &format_properties);
    if (result == VK_ERROR_FORMAT_NOT_SUPPORTED)
        return false;
    check(result, "vkGetPhysicalDeviceImageFormatProperties");
    return extent.width <= format_properties.maxExtent.width && extent.height <= format_properties.maxExtent.height;
}

bool OffscreenRenderer::Impl::supports_textures(VkPhysicalDevice device, std::span<const Texture> textures) const {
    constexpr std::array formats{VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_R8G8B8A8_SRGB, VK_FORMAT_BC5_SNORM_BLOCK,
                                 VK_FORMAT_BC4_UNORM_BLOCK,
                                 VK_FORMAT_BC1_RGBA_UNORM_BLOCK, VK_FORMAT_BC1_RGBA_SRGB_BLOCK,
                                 VK_FORMAT_BC7_UNORM_BLOCK, VK_FORMAT_BC7_SRGB_BLOCK};
    std::array<VkExtent2D, formats.size()> extents{};
    bool uses_blocks = false;
    for (const auto& texture : textures) {
        uses_blocks |= texture_block_bytes(texture) != 0;
        auto& extent = extents[std::ranges::find(formats, texture_format(texture)) - formats.begin()];
        extent.width = std::max(extent.width, texture.width);
        extent.height = std::max(extent.height, texture.height);
    }
    if (uses_blocks) {
        VkPhysicalDeviceFeatures features{};
        vkGetPhysicalDeviceFeatures(device, &features);
        if (!features.textureCompressionBC) return false;
    }
    for (size_t slot = 0; slot < extents.size(); ++slot) {
        if (!extents[slot].width) continue;
        const auto format = formats[slot];
        VkFormatProperties properties{};
        vkGetPhysicalDeviceFormatProperties(device, format, &properties);
        if (!(properties.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT) ||
            !supports_image(device, format, texture_usage, extents[slot])) return false;
    }
    return true;
}

bool OffscreenRenderer::Impl::supports_streamed_block_texture(const Texture& texture) const {
    return bc_compression_ && texture_block_bytes(texture) && valid_texture_encoding(texture) &&
           texture.width && texture.height &&
           supports_textures(physical_, std::span(&texture, 1));
}

bool OffscreenRenderer::Impl::supports_scene(VkPhysicalDevice device,
                                             const VkPhysicalDeviceProperties& properties,
                                             std::span<const Texture> textures) const {
    const auto& limits = properties.limits;
    return extent_.width <= limits.maxFramebufferWidth && extent_.height <= limits.maxFramebufferHeight &&
           supports_image(device, color_format, color_usage(true), extent_) &&
           supports_image(device, depth_format, depth_usage | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                          (reads_opaque_depth() ? VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT : 0),
                          extent_) &&
           (!options_.shadows || supports_image(device, depth_format, sampled_depth_usage, shadow_extent)) &&
           supports_textures(device, textures);
}

void OffscreenRenderer::Impl::use_existing_device(std::span<const Texture> textures) {
    const auto& context = *borrowed_;
    if (!context.device || !context.physical || !context.queue)
        throw std::invalid_argument("incomplete caller Vulkan device context");
    if (!context.bc_compression && std::ranges::any_of(textures, texture_block_bytes))
        throw std::invalid_argument("caller Vulkan device must enable BC texture compression for this catalog");
    vkGetPhysicalDeviceProperties(context.physical, &properties_);
    if (!supports_scene(context.physical, properties_, textures))
        throw std::invalid_argument("caller Vulkan device does not support the native scene formats and extent");
    std::uint32_t count = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(context.physical, &count, nullptr);
    std::vector<VkQueueFamilyProperties> queues(count);
    vkGetPhysicalDeviceQueueFamilyProperties(context.physical, &count, queues.data());
    if (context.queue_family >= count || !queues[context.queue_family].queueCount ||
        !(queues[context.queue_family].queueFlags & VK_QUEUE_GRAPHICS_BIT))
        throw std::invalid_argument("caller Vulkan queue family does not support graphics");
    physical_ = context.physical;
    device_ = context.device;
    queue_ = context.queue;
    bc_compression_ = context.bc_compression;
    sampler_anisotropy_ = context.sampler_anisotropy;
    queue_family_ = context.queue_family;
    timestamp_bits_ = queues[queue_family_].timestampValidBits;
    vkGetPhysicalDeviceMemoryProperties(physical_, &memory_);
}

void OffscreenRenderer::Impl::create_device(std::span<const Texture> textures) {
    if (borrowed_) {
        use_existing_device(textures);
        return;
    }
    VkApplicationInfo app{};
    app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.pApplicationName = "native_scene_renderer";
    app.apiVersion = VK_API_VERSION_1_0;
    VkInstanceCreateInfo instance_info{};
    instance_info.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    instance_info.pApplicationInfo = &app;
    check(vkCreateInstance(&instance_info, nullptr, &instance_), "vkCreateInstance");

    std::vector<VkPhysicalDevice> devices;
    VkResult enumeration = VK_SUCCESS;
    do {
        std::uint32_t count = 0;
        check(vkEnumeratePhysicalDevices(instance_, &count, nullptr), "vkEnumeratePhysicalDevices");
        devices.resize(count);
        if (devices.empty())
            break;
        enumeration = vkEnumeratePhysicalDevices(instance_, &count, devices.data());
        if (enumeration != VK_INCOMPLETE)
            check(enumeration, "vkEnumeratePhysicalDevices");
        devices.resize(count);
    } while (enumeration == VK_INCOMPLETE);

    for (const VkPhysicalDevice candidate : devices) {
        VkPhysicalDeviceProperties candidate_properties{};
        vkGetPhysicalDeviceProperties(candidate, &candidate_properties);
        if (!supports_scene(candidate, candidate_properties, textures))
            continue;

        std::uint32_t queue_count = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(candidate, &queue_count, nullptr);
        std::vector<VkQueueFamilyProperties> queues(queue_count);
        vkGetPhysicalDeviceQueueFamilyProperties(candidate, &queue_count, queues.data());
        for (std::uint32_t i = 0; i < queue_count; ++i) {
            if (queues[i].queueCount && (queues[i].queueFlags & VK_QUEUE_GRAPHICS_BIT)) {
                physical_ = candidate;
                properties_ = candidate_properties;
                queue_family_ = i;
                timestamp_bits_ = queues[i].timestampValidBits;
                break;
            }
        }
        if (physical_)
            break;
    }
    if (!physical_)
        throw std::runtime_error("no Vulkan graphics device supports the requested target and texture formats");

    const float priority = 1.0f;
    VkDeviceQueueCreateInfo queue_info{};
    queue_info.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    queue_info.queueFamilyIndex = queue_family_;
    queue_info.queueCount = 1;
    queue_info.pQueuePriorities = &priority;
    VkDeviceCreateInfo device_info{};
    device_info.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    device_info.queueCreateInfoCount = 1;
    device_info.pQueueCreateInfos = &queue_info;
    VkPhysicalDeviceFeatures available{}, features{};
    vkGetPhysicalDeviceFeatures(physical_, &available);
    features.textureCompressionBC = available.textureCompressionBC;
    features.samplerAnisotropy = available.samplerAnisotropy;
    bc_compression_ = features.textureCompressionBC;
    sampler_anisotropy_ = features.samplerAnisotropy;
    device_info.pEnabledFeatures = &features;
    check(vkCreateDevice(physical_, &device_info, nullptr, &device_), "vkCreateDevice");
    vkGetDeviceQueue(device_, queue_family_, 0, &queue_);
    vkGetPhysicalDeviceMemoryProperties(physical_, &memory_);
}

VkDeviceMemory OffscreenRenderer::Impl::allocate(VkMemoryRequirements requirements,
                                   VkMemoryPropertyFlags properties) const {
    for (std::uint32_t i = 0; i < memory_.memoryTypeCount; ++i) {
        if (!(requirements.memoryTypeBits & (1u << i)) ||
            (memory_.memoryTypes[i].propertyFlags & properties) != properties)
            continue;
        VkMemoryAllocateInfo info{};
        info.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        info.allocationSize = requirements.size;
        info.memoryTypeIndex = i;
        VkDeviceMemory allocation{};
        check(vkAllocateMemory(device_, &info, nullptr, &allocation), "vkAllocateMemory");
        return allocation;
    }
    throw std::runtime_error("no suitable Vulkan memory type");
}

void OffscreenRenderer::Impl::create_buffer(Buffer& buffer, VkDeviceSize size, VkBufferUsageFlags usage) {
    VkBufferCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    info.size = size;
    info.usage = usage;
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    check(vkCreateBuffer(device_, &info, nullptr, &buffer.handle), "vkCreateBuffer");
    VkMemoryRequirements requirements{};
    vkGetBufferMemoryRequirements(device_, buffer.handle, &requirements);
    buffer.memory = allocate(requirements, host_memory);
    check(vkBindBufferMemory(device_, buffer.handle, buffer.memory, 0), "vkBindBufferMemory");
}

void OffscreenRenderer::Impl::create_image(Image& image, VkFormat format, VkImageUsageFlags usage,
                                            VkImageAspectFlags aspect, VkExtent2D extent, uint32_t levels) {
    VkImageCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    info.imageType = VK_IMAGE_TYPE_2D;
    info.format = format;
    info.extent = {extent.width, extent.height, 1};
    info.mipLevels = levels;
    info.arrayLayers = 1;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.usage = usage;
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    check(vkCreateImage(device_, &info, nullptr, &image.handle), "vkCreateImage");
    VkMemoryRequirements requirements{};
    vkGetImageMemoryRequirements(device_, image.handle, &requirements);
    image.memory = allocate(requirements, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    check(vkBindImageMemory(device_, image.handle, image.memory, 0), "vkBindImageMemory");

    VkImageViewCreateInfo view{};
    view.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    view.image = image.handle;
    view.viewType = VK_IMAGE_VIEW_TYPE_2D;
    view.format = format;
    view.subresourceRange = {aspect, 0, levels, 0, 1};
    check(vkCreateImageView(device_, &view, nullptr, &image.view), "vkCreateImageView");
}

void OffscreenRenderer::Impl::destroy_buffer(const Buffer& buffer) const {
    vkDestroyBuffer(device_, buffer.handle, nullptr);
    vkFreeMemory(device_, buffer.memory, nullptr);
}

void OffscreenRenderer::Impl::destroy_image(const Image& image) const {
    vkDestroyImageView(device_, image.view, nullptr);
    vkDestroyImage(device_, image.handle, nullptr);
    vkFreeMemory(device_, image.memory, nullptr);
}

void OffscreenRenderer::Impl::destroy_pipeline(const Pipeline& pipeline) const {
    vkDestroyPipeline(device_, pipeline.handle, nullptr);
    vkDestroyPipelineLayout(device_, pipeline.layout, nullptr);
    vkDestroyShaderModule(device_, pipeline.fragment, nullptr);
    vkDestroyShaderModule(device_, pipeline.vertex, nullptr);
}

VkDeviceSize OffscreenRenderer::Impl::prepare_geometry(std::span<const Mesh> meshes, std::span<const Texture> textures) {
    if (meshes.size() > UINT32_MAX)
        throw std::invalid_argument("too many native scene meshes");
    std::uint64_t vertex_count = 0, index_count = 0;
    offsets_.reserve(meshes.size());
    has_alpha_blend_ = std::ranges::any_of(meshes, &Mesh::alpha_blend);
    const bool needs_bounds = options_.frustum_culling || options_.shadows || has_alpha_blend_;
    if (needs_bounds)
        bounds_.reserve(meshes.size());
    if (options_.frustum_culling)
        skin_bounds_.reserve(meshes.size());
    for (const Mesh& mesh : meshes) {
        if (mesh.positions.empty() || mesh.positions.size() > UINT32_MAX ||
            mesh.indices.empty() || mesh.indices.size() > UINT32_MAX || mesh.indices.size() % 3)
            throw std::invalid_argument("invalid native scene geometry counts");
        if (mesh.plant_wind) throw std::invalid_argument("field plant wind requires streamed meshes");
        if (mesh.field_grass) throw std::invalid_argument("procedural field grass requires streamed meshes");
        if (!std::ranges::all_of(mesh.positions, finite<3>) ||
            std::ranges::any_of(mesh.indices, [&](std::uint32_t index) { return index >= mesh.positions.size(); }))
            throw std::invalid_argument("invalid native scene position or triangle index");
        if (mesh.texture || mesh.foliage) {
            if ((mesh.texture && (*mesh.texture >= textures.size() || textures[*mesh.texture].bc5_signed)) ||
                mesh.texcoords.size() != mesh.positions.size() ||
                !std::ranges::all_of(mesh.texcoords, finite<2>))
                throw std::invalid_argument("invalid native scene texture slot or UV coordinates");
            has_texcoords_ = true;
        } else if (!mesh.texcoords.empty() &&
                   (!ocean_surface(mesh.water) || mesh.texcoords.size() != mesh.positions.size() ||
                    !std::ranges::all_of(mesh.texcoords, finite<2>))) {
            throw std::invalid_argument("native scene UV coordinates require a texture slot");
        }
        if (mesh.alpha_cutoff && (!(mesh.texture || mesh.foliage) || !(*mesh.alpha_cutoff >= 0.0f && *mesh.alpha_cutoff <= 1.0f)))
            throw std::invalid_argument("invalid native scene alpha cutoff");
        if (mesh.joint_count > 256 || mesh.skin.size() != (mesh.joint_count ? mesh.positions.size() : 0) ||
            (mesh.joint_count && !mesh.texture) || !std::ranges::all_of(mesh.skin, [&](const SkinInfluence& vertex) {
                return valid_influence(vertex, mesh.joint_count);
            }))
            throw std::invalid_argument("invalid native scene skin influences");
        has_skin_ = has_skin_ || mesh.joint_count != 0;
        if (mesh.grass) {
            if (mesh.texture || mesh.joint_count || !valid_grass_textures(*mesh.grass, textures))
                throw std::invalid_argument("invalid native grass texture slots or mesh layout");
            has_grass_ = true;
            has_grass_normal_ |= mesh.grass->normal.has_value();
        }
        if (mesh.foliage) {
            if (mesh.texture || mesh.grass || mesh.joint_count || bool(mesh.alpha_cutoff) != bool(mesh.foliage->opacity) ||
                !valid_foliage_textures(*mesh.foliage, textures))
                throw std::invalid_argument("invalid native foliage texture slots or mesh layout");
            has_foliage_ |= !mesh.alpha_cutoff;
            has_masked_foliage_ |= mesh.alpha_cutoff.has_value();
        }
        if (!valid_water_mesh(mesh)) throw std::invalid_argument("invalid native water surface mesh");
        if (mesh.water_mask || mesh.furnishing_water || mesh.museum_water)
            throw std::invalid_argument("water material requires a streamed asset");
        if (mesh.emissive || mesh.surface_emission)
            throw std::invalid_argument("emission material requires a streamed asset");
        if (mesh.resident_face)
            throw std::invalid_argument("resident face material requires a streamed asset");
        if (mesh.soft_depth || mesh.wisp)
            throw std::invalid_argument("soft depth material requires a streamed asset");
        if (mesh.shoreline_foam)
            throw std::invalid_argument("shoreline foam material requires a streamed asset");
        if (mesh.waterfall)
            throw std::invalid_argument("waterfall material requires a streamed asset");
        if (!valid_alpha_blend_mesh(mesh)) throw std::invalid_argument("invalid native alpha-blended mesh");
        if (!valid_vertex_coverage(mesh)) throw std::invalid_argument("invalid native vertex coverage");
        if (!valid_textured_vertex_colors(mesh)) throw std::invalid_argument("invalid native vertex colors");
        has_texcoords_ |= ocean_surface(mesh.water);
        if (mesh.seabed && (!mesh.texture || !mesh.alpha_cutoff || mesh.joint_count || mesh.alpha_blend))
            throw std::invalid_argument("invalid native seabed material");
        has_water_ |= mesh.water != WaterSurface::none;

        if (mesh.positions.size() > INT32_MAX - vertex_count || mesh.indices.size() > UINT32_MAX - index_count)
            throw std::invalid_argument("native scene geometry exceeds indexed draw limits");
        offsets_.push_back({static_cast<std::int32_t>(vertex_count), static_cast<std::uint32_t>(index_count),
                            static_cast<std::uint32_t>(mesh.indices.size()), mesh.texture, mesh.alpha_cutoff,
                            mesh.joint_count, mesh.grass, mesh.foliage, mesh.water, mesh.alpha_blend, 0,
                            mesh.front_faces_only, {}, mesh.rigid_wave});
        offsets_.back().seabed = mesh.seabed;
        if (mesh.seabed_mask && (!mesh.seabed || *mesh.seabed_mask >= textures.size()))
            throw std::invalid_argument("invalid native seabed mask");
        offsets_.back().seabed_mask = mesh.seabed_mask;
        offsets_.back().casts_directional_shadow = mesh.casts_directional_shadow;
        offsets_.back().directional_shadow_only = mesh.directional_shadow_only;
        offsets_.back().directional_shadow_fallback = mesh.directional_shadow_fallback;
        if (!valid_directional_shadow_mesh(mesh)) throw std::invalid_argument("invalid directional shadow geometry");
        vertex_count += mesh.positions.size();
        index_count += mesh.indices.size();
        if (needs_bounds) bounds_.push_back(*local_bounds(mesh.positions));
        if (options_.frustum_culling) skin_bounds_.push_back(joint_rest_bounds(mesh));
    }
    texcoords_offset_ = vertex_count * sizeof(std::array<float, 3>);
    skin_offset_ = texcoords_offset_ + (has_texcoords_ ? vertex_count * sizeof(TexturedVertex) : 0);
    index_offset_ = skin_offset_ + (has_skin_ ? vertex_count * sizeof(SkinInfluence) : 0);
    const auto total = index_offset_ + index_count * sizeof(std::uint32_t);
    if (total > std::numeric_limits<std::size_t>::max())
        throw std::invalid_argument("native scene geometry exceeds addressable size");
    return total;
}

void OffscreenRenderer::Impl::upload_geometry(std::span<const Mesh> meshes, VkDeviceSize total) {
    if (total == 0)
        return;
    create_buffer(geometry_, total, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT);

    void* mapped = nullptr;
    check(vkMapMemory(device_, geometry_.memory, 0, total, 0, &mapped), "vkMapMemory (geometry)");
    auto* bytes = static_cast<std::byte*>(mapped);
    for (std::size_t i = 0; i < meshes.size(); ++i) {
        const Mesh& mesh = meshes[i];
        const auto first_vertex = static_cast<VkDeviceSize>(offsets_[i].first_vertex);
        const auto first_index = static_cast<VkDeviceSize>(offsets_[i].first_index);
        std::memcpy(bytes + first_vertex * sizeof(std::array<float, 3>), mesh.positions.data(),
                    mesh.positions.size() * sizeof(std::array<float, 3>));
        std::memcpy(bytes + index_offset_ + first_index * sizeof(std::uint32_t), mesh.indices.data(),
                    mesh.indices.size() * sizeof(std::uint32_t));
        if (needs_streamed_texcoords(mesh))
            upload_texcoords(bytes + texcoords_offset_ + first_vertex * sizeof(TexturedVertex), mesh);
        if (mesh.joint_count)
            std::memcpy(bytes + skin_offset_ + first_vertex * sizeof(SkinInfluence), mesh.skin.data(),
                        mesh.skin.size() * sizeof(SkinInfluence));
    }
    vkUnmapMemory(device_, geometry_.memory);
}

bool OffscreenRenderer::Impl::grow_upload(Buffer& buffer, void*& mapping, std::uint32_t& used_capacity,
                                          std::uint32_t count, std::uint32_t limit, VkDeviceSize element_size,
                                          VkBufferUsageFlags usage) {
    if (count <= used_capacity) return false;
    const auto capacity = std::min<std::uint64_t>(limit, std::max<std::uint64_t>(count, 2ull * used_capacity));
    Buffer replacement;
    void* replacement_mapping = nullptr;
    try {
        create_buffer(replacement, capacity * element_size, usage);
        check(vkMapMemory(device_, replacement.memory, 0, VK_WHOLE_SIZE, 0, &replacement_mapping),
              "vkMapMemory (frame upload)");
    } catch (...) {
        destroy_buffer(replacement);
        throw;
    }
    if (mapping) vkUnmapMemory(device_, buffer.memory);
    destroy_buffer(buffer);
    buffer = replacement;
    mapping = replacement_mapping;
    used_capacity = static_cast<std::uint32_t>(capacity);
    return true;
}

void OffscreenRenderer::Impl::upload_instances(std::span<const Instance> instances, std::span<const Instance> after) {
    if (instances.empty() && after.empty()) return;
    constexpr auto limit = std::min<std::uint64_t>(UINT32_MAX, std::numeric_limits<std::size_t>::max() / sizeof(Instance));
    if (after.size() > limit || instances.size() > limit - after.size())
        throw std::invalid_argument("too many native scene instances");
    grow_upload(instances_, instance_mapping_, instance_capacity_, static_cast<std::uint32_t>(instances.size() + after.size()),
                static_cast<std::uint32_t>(limit), sizeof(Instance), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
    if (!instances.empty()) std::memcpy(instance_mapping_, instances.data(), instances.size_bytes());
    if (!after.empty())
        std::memcpy(static_cast<std::byte*>(instance_mapping_) + instances.size_bytes(), after.data(), after.size_bytes());
}

void OffscreenRenderer::Impl::upload_palette(std::span<const BoneMatrix> palette, std::span<const BoneMatrix> after) {
    if (palette.empty() && after.empty()) return;
    const auto limit = std::min<VkDeviceSize>(max_bone_matrices, properties_.limits.maxStorageBufferRange / sizeof(BoneMatrix));
    if (after.size() > limit || palette.size() > limit - after.size())
        throw std::invalid_argument("too many native bone matrices");
    if (grow_upload(palette_buffer_, palette_mapping_, palette_capacity_, static_cast<std::uint32_t>(palette.size() + after.size()),
                    static_cast<std::uint32_t>(limit), sizeof(BoneMatrix), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT))
        write_buffer_descriptor(palette_set_, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, palette_buffer_,
                                VkDeviceSize{palette_capacity_} * sizeof(BoneMatrix));
    if (!palette.empty()) std::memcpy(palette_mapping_, palette.data(), palette.size_bytes());
    if (!after.empty())
        std::memcpy(static_cast<std::byte*>(palette_mapping_) + palette.size_bytes(), after.data(), after.size_bytes());
}

void OffscreenRenderer::Impl::upload_surface_emission(std::span<const SurfaceEmissionConstants> materials) {
    const auto count = surface_frame_slots + surface_emission_materials_.size() + materials.size();
    const auto limit = properties_.limits.maxStorageBufferRange / sizeof(SurfaceEmissionConstants);
    if (count > limit) throw std::length_error("too many opaque emission materials");
    if (grow_upload(surface_emission_buffer_, surface_emission_mapping_, surface_emission_capacity_, static_cast<uint32_t>(count),
                    static_cast<uint32_t>(limit), sizeof(SurfaceEmissionConstants), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT)) {
        write_buffer_descriptor(surface_emission_set_, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, surface_emission_buffer_,
                                VkDeviceSize{surface_emission_capacity_} * sizeof(SurfaceEmissionConstants));
        if (!surface_emission_materials_.empty())
            std::memcpy(static_cast<SurfaceEmissionConstants*>(surface_emission_mapping_) + surface_frame_slots,
                        surface_emission_materials_.data(),
                        surface_emission_materials_.size() * sizeof(SurfaceEmissionConstants));
    }
    auto* output = static_cast<SurfaceEmissionConstants*>(surface_emission_mapping_);
    std::memcpy(output + surface_frame_slots + surface_emission_materials_.size(), materials.data(), materials.size_bytes());
}

void OffscreenRenderer::Impl::upload_furnishing_gradients(std::span<const FurnishingGradientConstants> materials) {
    const auto old_size = furnishing_gradient_materials_.size();
    const auto count = surface_frame_slots + old_size + materials.size();
    const auto limit = properties_.limits.maxStorageBufferRange / sizeof(FurnishingGradientConstants);
    if (count > limit) throw std::length_error("too many furnishing gradient materials");
    if (grow_upload(furnishing_gradient_buffer_, furnishing_gradient_mapping_, furnishing_gradient_capacity_,
                    static_cast<uint32_t>(count), static_cast<uint32_t>(limit),
                    sizeof(FurnishingGradientConstants), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT)) {
        write_buffer_descriptor(furnishing_gradient_set_, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, furnishing_gradient_buffer_,
                                VkDeviceSize{furnishing_gradient_capacity_} * sizeof(FurnishingGradientConstants));
        if (old_size)
            std::memcpy(static_cast<FurnishingGradientConstants*>(furnishing_gradient_mapping_) + surface_frame_slots,
                        furnishing_gradient_materials_.data(), old_size * sizeof(FurnishingGradientConstants));
    }
    auto* output = static_cast<FurnishingGradientConstants*>(furnishing_gradient_mapping_);
    std::memcpy(output + surface_frame_slots + old_size, materials.data(), materials.size_bytes());
    furnishing_gradient_materials_.insert(furnishing_gradient_materials_.end(), materials.begin(), materials.end());
}

void OffscreenRenderer::Impl::upload_resident_faces(std::span<const ResidentFaceConstants> materials) {
    const auto old_size = resident_face_materials_.size();
    const auto count = surface_frame_slots + old_size + materials.size();
    const auto limit = properties_.limits.maxStorageBufferRange / sizeof(ResidentFaceConstants);
    if (count > limit) throw std::length_error("too many resident face materials");
    if (grow_upload(resident_face_buffer_, resident_face_mapping_, resident_face_capacity_, static_cast<uint32_t>(count),
                    static_cast<uint32_t>(limit), sizeof(ResidentFaceConstants), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT)) {
        write_buffer_descriptor(resident_face_set_, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, resident_face_buffer_,
                                VkDeviceSize{resident_face_capacity_} * sizeof(ResidentFaceConstants));
        if (old_size)
            std::memcpy(static_cast<ResidentFaceConstants*>(resident_face_mapping_) + surface_frame_slots,
                        resident_face_materials_.data(), old_size * sizeof(ResidentFaceConstants));
    }
    auto* output = static_cast<ResidentFaceConstants*>(resident_face_mapping_);
    std::memcpy(output + surface_frame_slots + old_size, materials.data(), materials.size_bytes());
    resident_face_materials_.insert(resident_face_materials_.end(), materials.begin(), materials.end());
}

void OffscreenRenderer::Impl::upload_house_windows(std::span<const HouseWindowMaterial> materials) {
    constexpr uint32_t frame_slot = 1;
    const auto old_size = house_window_materials_.size();
    const auto count = frame_slot + old_size + materials.size();
    const auto limit = properties_.limits.maxStorageBufferRange / sizeof(HouseWindowMaterial);
    if (count > limit) throw std::length_error("too many house window materials");
    if (grow_upload(house_window_buffer_, house_window_mapping_, house_window_capacity_, static_cast<uint32_t>(count),
                    static_cast<uint32_t>(limit), sizeof(HouseWindowMaterial), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT)) {
        write_buffer_descriptor(house_window_set_, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, house_window_buffer_,
                                VkDeviceSize{house_window_capacity_} * sizeof(HouseWindowMaterial));
        if (old_size)
            std::memcpy(static_cast<HouseWindowMaterial*>(house_window_mapping_) + frame_slot,
                        house_window_materials_.data(), old_size * sizeof(HouseWindowMaterial));
    }
    auto* output = static_cast<HouseWindowMaterial*>(house_window_mapping_);
    std::memcpy(output + frame_slot + old_size, materials.data(), materials.size_bytes());
}

void OffscreenRenderer::Impl::upload_textures(std::span<const Texture> textures, VkDeviceSize total,
                                              std::span<const uint32_t> image_sources,
                                              std::span<const StreamedTextureDigest> digests) {
    const auto first_texture = texture_images_.size();
    texture_images_.resize(first_texture + textures.size());
    for (size_t i = 0; i < digests.size(); ++i) {
        const auto slot = first_texture + i;
        if (image_sources[i] != slot) continue;
        auto staged = staged_texture_images_.extract(streamed_texture_key(textures[i], digests[i]));
        if (!staged.empty()) texture_images_[slot] = staged.mapped().image;
    }
    upload_texture_images(textures, std::span(texture_images_).subspan(first_texture), total, image_sources);
}

void OffscreenRenderer::Impl::upload_texture_images(std::span<const Texture> textures, std::span<Image> images,
                                                    VkDeviceSize total, std::span<const uint32_t> image_sources) {
    upload_texture_payloads(textures, images, total, image_sources);
}

template<class Upload>
void OffscreenRenderer::Impl::upload_texture_payloads(std::span<const Upload> textures, std::span<Image> images,
                                                      VkDeviceSize total, std::span<const uint32_t> image_sources) {
    size_t copy_count = 0;
    std::vector<VkImageMemoryBarrier> barriers;
    std::vector<size_t> upload_slots;
    barriers.reserve(textures.size());
    upload_slots.reserve(textures.size());
    for (std::size_t i = 0; i < textures.size(); ++i) {
        const auto& texture = textures[i];
        auto& image = images[i];
        if (!image_sources.empty() && &texture_images_[image_sources[i]] != &image) {
            // Each slot still gets its own sampler and descriptor. Only the image is shared.
            image.view = texture_images_[image_sources[i]].view;
            continue;
        }
        if (image.handle) continue;
        const auto levels = 1u + static_cast<uint32_t>(texture.lower_mips.size());
        copy_count += levels;
        upload_slots.push_back(i);
        create_image(image, texture_format(texture), texture_usage, VK_IMAGE_ASPECT_COLOR_BIT,
                     {texture.width, texture.height}, levels);
        auto& barrier = barriers.emplace_back();
        barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.image = image.handle;
        barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, levels, 0, 1};
    }
    if (barriers.empty()) return;

    std::vector<VkBufferImageCopy> copies;
    copies.reserve(copy_count);
    create_buffer(texture_upload_, total, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
    void* mapped = nullptr;
    check(vkMapMemory(device_, texture_upload_.memory, 0, total, 0, &mapped), "vkMapMemory (textures)");
    auto* bytes = static_cast<std::byte*>(mapped);
    VkDeviceSize offset = 0;
    for (const auto i : upload_slots) {
        const auto& texture = textures[i];
        offset = texture_offset(offset, texture);
        uint32_t level = 0;
        const auto stage_level = [&](std::span<const uint8_t> pixels) {
            std::memcpy(bytes + offset, pixels.data(), pixels.size());
            VkBufferImageCopy copy{};
            copy.bufferOffset = offset;
            copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level, 0, 1};
            copy.imageExtent = {std::max(1u, texture.width >> level), std::max(1u, texture.height >> level), 1};
            copies.push_back(copy);
            offset += pixels.size();
            ++level;
        };
        stage_level(texture.rgba);
        for (const auto& pixels : texture.lower_mips) stage_level(pixels);
    }
    vkUnmapMemory(device_, texture_upload_.memory);

    VkCommandBufferBeginInfo begin{};
    begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    check(vkBeginCommandBuffer(commands_, &begin), "vkBeginCommandBuffer (textures)");
    const auto count = static_cast<std::uint32_t>(barriers.size());
    vkCmdPipelineBarrier(commands_, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                         0, 0, nullptr, 0, nullptr, count, barriers.data());
    size_t first_copy = 0;
    for (auto& barrier : barriers) {
        const auto levels = barrier.subresourceRange.levelCount;
        vkCmdCopyBufferToImage(commands_, texture_upload_.handle, barrier.image,
                               VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, levels, copies.data() + first_copy);
        first_copy += levels;
        barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    }
    vkCmdPipelineBarrier(commands_, VK_PIPELINE_STAGE_TRANSFER_BIT,
                         VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                         0, 0, nullptr, 0, nullptr, count, barriers.data());
    submit_commands();
    destroy_buffer(texture_upload_);
    texture_upload_ = {};
}

#include "streamed_texture_upload.inc"

void OffscreenRenderer::Impl::validate_streamed_asset_texture(const Texture& texture) const {
    if ((texture.repeat_v && !texture.clamp) || (texture.clamp_v && texture.clamp) ||
        !texture.width || !texture.height || texture.width > 8192 || texture.height > 8192 ||
        (texture_block_bytes(texture) && !supports_streamed_block_texture(texture)) ||
        texture_payload_bytes(texture) != texture.rgba.size() || !valid_texture_mips(texture))
        throw std::invalid_argument("unsupported streamed asset texture");
}

VkDeviceSize OffscreenRenderer::Impl::staged_texture_bytes() const {
    VkDeviceSize bytes = 0;
    for (const auto& [key, pending] : pending_texture_uploads_) bytes += pending.bytes;
    for (const auto& [key, stage] : staged_texture_images_) bytes += stage.bytes;
    return bytes;
}

StreamedTextureStage OffscreenRenderer::Impl::stage_asset_textures(std::span<const Texture> textures,
    std::span<const StreamedTextureDigest> digests, size_t byte_budget) {
    if (textures.size() != digests.size() || (!textures.empty() && !texture_layout_))
        throw std::invalid_argument("staged textures require a digest for each texture");
    if (!poll_texture_upload()) return {};
    for (size_t i = 0; i < textures.size(); ++i) {
        const auto& texture = textures[i];
        const auto key = streamed_texture_key(texture, digests[i]);
        if (streamed_texture_images_.contains(key)) {
            // A regular registration may have finished while this image was suspended.
            const auto pending = pending_texture_uploads_.extract(key);
            if (!pending.empty()) destroy_image(pending.mapped().image);
            continue;
        }
        if (staged_texture_images_.contains(key)) continue;
        if (!byte_budget) return {};
        if (!pending_texture_uploads_.contains(key)) {
            validate_streamed_asset_texture(texture);
            const auto bytes = texture_storage_bytes(texture);
            if (bytes > max_streamed_asset_bytes || live_asset_bytes_ + staged_texture_bytes() + bytes +
                staged_geometry_bytes_ > max_streamed_cache_bytes)
                throw std::length_error("staged textures exceed the graphics cache budget");
        }
        return {.submitted_bytes = upload_texture_slice(texture, key, byte_budget)};
    }
    return {.ready = true};
}

StreamedGeometryStage OffscreenRenderer::Impl::stage_asset_geometry(std::span<const Mesh> meshes, uint64_t ticket,
                                                                   size_t byte_budget) {
    if (!ticket) {
        if (!byte_budget || meshes.empty()) return {.ready = meshes.empty()};
        PendingGeometry stage;
        VkDeviceSize vertices{}, indices{};
        bool skin = false, basis = false;
        stage.sources.reserve(meshes.size());
        for (const auto& mesh : meshes) {
            const auto count = mesh.positions.size();
            const auto optional_stream = [&](const auto& values) { return values.empty() || values.size() == count; };
            const auto copies_basis = needs_streamed_basis(mesh, mesh.park_surface.has_value());
            if (!count || count > INT32_MAX - vertices || mesh.indices.empty() || mesh.indices.size() > UINT32_MAX - indices ||
                !optional_stream(mesh.texcoords) || !optional_stream(mesh.vertex_colors) || !optional_stream(mesh.indoor_light_uv) ||
                !optional_stream(mesh.vertex_coverage) || (mesh.joint_count && mesh.skin.size() != count) ||
                (mesh.shoreline_foam && mesh.shoreline_foam_vertices.size() != count) ||
                (mesh.plant_wind && mesh.plant_wind->pivot_weight.size() != count) ||
                (mesh.field_grass && mesh.field_grass->pin.size() != count) ||
                (copies_basis && !mesh.shoreline_foam && !mesh.plant_wind &&
                 (mesh.surface_normals.size() != count || mesh.surface_tangents.size() != count)))
                throw std::invalid_argument("invalid staged mesh streams");
            vertices += count;
            indices += mesh.indices.size();
            skin |= mesh.joint_count != 0;
            basis |= copies_basis || mesh.shoreline_foam || (mesh.soft_depth &&
                (mesh.soft_depth->particle_surface || mesh.soft_depth->wisp_flame));
            stage.sources.push_back(geometry_source(mesh));
        }
        stage.layout = streamed_geometry_layout(vertices, indices, skin, basis);
        const auto bytes = stage.layout.size;
        if (bytes > max_streamed_asset_bytes || live_asset_bytes_ + staged_geometry_bytes_ + staged_texture_bytes() + bytes >
            max_streamed_cache_bytes)
            throw std::length_error("staged geometry exceeds the graphics cache budget");
        ticket = ++next_geometry_ticket_;
        auto& pending = staged_geometry_.emplace(ticket, std::move(stage)).first->second;
        staged_geometry_bytes_ += bytes;
        try {
            create_buffer(pending.buffer, bytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
            void* memory = nullptr;
            check(vkMapMemory(device_, pending.buffer.memory, 0, bytes, 0, &memory), "vkMapMemory (staged scene geometry)");
            pending.mapping = static_cast<std::byte*>(memory);
        } catch (...) {
            discard_staged_asset_geometry(ticket);
            throw;
        }
    }
    auto& stage = staged_geometry_.at(ticket);
    if (!std::ranges::equal(meshes, stage.sources, {}, geometry_source))
        throw std::invalid_argument("staged geometry ticket refers to a different asset");

    size_t copied = 0;
    while (!stage.ready()) {
        const auto& mesh = meshes[stage.mesh];
        const bool basis = needs_streamed_basis(mesh, mesh.park_surface.has_value());
        if (stage.vertex < mesh.positions.size()) {
            const auto stride = sizeof(std::array<float, 3>) + (needs_streamed_texcoords(mesh) ? sizeof(TexturedVertex) : 0) +
                (mesh.joint_count ? sizeof(SkinInfluence) : 0) + (mesh.shoreline_foam || basis ? sizeof(SurfaceBasis) : 0);
            const auto count = std::min(mesh.positions.size() - stage.vertex, (byte_budget - copied) / stride);
            if (!count) break;
            upload_streamed_vertices(stage.mapping, stage.layout, mesh, stage.first_vertex, stage.vertex, count, basis);
            stage.vertex += count;
            copied += count * stride;
        } else {
            const auto count = std::min(mesh.indices.size() - stage.index, (byte_budget - copied) / sizeof(uint32_t));
            if (!count) break;
            const auto offset = (stage.first_index + stage.index) * sizeof(uint32_t);
            std::memcpy(stage.mapping + stage.layout.index_offset + offset, mesh.indices.data() + stage.index,
                        count * sizeof(uint32_t));
            stage.index += count;
            copied += count * sizeof(uint32_t);
            if (stage.index == mesh.indices.size()) {
                stage.first_vertex += mesh.positions.size();
                stage.first_index += mesh.indices.size();
                stage.vertex = stage.index = 0;
                ++stage.mesh;
            }
        }
    }
    if (stage.ready() && stage.mapping) {
        vkUnmapMemory(device_, stage.buffer.memory);
        stage.mapping = nullptr;
    }
    return {.ticket = ticket, .copied_bytes = copied, .ready = stage.ready()};
}

void OffscreenRenderer::Impl::discard_staged_asset_geometry(uint64_t ticket) {
    const auto pending = staged_geometry_.find(ticket);
    if (pending == staged_geometry_.end()) return;
    const auto& stage = pending->second;
    if (stage.mapping) vkUnmapMemory(device_, stage.buffer.memory);
    destroy_buffer(stage.buffer);
    staged_geometry_bytes_ -= stage.layout.size;
    staged_geometry_.erase(pending);
}

void OffscreenRenderer::Impl::create_texture_descriptors(std::span<const Texture> textures) {
    edge_atlases_.reserve(textures.size());
    for (const auto& texture : textures)
        edge_atlases_.push_back(texture.srgb && texture.clamp && !texture.repeat_v && !texture.bc5_signed);
    VkSamplerCreateInfo sampler{};
    sampler.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    sampler.magFilter = VK_FILTER_LINEAR;
    sampler.minFilter = VK_FILTER_LINEAR;
    sampler.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    sampler.maxLod = VK_LOD_CLAMP_NONE;
    sampler.addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    sampler.addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    sampler.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    check(vkCreateSampler(device_, &sampler, nullptr, &texture_sampler_), "vkCreateSampler");
    if (sampler_anisotropy_) {
        auto anisotropic = sampler;
        anisotropic.anisotropyEnable = VK_TRUE;
        anisotropic.maxAnisotropy = std::min(4.0f, properties_.limits.maxSamplerAnisotropy);
        check(vkCreateSampler(device_, &anisotropic, nullptr, &repeat_anisotropic_sampler_),
              "vkCreateSampler (anisotropic repeat)");
    }
    sampler.addressModeU = sampler.addressModeV = sampler.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    check(vkCreateSampler(device_, &sampler, nullptr, &clamp_sampler_), "vkCreateSampler (clamp)");
    if (sampler_anisotropy_) {
        auto anisotropic = sampler;
        anisotropic.anisotropyEnable = VK_TRUE;
        anisotropic.maxAnisotropy = std::min(4.0f, properties_.limits.maxSamplerAnisotropy);
        check(vkCreateSampler(device_, &anisotropic, nullptr, &clamp_anisotropic_sampler_),
              "vkCreateSampler (anisotropic clamp)");
    }
    if (options_.park_surfaces) {
        auto opacity = sampler;
        opacity.maxLod = 3.0f;
        opacity.anisotropyEnable = sampler_anisotropy_;
        opacity.maxAnisotropy = sampler_anisotropy_ ? std::min(4.0f, properties_.limits.maxSamplerAnisotropy) : 1.f;
        check(vkCreateSampler(device_, &opacity, nullptr, &wearable_opacity_sampler_),
              "vkCreateSampler (Park garment opacity)");
    }
    sampler.addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    check(vkCreateSampler(device_, &sampler, nullptr, &clamp_u_sampler_), "vkCreateSampler (clamp U)");
    sampler.addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    sampler.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    check(vkCreateSampler(device_, &sampler, nullptr, &clamp_v_sampler_), "vkCreateSampler (clamp V)");
    if (sampler_anisotropy_) {
        sampler.anisotropyEnable = VK_TRUE;
        sampler.maxAnisotropy = std::min(4.0f, properties_.limits.maxSamplerAnisotropy);
        check(vkCreateSampler(device_, &sampler, nullptr, &clamp_v_anisotropic_sampler_),
              "vkCreateSampler (anisotropic clamp V)");
    }

    const VkDescriptorSetLayoutBinding binding{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                               1, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo layout{};
    layout.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layout.bindingCount = 1;
    layout.pBindings = &binding;
    check(vkCreateDescriptorSetLayout(device_, &layout, nullptr, &texture_layout_), "vkCreateDescriptorSetLayout");

    const auto count = static_cast<std::uint32_t>(texture_images_.size());
    const VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, count};
    VkDescriptorPoolCreateInfo pool{};
    pool.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pool.maxSets = count;
    pool.poolSizeCount = 1;
    pool.pPoolSizes = &size;
    check(vkCreateDescriptorPool(device_, &pool, nullptr, &texture_pool_), "vkCreateDescriptorPool");

    const std::vector layouts(count, texture_layout_);
    texture_sets_.resize(count);
    VkDescriptorSetAllocateInfo allocation{};
    allocation.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocation.descriptorPool = texture_pool_;
    allocation.descriptorSetCount = count;
    allocation.pSetLayouts = layouts.data();
    check(vkAllocateDescriptorSets(device_, &allocation, texture_sets_.data()), "vkAllocateDescriptorSets");
    for (std::uint32_t i = 0; i < count; ++i)
        write_texture_descriptor(texture_sets_[i], 0, i, sampler_for(textures[i]));
}

VkSampler OffscreenRenderer::Impl::sampler_for(const Texture& texture) const {
    if (texture.clamp_v)
        return texture.anisotropic_4x && clamp_v_anisotropic_sampler_ ? clamp_v_anisotropic_sampler_ : clamp_v_sampler_;
    if (texture.anisotropic_4x && sampler_anisotropy_) {
        if (!texture.clamp && !texture.repeat_v) return repeat_anisotropic_sampler_;
        if (texture.clamp && !texture.repeat_v) return clamp_anisotropic_sampler_;
    }
    return texture.repeat_v ? clamp_u_sampler_ : texture.clamp ? clamp_sampler_ : texture_sampler_;
}

void OffscreenRenderer::Impl::create_descriptor(std::span<const VkDescriptorSetLayoutBinding> bindings,
                                                VkDescriptorSetLayout& layout_handle, VkDescriptorPool& pool_handle,
                                                VkDescriptorSet& set) {
    VkDescriptorSetLayoutCreateInfo layout{};
    layout.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layout.bindingCount = static_cast<std::uint32_t>(bindings.size());
    layout.pBindings = bindings.data();
    check(vkCreateDescriptorSetLayout(device_, &layout, nullptr, &layout_handle), "vkCreateDescriptorSetLayout");

    std::vector<VkDescriptorPoolSize> sizes;
    sizes.reserve(bindings.size());
    for (const auto& binding : bindings)
        sizes.push_back({binding.descriptorType, binding.descriptorCount});
    VkDescriptorPoolCreateInfo pool{};
    pool.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pool.maxSets = 1;
    pool.poolSizeCount = static_cast<std::uint32_t>(sizes.size());
    pool.pPoolSizes = sizes.data();
    check(vkCreateDescriptorPool(device_, &pool, nullptr, &pool_handle), "vkCreateDescriptorPool");

    VkDescriptorSetAllocateInfo allocation{};
    allocation.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocation.descriptorPool = pool_handle;
    allocation.descriptorSetCount = 1;
    allocation.pSetLayouts = &layout_handle;
    check(vkAllocateDescriptorSets(device_, &allocation, &set), "vkAllocateDescriptorSets");
}

void OffscreenRenderer::Impl::write_buffer_descriptor(VkDescriptorSet set, VkDescriptorType type, const Buffer& buffer,
                                                       VkDeviceSize size, uint32_t binding) {
    const VkDescriptorBufferInfo info{buffer.handle, 0, size};
    VkWriteDescriptorSet write{};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = set;
    write.dstBinding = binding;
    write.descriptorCount = 1;
    write.descriptorType = type;
    write.pBufferInfo = &info;
    vkUpdateDescriptorSets(device_, 1, &write, 0, nullptr);
}

void OffscreenRenderer::Impl::write_texture_descriptor(VkDescriptorSet set, std::uint32_t binding,
                                                       std::uint32_t texture, VkSampler sampler) {
    const VkDescriptorImageInfo image{sampler, texture_images_[texture].view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet write{};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = set;
    write.dstBinding = binding;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    write.pImageInfo = &image;
    vkUpdateDescriptorSets(device_, 1, &write, 0, nullptr);
}

void OffscreenRenderer::Impl::create_targets() {
    const bool transfer_output = options_.read_pixels || borrowed_;
    create_image(color_, color_format, color_usage(true), VK_IMAGE_ASPECT_COLOR_BIT, extent_);
    const bool read_depth = reads_opaque_depth();
    const auto usage = depth_usage | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
        (read_depth ? VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT : 0);
    material_shadows_ = options_.shadows && options_.material_shadows &&
        supports_image(physical_, material_shadow_depth_format, usage, extent_) &&
        supports_image(physical_, material_shadow_depth_format, texture_usage, extent_);
    // A depth-only view also serves as the framebuffer's depth/stencil attachment.
    create_image(depth_, opaque_depth_format(), usage, VK_IMAGE_ASPECT_DEPTH_BIT, extent_);
    if (options_.read_pixels) {
        const auto rgba_bytes = static_cast<VkDeviceSize>(extent_.width) * extent_.height * 4;
        create_buffer(readback_, rgba_bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
        check(vkMapMemory(device_, readback_.memory, 0, VK_WHOLE_SIZE, 0, &readback_mapping_),
              "vkMapMemory (readback)");
    }

    std::array<VkAttachmentDescription, 2> attachments{};
    auto& color = attachments[0];
    color.format = color_format;
    color.samples = VK_SAMPLE_COUNT_1_BIT;
    color.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    color.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    color.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    color.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    color.finalLayout = transfer_output ? VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL :
                                         VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    auto& depth = attachments[1];
    depth.format = opaque_depth_format();
    depth.samples = VK_SAMPLE_COUNT_1_BIT;
    depth.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    depth.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    depth.stencilLoadOp = material_shadows_ ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    depth.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    depth.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    depth.finalLayout = read_depth ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL
                                   : VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

    const VkAttachmentReference color_reference{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    const VkAttachmentReference depth_reference{1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    const VkAttachmentReference depth_input{1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    std::array<VkSubpassDescription, 2> subpasses{};
    subpasses[0].pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpasses[0].colorAttachmentCount = 1;
    subpasses[0].pColorAttachments = &color_reference;
    subpasses[0].pDepthStencilAttachment = &depth_reference;
    subpasses[1].pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpasses[1].colorAttachmentCount = 1;
    subpasses[1].pColorAttachments = &color_reference;
    subpasses[1].inputAttachmentCount = 1;
    subpasses[1].pInputAttachments = &depth_input;
    // Streamed translucent assets can arrive after the render pass has been created.
    subpasses[1].pDepthStencilAttachment = &depth_input;
    std::array<VkSubpassDependency, 3> dependencies{};
    uint32_t dependency_count = 0;
    if (read_depth) {
        // The read-only depth layout still has a discard store at pass end.
        dependencies[dependency_count++] = {
            0, 1,
            depth_tests | VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | depth_tests,
            VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
            VK_ACCESS_INPUT_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
            VK_DEPENDENCY_BY_REGION_BIT,
        };
    }
    VkSubpassDependency to_transfer{};
    to_transfer.srcSubpass = read_depth ? 1 : 0;
    to_transfer.dstSubpass = VK_SUBPASS_EXTERNAL;
    to_transfer.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    to_transfer.dstStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT;
    to_transfer.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    to_transfer.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    VkRenderPassCreateInfo pass{};
    pass.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    pass.attachmentCount = static_cast<std::uint32_t>(attachments.size());
    pass.pAttachments = attachments.data();
    if (transfer_output) dependencies[dependency_count++] = to_transfer;
    // Refraction resumes after copying these attachments. Keep the three pass variants compatible.
    dependencies[dependency_count++] = {VK_SUBPASS_EXTERNAL, 0, VK_PIPELINE_STAGE_TRANSFER_BIT,
        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | depth_tests, VK_ACCESS_TRANSFER_READ_BIT,
        VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
            VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, 0};
    pass.subpassCount = read_depth ? 2 : 1;
    pass.pSubpasses = subpasses.data();
    pass.dependencyCount = dependency_count;
    pass.pDependencies = dependencies.data();
    check(vkCreateRenderPass(device_, &pass, nullptr, &render_pass_), "vkCreateRenderPass");
    depth.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    check(vkCreateRenderPass(device_, &pass, nullptr, &furnishing_prepare_pass_), "vkCreateRenderPass (water prepare)");
    depth.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    depth.loadOp = color.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    depth.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    depth.initialLayout = depth.finalLayout;
    color.initialLayout = color.finalLayout;
    check(vkCreateRenderPass(device_, &pass, nullptr, &furnishing_resume_pass_), "vkCreateRenderPass (water resume)");
    depth.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    check(vkCreateRenderPass(device_, &pass, nullptr, &postprocess_resume_pass_), "vkCreateRenderPass (postprocess resume)");
    depth.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    depth.stencilLoadOp = material_shadows_ ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    depth.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    check(vkCreateRenderPass(device_, &pass, nullptr, &menu_preview_pass_), "vkCreateRenderPass (menu model preview)");

    const std::array views{color_.view, depth_.view};
    VkFramebufferCreateInfo framebuffer{};
    framebuffer.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
    framebuffer.renderPass = render_pass_;
    framebuffer.attachmentCount = static_cast<std::uint32_t>(views.size());
    framebuffer.pAttachments = views.data();
    framebuffer.width = extent_.width;
    framebuffer.height = extent_.height;
    framebuffer.layers = 1;
    check(vkCreateFramebuffer(device_, &framebuffer, nullptr, &framebuffer_), "vkCreateFramebuffer");
}

void OffscreenRenderer::Impl::create_furnishing_water_resources() {
    create_image(furnishing_color_, color_format, texture_usage, VK_IMAGE_ASPECT_COLOR_BIT, extent_);
    create_image(furnishing_depth_, opaque_depth_format(), texture_usage, VK_IMAGE_ASPECT_DEPTH_BIT, extent_);
    furnishing_ring_extent_ = {(extent_.width + 1) / 2, (extent_.height + 1) / 2};
    constexpr auto ring_format = VK_FORMAT_R16_SFLOAT;
    create_image(furnishing_ring_height_, ring_format, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                 VK_IMAGE_ASPECT_COLOR_BIT, furnishing_ring_extent_);
    const VkAttachmentDescription height{.format = ring_format, .samples = VK_SAMPLE_COUNT_1_BIT,
        .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR, .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
        .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE, .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED, .finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    const VkAttachmentReference attachment{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    const VkSubpassDescription subpass{.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS,
                                      .colorAttachmentCount = 1, .pColorAttachments = &attachment};
    const std::array dependencies{
        VkSubpassDependency{.srcSubpass = VK_SUBPASS_EXTERNAL, .dstSubpass = 0,
            .srcStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, .dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
            .srcAccessMask = VK_ACCESS_SHADER_READ_BIT, .dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT},
        VkSubpassDependency{.srcSubpass = 0, .dstSubpass = VK_SUBPASS_EXTERNAL,
            .srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, .dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
            .srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, .dstAccessMask = VK_ACCESS_SHADER_READ_BIT},
    };
    const VkRenderPassCreateInfo pass{.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, .attachmentCount = 1,
        .pAttachments = &height, .subpassCount = 1, .pSubpasses = &subpass,
        .dependencyCount = static_cast<uint32_t>(dependencies.size()), .pDependencies = dependencies.data()};
    check(vkCreateRenderPass(device_, &pass, nullptr, &furnishing_ring_pass_), "vkCreateRenderPass (water impact height)");
    const VkFramebufferCreateInfo target{.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, .renderPass = furnishing_ring_pass_,
        .attachmentCount = 1, .pAttachments = &furnishing_ring_height_.view, .width = furnishing_ring_extent_.width,
        .height = furnishing_ring_extent_.height, .layers = 1};
    check(vkCreateFramebuffer(device_, &target, nullptr, &furnishing_ring_target_), "vkCreateFramebuffer (water impact height)");
    const std::array bindings{
        VkDescriptorSetLayoutBinding{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        VkDescriptorSetLayoutBinding{1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        VkDescriptorSetLayoutBinding{2, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        VkDescriptorSetLayoutBinding{3, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        VkDescriptorSetLayoutBinding{4, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        VkDescriptorSetLayoutBinding{5, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        VkDescriptorSetLayoutBinding{6, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        VkDescriptorSetLayoutBinding{7, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
    };
    create_descriptor(bindings, furnishing_layout_, furnishing_pool_, furnishing_set_);
    create_buffer(furnishing_uniform_, sizeof(FurnishingWaterView), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
    check(vkMapMemory(device_, furnishing_uniform_.memory, 0, VK_WHOLE_SIZE, 0, &furnishing_mapping_),
          "vkMapMemory (water view)");
    const VkDescriptorBufferInfo uniform{furnishing_uniform_.handle, 0, sizeof(FurnishingWaterView)};
    const VkSamplerCreateInfo depth_sampler{.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
        .magFilter = VK_FILTER_NEAREST, .minFilter = VK_FILTER_NEAREST, .mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST,
        .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE};
    check(vkCreateSampler(device_, &depth_sampler, nullptr, &furnishing_depth_sampler_), "vkCreateSampler (water depth)");
    auto color_sampler = depth_sampler;
    color_sampler.minFilter = color_sampler.magFilter = VK_FILTER_LINEAR;
    check(vkCreateSampler(device_, &color_sampler, nullptr, &furnishing_color_sampler_), "vkCreateSampler (water color)");
    const std::array images{
        VkDescriptorImageInfo{furnishing_color_sampler_, furnishing_color_.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
        VkDescriptorImageInfo{furnishing_depth_sampler_, furnishing_depth_.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
        VkDescriptorImageInfo{furnishing_color_sampler_, furnishing_ring_height_.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
    };
    const std::array writes{
        VkWriteDescriptorSet{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = furnishing_set_,
                             .dstBinding = 0, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                             .pImageInfo = &images[0]},
        VkWriteDescriptorSet{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = furnishing_set_,
                             .dstBinding = 1, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                             .pImageInfo = &images[1]},
        VkWriteDescriptorSet{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = furnishing_set_,
                             .dstBinding = 2, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
                             .pBufferInfo = &uniform},
        VkWriteDescriptorSet{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = furnishing_set_,
                             .dstBinding = 3, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                             .pImageInfo = &images[2]},
        VkWriteDescriptorSet{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = furnishing_set_,
                             .dstBinding = 4, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                             .pImageInfo = &images[2]},
        VkWriteDescriptorSet{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = furnishing_set_,
                             .dstBinding = 5, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                             .pImageInfo = &images[2]},
        VkWriteDescriptorSet{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = furnishing_set_,
                             .dstBinding = 6, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                             .pImageInfo = &images[2]},
        VkWriteDescriptorSet{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = furnishing_set_,
                             .dstBinding = 7, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                             .pImageInfo = &images[2]},
    };
    vkUpdateDescriptorSets(device_, static_cast<uint32_t>(writes.size()), writes.data(), 0, nullptr);
}

void OffscreenRenderer::Impl::copy_furnishing_water_inputs() {
    const VkImageLayout color_layout = options_.read_pixels || borrowed_ ? VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL
                                                                          : VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    const VkImageLayout depth_layout = reads_opaque_depth() ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL
                                                           : VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    const auto transition = [](const Image& image, VkImageAspectFlags aspect, VkImageLayout from, VkImageLayout to,
                               VkAccessFlags prior, VkAccessFlags next) {
        return VkImageMemoryBarrier{.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .srcAccessMask = prior,
            .dstAccessMask = next, .oldLayout = from, .newLayout = to, .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .image = image.handle,
            .subresourceRange = {aspect, 0, 1, 0, 1}};
    };
    const auto color_aspect = VK_IMAGE_ASPECT_COLOR_BIT, depth_aspect = VK_IMAGE_ASPECT_DEPTH_BIT;
    const VkImageAspectFlags depth_layout_aspects = depth_aspect | (material_shadows_ ? VK_IMAGE_ASPECT_STENCIL_BIT : 0);
    const auto copy_src = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, copy_dst = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    const auto sample = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    const std::array before{
        transition(color_, color_aspect, color_layout, copy_src, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT),
        transition(depth_, depth_layout_aspects, depth_layout, copy_src, VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT),
        transition(furnishing_color_, color_aspect, VK_IMAGE_LAYOUT_UNDEFINED, copy_dst, 0, VK_ACCESS_TRANSFER_WRITE_BIT),
        transition(furnishing_depth_, depth_layout_aspects, VK_IMAGE_LAYOUT_UNDEFINED, copy_dst, 0, VK_ACCESS_TRANSFER_WRITE_BIT),
    };
    const auto attachment_stages = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | depth_tests;
    vkCmdPipelineBarrier(commands_, attachment_stages, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr,
                         static_cast<uint32_t>(before.size()), before.data());
    const auto copy = [&](const Image& from, const Image& to, VkImageAspectFlags aspect) {
        const VkImageCopy region{.srcSubresource = {aspect, 0, 0, 1}, .dstSubresource = {aspect, 0, 0, 1},
                                 .extent = {extent_.width, extent_.height, 1}};
        vkCmdCopyImage(commands_, from.handle, copy_src, to.handle, copy_dst, 1, &region);
    };
    copy(color_, furnishing_color_, color_aspect);
    copy(depth_, furnishing_depth_, depth_aspect);
    const std::array after{
        transition(color_, color_aspect, copy_src, color_layout, VK_ACCESS_TRANSFER_READ_BIT,
                   VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT),
        transition(depth_, depth_layout_aspects, copy_src, depth_layout, VK_ACCESS_TRANSFER_READ_BIT,
                   VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT),
        transition(furnishing_color_, color_aspect, copy_dst, sample, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT),
        transition(furnishing_depth_, depth_layout_aspects, copy_dst, sample, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT),
    };
    vkCmdPipelineBarrier(commands_, VK_PIPELINE_STAGE_TRANSFER_BIT, attachment_stages | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                         0, 0, nullptr, 0, nullptr, static_cast<uint32_t>(after.size()), after.data());
}

void OffscreenRenderer::Impl::copy_postprocess_color() {
    constexpr auto read = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, write = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    constexpr auto sample = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    const auto attachment = options_.read_pixels || borrowed_ ? read : VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    const auto barrier = [](VkImage image, VkAccessFlags from, VkAccessFlags to, VkImageLayout old_layout, VkImageLayout new_layout) {
        return VkImageMemoryBarrier{.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .srcAccessMask = from,
            .dstAccessMask = to, .oldLayout = old_layout, .newLayout = new_layout,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = image, .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
    };
    const std::array before{
        barrier(color_.handle, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT, attachment, read),
        barrier(furnishing_color_.handle, 0, VK_ACCESS_TRANSFER_WRITE_BIT, VK_IMAGE_LAYOUT_UNDEFINED, write),
    };
    constexpr auto stages = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    vkCmdPipelineBarrier(commands_, stages, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr,
                         static_cast<uint32_t>(before.size()), before.data());
    const VkImageSubresourceLayers layer{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    const VkImageCopy copy{.srcSubresource = layer, .dstSubresource = layer, .extent = {extent_.width, extent_.height, 1}};
    vkCmdCopyImage(commands_, color_.handle, read, furnishing_color_.handle, write, 1, &copy);
    const std::array after{
        barrier(color_.handle, VK_ACCESS_TRANSFER_READ_BIT,
                VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, read, attachment),
        barrier(furnishing_color_.handle, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT, write, sample),
    };
    vkCmdPipelineBarrier(commands_, VK_PIPELINE_STAGE_TRANSFER_BIT, stages, 0, 0, nullptr, 0, nullptr,
                         static_cast<uint32_t>(after.size()), after.data());
}

void OffscreenRenderer::Impl::create_sampled_depth_target(Image& image, VkRenderPass& render_pass,
                                                         VkFramebuffer& target, VkExtent2D size) {
    create_image(image, depth_format, sampled_depth_usage, VK_IMAGE_ASPECT_DEPTH_BIT, size);
    VkAttachmentDescription depth{};
    depth.format = depth_format;
    depth.samples = VK_SAMPLE_COUNT_1_BIT;
    depth.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    depth.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    depth.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    depth.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    depth.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    depth.finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
    const VkAttachmentReference depth_reference{0, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    VkSubpassDescription subpass{};
    subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.pDepthStencilAttachment = &depth_reference;
    const VkSubpassDependency to_sample{
        0, VK_SUBPASS_EXTERNAL, depth_tests, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
        VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT, 0,
    };
    VkRenderPassCreateInfo pass{};
    pass.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    pass.attachmentCount = 1;
    pass.pAttachments = &depth;
    pass.subpassCount = 1;
    pass.pSubpasses = &subpass;
    pass.dependencyCount = 1;
    pass.pDependencies = &to_sample;
    check(vkCreateRenderPass(device_, &pass, nullptr, &render_pass), "vkCreateRenderPass (sampled depth)");

    VkFramebufferCreateInfo framebuffer{};
    framebuffer.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
    framebuffer.renderPass = render_pass;
    framebuffer.attachmentCount = 1;
    framebuffer.pAttachments = &image.view;
    framebuffer.width = size.width;
    framebuffer.height = size.height;
    framebuffer.layers = 1;
    check(vkCreateFramebuffer(device_, &framebuffer, nullptr, &target), "vkCreateFramebuffer (sampled depth)");
}

void OffscreenRenderer::Impl::create_shadow_targets() {
    create_sampled_depth_target(shadow_depth_, shadow_pass_, shadow_framebuffer_, shadow_extent);

    VkSamplerCreateInfo sampler{};
    sampler.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    sampler.magFilter = VK_FILTER_LINEAR;
    sampler.minFilter = VK_FILTER_LINEAR;
    sampler.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sampler.addressModeU = sampler.addressModeV = sampler.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sampler.compareEnable = VK_TRUE;
    sampler.compareOp = VK_COMPARE_OP_GREATER;
    check(vkCreateSampler(device_, &sampler, nullptr, &shadow_sampler_), "vkCreateSampler (shadow)");
    const std::array bindings{
        VkDescriptorSetLayoutBinding{0, VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        VkDescriptorSetLayoutBinding{1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        VkDescriptorSetLayoutBinding{2, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
    };
    create_descriptor(bindings, shadow_layout_, shadow_pool_, shadow_set_);
    create_buffer(shadow_uniform_, sizeof(ShadowUniform), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
    check(vkMapMemory(device_, shadow_uniform_.memory, 0, VK_WHOLE_SIZE, 0, &shadow_mapping_), "vkMapMemory (shadow)");
    const std::array images{
        VkDescriptorImageInfo{VK_NULL_HANDLE, depth_.view, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL},
        VkDescriptorImageInfo{shadow_sampler_, shadow_depth_.view, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL},
    };
    const VkDescriptorBufferInfo uniform{shadow_uniform_.handle, 0, sizeof(ShadowUniform)};
    std::array<VkWriteDescriptorSet, bindings.size()> writes{};
    for (size_t i = 0; i < writes.size(); ++i) {
        writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[i].dstSet = shadow_set_;
        writes[i].dstBinding = bindings[i].binding;
        writes[i].descriptorCount = 1;
        writes[i].descriptorType = bindings[i].descriptorType;
        if (i < images.size()) writes[i].pImageInfo = &images[i];
        else writes[i].pBufferInfo = &uniform;
    }
    vkUpdateDescriptorSets(device_, static_cast<uint32_t>(writes.size()), writes.data(), 0, nullptr);
    if (material_shadows_) {
        create_sampled_depth_target(overhead_depth_, shadow_pass_, overhead_framebuffer_, shadow_extent);
        create_buffer(material_shadow_uniform_, sizeof(MaterialShadowUniform), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
        check(vkMapMemory(device_, material_shadow_uniform_.memory, 0, VK_WHOLE_SIZE, 0, &material_shadow_mapping_),
              "vkMapMemory (material shadows)");
    }
}

void OffscreenRenderer::Impl::write_material_shadow_descriptors(VkDescriptorSet set, uint32_t map_binding,
                                                               uint32_t uniform_binding) {
    const VkDescriptorImageInfo image{shadow_sampler_, shadow_depth_.view, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    const VkWriteDescriptorSet write{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set,
        .dstBinding = map_binding, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
        .pImageInfo = &image};
    vkUpdateDescriptorSets(device_, 1, &write, 0, nullptr);
    write_buffer_descriptor(set, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, material_shadow_uniform_,
                            sizeof(MaterialShadowUniform), uniform_binding);
}

void OffscreenRenderer::Impl::write_overhead_descriptor(VkDescriptorSet set, uint32_t binding, VkSampler sampler) {
    const VkDescriptorImageInfo image{sampler ? sampler : shadow_sampler_, overhead_depth_.view,
                                      VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    const VkWriteDescriptorSet write{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set,
        .dstBinding = binding, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
        .pImageInfo = &image};
    vkUpdateDescriptorSets(device_, 1, &write, 0, nullptr);
}

void OffscreenRenderer::Impl::create_fish_targets() {
    create_sampled_depth_target(fish_depth_, fish_pass_, fish_framebuffer_, extent_);
    VkSamplerCreateInfo sampler{};
    sampler.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    sampler.magFilter = VK_FILTER_NEAREST;
    sampler.minFilter = VK_FILTER_NEAREST;
    sampler.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sampler.addressModeU = sampler.addressModeV = sampler.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    check(vkCreateSampler(device_, &sampler, nullptr, &fish_sampler_), "vkCreateSampler (fish depth)");
    const std::array bindings{VkDescriptorSetLayoutBinding{
        0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr}};
    create_descriptor(bindings, fish_layout_, fish_pool_, fish_set_);
    const VkDescriptorImageInfo image{fish_sampler_, fish_depth_.view, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    const VkWriteDescriptorSet write{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = fish_set_,
        .descriptorCount = 1, .descriptorType = bindings.front().descriptorType, .pImageInfo = &image};
    vkUpdateDescriptorSets(device_, 1, &write, 0, nullptr);
}

void OffscreenRenderer::Impl::create_soft_depth_resources() {
    const std::array bindings{
        VkDescriptorSetLayoutBinding{0, VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        VkDescriptorSetLayoutBinding{1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1,
                                     VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        VkDescriptorSetLayoutBinding{2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
    };
    create_descriptor(bindings, soft_depth_layout_, soft_depth_pool_, soft_depth_set_);
    create_buffer(soft_depth_uniform_, sizeof(SoftDepthView), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
    check(vkMapMemory(device_, soft_depth_uniform_.memory, 0, VK_WHOLE_SIZE, 0, &soft_depth_mapping_),
          "vkMapMemory (soft depth)");
    create_buffer(particle_material_buffer_, max_particle_material_motion * sizeof(ParticleMaterialParameters),
                  VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    check(vkMapMemory(device_, particle_material_buffer_.memory, 0, VK_WHOLE_SIZE, 0, &particle_material_mapping_),
          "vkMapMemory (particle materials)");
    const VkDescriptorImageInfo image{VK_NULL_HANDLE, depth_.view, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    const VkDescriptorBufferInfo uniform{soft_depth_uniform_.handle, 0, sizeof(SoftDepthView)};
    const VkDescriptorBufferInfo particles{particle_material_buffer_.handle, 0, VK_WHOLE_SIZE};
    const std::array writes{
        VkWriteDescriptorSet{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = soft_depth_set_,
                             .dstBinding = 0, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT,
                             .pImageInfo = &image},
        VkWriteDescriptorSet{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = soft_depth_set_,
                             .dstBinding = 1, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
                             .pBufferInfo = &uniform},
        VkWriteDescriptorSet{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = soft_depth_set_,
                             .dstBinding = 2, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                             .pBufferInfo = &particles},
    };
    const std::span<const VkWriteDescriptorSet> all(writes);
    const auto active = reads_opaque_depth() ? all : all.subspan(1);
    vkUpdateDescriptorSets(device_, static_cast<uint32_t>(active.size()), active.data(), 0, nullptr);
}

VkShaderModule OffscreenRenderer::Impl::create_shader(std::span<const std::uint32_t> bytecode) const {
    VkShaderModuleCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    info.codeSize = bytecode.size_bytes();
    info.pCode = bytecode.data();
    VkShaderModule shader{};
    check(vkCreateShaderModule(device_, &info, nullptr, &shader), "vkCreateShaderModule");
    return shader;
}

void OffscreenRenderer::Impl::create_pipeline(Pipeline& program, MaterialPass material, bool skinned, bool caster,
                                               bool plant, bool field) {
    using Bytecode = std::span<const std::uint32_t>;
    const bool animated_mask = material == MaterialPass::masked_furnishing_uv;
    const bool masked = material == MaterialPass::masked || material == MaterialPass::masked_foliage || animated_mask;
    const bool foliage = material == MaterialPass::foliage || material == MaterialPass::masked_foliage;
    const bool emissive = material == MaterialPass::emissive;
    const bool surface_edge = material == MaterialPass::surface_emission_edge;
    const bool surface_cutout = material == MaterialPass::surface_emission_cutout;
    const bool surface_emission = material == MaterialPass::surface_emission || surface_edge || surface_cutout;
    const bool resident_face = material == MaterialPass::resident_face;
    const bool furnishing_water = material == MaterialPass::furnishing_water;
    const bool park_grass = material == MaterialPass::park_grass;
    const bool field_grass = material == MaterialPass::field_grass || field;
    const bool museum_water = material == MaterialPass::museum_water;
    const bool fountain_jet = material == MaterialPass::fountain_jet;
    const bool furnishing_flow = material == MaterialPass::furnishing_flow || fountain_jet;
    const bool swimming_wake = material == MaterialPass::swimming_wake;
    const bool furnishing_ring = material == MaterialPass::furnishing_ring || swimming_wake;
    const bool furnishing_splash = material == MaterialPass::furnishing_splash;
    const bool wisp_inner = material == MaterialPass::wisp_inner;
    const bool wisp = wisp_inner || material == MaterialPass::wisp_outer;
    const bool wisp_flame = material == MaterialPass::wisp_flame;
    const bool additive_mapped = material == MaterialPass::additive_mapped_particle;
    const bool underwater_ring = material == MaterialPass::underwater_ring;
    const bool mapped_particle = material == MaterialPass::mapped_particle || additive_mapped;
    const bool depth_biased_particle = material == MaterialPass::depth_biased_particle;
    const bool indoor_skylight = material == MaterialPass::park_indoor_skylight;
    const bool indoor_light_mask = material == MaterialPass::park_indoor_light_mask;
    const bool indoor_surface = material == MaterialPass::park_indoor_surface || indoor_skylight || indoor_light_mask;
    const bool park_masked_wearable = material == MaterialPass::park_masked_wearable;
    const bool park_masked_hair = material == MaterialPass::park_masked_hair;
    const bool park_wearable = material == MaterialPass::park_wearable || park_masked_wearable || park_masked_hair;
    const bool park_indexed_emissive = material == MaterialPass::park_indexed_emissive_surface;
    const bool park_emissive = material == MaterialPass::park_emissive_surface || park_indexed_emissive;
    const bool park_vertex_tint = material == MaterialPass::park_vertex_tint_surface;
    const bool park_tint = material == MaterialPass::park_tint_surface || park_vertex_tint;
    const bool park_surface = material == MaterialPass::park_surface || park_emissive || park_tint || park_wearable ||
                              indoor_surface;
    const bool view_glass = material == MaterialPass::view_glass;
    const bool furnishing_gradient = material == MaterialPass::furnishing_gradient;
    const bool shoreline_foam = material == MaterialPass::shoreline_foam;
    const bool waterfall = material == MaterialPass::waterfall;
    const bool riverbed = material == MaterialPass::riverbed;
    const bool surface_basis = furnishing_gradient || view_glass || surface_edge || resident_face || furnishing_water || museum_water || park_grass || furnishing_flow || furnishing_splash || wisp || park_surface || shoreline_foam || waterfall || riverbed;
    const bool house_entrance = material == MaterialPass::house_entrance;
    const bool house_window = material == MaterialPass::house_window;
    const bool room_environment = material == MaterialPass::room_environment;
    const bool multiply_tint = material == MaterialPass::soft_depth_multiply;
    const bool soft_depth = material == MaterialPass::soft_depth || multiply_tint || house_entrance || furnishing_flow ||
                            furnishing_ring || furnishing_splash || wisp_flame || mapped_particle || depth_biased_particle;
    const bool ocean_translucent = material == MaterialPass::ocean_translucent;
    const bool alpha_blend = material == MaterialPass::alpha_blend || emissive || soft_depth || wisp_inner ||
                             view_glass || ocean_translucent || shoreline_foam || waterfall;
    const bool fish_mask = material == MaterialPass::fish_mask;
    const bool depth_only = caster || fish_mask;
    // The stock seabed variant reads the Park scene's probe atlas from set 1.
    const bool seabed_stock = material == MaterialPass::seabed_stock;
    const bool seabed = material == MaterialPass::seabed || seabed_stock;
    const bool rotating_uv = material == MaterialPass::rotating_furnishing_uv;
    const bool animated_uv = material == MaterialPass::animated_furnishing_uv || rotating_uv || animated_mask;
    const bool textured = furnishing_gradient || material == MaterialPass::masked || material == MaterialPass::textured ||
                          animated_uv || alpha_blend || seabed || underwater_ring ||
                          surface_emission || resident_face || house_window || room_environment || furnishing_water || museum_water || wisp || park_surface;
    const bool grass_detail = material == MaterialPass::grass_detail;
    const bool grass_edge = material == MaterialPass::grass_edge;
    const bool ground = material == MaterialPass::grass || grass_detail || grass_edge;
    const bool sprite = material == MaterialPass::sprite;
    const bool ocean = material == MaterialPass::ocean || material == MaterialPass::ocean_fish || ocean_translucent;
    const bool river_fish = material == MaterialPass::river_wave_fish;
    const bool river_wave = material == MaterialPass::river_wave || river_fish;
    const bool water_fish = material == MaterialPass::water_fish || material == MaterialPass::ocean_fish || river_fish;
    const bool water = material == MaterialPass::water || water_fish || ocean || river_wave;
    const bool shadow_apply = material == MaterialPass::shadow_apply;
    const bool camera_filter = material == MaterialPass::camera_filter;
    const bool fullscreen = shadow_apply || camera_filter;
    const bool material_shadow_receiver = material_shadows_ && (ground || (park_surface && !indoor_surface));
    auto vertex_code = park_grass ? Bytecode(park_grass_vert_spv) : indoor_skylight ? Bytecode(park_indoor_skylight_vert_spv) :
                       indoor_light_mask ? Bytecode(park_indoor_light_mask_vert_spv) :
                             park_vertex_tint ? (skinned ? Bytecode(park_surface_skinned_vertex_tint_vert_spv) :
                                                           Bytecode(park_surface_vertex_tint_vert_spv)) :
                             park_tint ? (skinned ? Bytecode(park_surface_skinned_tint_vert_spv) : Bytecode(park_surface_tint_vert_spv)) :
                             park_surface ? (skinned ? Bytecode(park_surface_skinned_vert_spv) : Bytecode(park_surface_vert_spv)) :
                             sprite ? Bytecode(sprite_vert_spv) :
                             foliage ? (skinned ? Bytecode(terrain_skinned_foliage_vert_spv) : Bytecode(terrain_foliage_vert_spv)) :
                             water ? (ocean ? Bytecode(ocean_surface_vert_spv) : Bytecode(water_surface_vert_spv)) :
                             grass_edge ? Bytecode(terrain_grass_edge_vert_spv) :
                             ground ? Bytecode(terrain_grass_vert_spv) :
                             fountain_jet ? Bytecode(fountain_jet_vert_spv) :
                             shoreline_foam ? Bytecode(shoreline_foam_vert_spv) :
                             waterfall ? Bytecode(waterfall_vert_spv) :
                             riverbed ? Bytecode(riverbed_vert_spv) :
                             surface_basis ? (skinned ? Bytecode(surface_emission_edge_skinned_vert_spv) :
                                                        Bytecode(surface_emission_edge_vert_spv)) :
                             house_entrance ? Bytecode(house_entrance_vert_spv) :
                             wisp_flame ? Bytecode(wisp_flame_vert_spv) :
                             depth_biased_particle ? Bytecode(depth_biased_particle_vert_spv) :
                             skinned ? Bytecode(terrain_skinned_vert_spv) :
                             textured ? Bytecode(terrain_textured_vert_spv) : Bytecode(terrain_vert_spv);
    auto fragment_code = park_grass ? Bytecode(park_grass_frag_spv) : indoor_skylight ? Bytecode(park_indoor_skylight_frag_spv) :
                         indoor_light_mask ? Bytecode(park_indoor_light_mask_frag_spv) :
                         indoor_surface ? Bytecode(park_indoor_surface_frag_spv) :
                         park_masked_wearable ? Bytecode(park_surface_masked_wearable_frag_spv) :
                         park_masked_hair ? Bytecode(park_surface_masked_hair_frag_spv) :
                         park_wearable ? Bytecode(park_surface_wearable_frag_spv) :
                         park_indexed_emissive ? Bytecode(park_surface_indexed_emissive_frag_spv) :
                         park_emissive ? Bytecode(park_surface_emissive_frag_spv) :
                         park_vertex_tint ? Bytecode(park_surface_vertex_tint_frag_spv) :
                         park_tint ? Bytecode(park_surface_tint_frag_spv) :
                         park_surface ? Bytecode(park_surface_frag_spv) : sprite ? Bytecode(sprite_frag_spv) : foliage ? Bytecode(terrain_foliage_frag_spv) :
                                     shoreline_foam ? Bytecode(shoreline_foam_frag_spv) :
                                     waterfall ? Bytecode(waterfall_frag_spv) :
                                     riverbed ? Bytecode(riverbed_frag_spv) :
                                     // Stock water reads the Park set's material shadow bindings when they exist.
                                     ocean_translucent ? (stock_water_variant_
                                                  ? (material_shadows_ ? Bytecode(ocean_translucent_stock_shadow_frag_spv)
                                                                       : Bytecode(ocean_translucent_stock_frag_spv))
                                                  : Bytecode(ocean_translucent_frag_spv)) :
                                     ocean ? (stock_water_variant_
                                                  ? (material_shadows_
                                                         ? (water_fish ? Bytecode(ocean_fish_stock_shadow_frag_spv) : Bytecode(ocean_stock_shadow_frag_spv))
                                                         : (water_fish ? Bytecode(ocean_fish_stock_frag_spv) : Bytecode(ocean_stock_frag_spv)))
                                                  : (water_fish ? Bytecode(ocean_fish_frag_spv) : Bytecode(ocean_frag_spv))) :
                                     river_wave ? (stock_water_variant_
                                                  ? (material_shadows_
                                                         ? (river_fish ? Bytecode(river_fish_stock_shadow_frag_spv) : Bytecode(river_surface_stock_shadow_frag_spv))
                                                         : (river_fish ? Bytecode(river_fish_stock_frag_spv) : Bytecode(river_surface_stock_frag_spv)))
                                                  : (river_fish ? Bytecode(river_fish_frag_spv) : Bytecode(river_surface_frag_spv))) :
                                     water ? (water_fish ? Bytecode(water_fish_frag_spv) : Bytecode(water_surface_frag_spv)) :
                                     museum_water ? Bytecode(museum_water_frag_spv) :
                                     furnishing_water ? Bytecode(furnishing_water_frag_spv) :
                                     furnishing_flow ? Bytecode(furnishing_flow_frag_spv) :
                                     furnishing_ring ? Bytecode(furnishing_ring_frag_spv) :
                                     furnishing_splash ? Bytecode(furnishing_splash_frag_spv) :
                                     grass_edge ? Bytecode(terrain_grass_edge_frag_spv) :
                                     grass_detail ? Bytecode(terrain_grass_detail_frag_spv) :
                                     ground ? Bytecode(terrain_grass_frag_spv) :
                                     seabed ? (seabed_stock ? Bytecode(seabed_stock_frag_spv) : Bytecode(seabed_frag_spv)) :
                                     animated_mask ? Bytecode(furnishing_masked_frag_spv) :
                                     masked ? Bytecode(terrain_masked_frag_spv) :
                                     emissive ? Bytecode(emissive_frag_spv) :
                                     house_entrance ? Bytecode(house_entrance_frag_spv) :
                                     house_window ? Bytecode(house_window_frag_spv) :
                                     room_environment ? Bytecode(room_environment_frag_spv) :
                                     wisp_flame ? Bytecode(wisp_flame_frag_spv) :
                                     mapped_particle ? Bytecode(mapped_particle_frag_spv) :
                                     underwater_ring ? Bytecode(underwater_ring_frag_spv) :
                                     furnishing_gradient ? Bytecode(furnishing_gradient_frag_spv) :
                                     view_glass ? Bytecode(view_glass_frag_spv) :
                                     soft_depth ? Bytecode(soft_depth_frag_spv) :
                                     wisp ? (wisp_inner && reads_opaque_depth() ? Bytecode(wisp_depth_frag_spv) :
                                                                                 Bytecode(wisp_material_frag_spv)) :
                                     resident_face ? Bytecode(resident_face_frag_spv) :
                                     surface_edge ? Bytecode(surface_emission_edge_frag_spv) :
                                     surface_cutout ? Bytecode(surface_emission_cutout_frag_spv) :
                                     surface_emission ? Bytecode(surface_emission_frag_spv) :
                                     textured ? Bytecode(terrain_textured_frag_spv) : Bytecode(terrain_frag_spv);
    if (depth_only) {
        vertex_code = fish_mask ? Bytecode(water_fish_depth_vert_spv) :
            skinned ? (masked ? Bytecode(shadow_skin_mask_vert_spv) : Bytecode(shadow_skin_vert_spv))
                             : (masked ? Bytecode(shadow_rigid_mask_vert_spv) : Bytecode(shadow_rigid_vert_spv));
        fragment_code = masked ? Bytecode(shadow_mask_frag_spv) : Bytecode{};
    }
    if (plant) {
        if (caster) vertex_code = masked ? Bytecode(plant_wind_shadow_mask_vert_spv) : Bytecode(plant_wind_shadow_vert_spv);
        else vertex_code = foliage ? Bytecode(plant_wind_foliage_vert_spv) : Bytecode(plant_wind_textured_vert_spv);
    }
    if (field_grass) {
        if (ground) {
            vertex_code = material_shadow_receiver ?
                (grass_edge ? Bytecode(field_grass_receiver_edge_vert_spv) : Bytecode(field_grass_receiver_vert_spv)) :
                (grass_edge ? Bytecode(field_grass_material_edge_vert_spv) : Bytecode(field_grass_material_vert_spv));
        } else vertex_code = caster ? Bytecode(field_grass_shadow_vert_spv) : Bytecode(field_grass_vert_spv);
    }
    if (shadow_apply) {
        vertex_code = Bytecode(shadow_apply_vert_spv);
        fragment_code = Bytecode(shadow_apply_frag_spv);
    } else if (camera_filter) {
        vertex_code = Bytecode(sky_tone_vert_spv);
        fragment_code = Bytecode(camera_filter_frag_spv);
    } else if (material_shadow_receiver && ground) {
        if (!field_grass)
            vertex_code = grass_edge ? Bytecode(material_shadow_grass_edge_vert_spv) : Bytecode(material_shadow_grass_vert_spv);
        fragment_code = grass_edge ? Bytecode(material_shadow_grass_edge_frag_spv) :
            grass_detail ? Bytecode(material_shadow_grass_detail_frag_spv) : Bytecode(material_shadow_grass_frag_spv);
    } else if (material_shadow_receiver) {
        fragment_code = park_masked_wearable ? Bytecode(material_shadow_park_masked_wearable_frag_spv) :
            park_masked_hair ? Bytecode(material_shadow_park_masked_hair_frag_spv) :
            park_wearable ? Bytecode(material_shadow_park_wearable_frag_spv) :
            park_indexed_emissive ? Bytecode(material_shadow_park_indexed_emissive_frag_spv) :
            park_emissive ? Bytecode(material_shadow_park_emissive_frag_spv) :
            park_vertex_tint ? Bytecode(material_shadow_park_vertex_tint_frag_spv) :
            park_tint ? Bytecode(material_shadow_park_tint_frag_spv) : Bytecode(material_shadow_park_frag_spv);
    }
    program.vertex = create_shader(vertex_code);
    if (!fragment_code.empty()) program.fragment = create_shader(fragment_code);
    std::array<VkPipelineShaderStageCreateInfo, 2> stages{};
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = program.vertex;
    stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = program.fragment;
    stages[1].pName = "main";
    constexpr VkSpecializationMapEntry texture_motion_flag{0, 0, sizeof(uint32_t)};
    const uint32_t texture_motion = static_cast<uint32_t>(rotating_uv ?
        FurnishingUvMotion::uniform_rotation : FurnishingUvMotion::axis_aligned);
    const VkSpecializationInfo texture_motion_stage{1, &texture_motion_flag,
                                                    sizeof(texture_motion), &texture_motion};
    if (animated_uv) stages[1].pSpecializationInfo = &texture_motion_stage;

    constexpr std::uint32_t model = offsetof(Instance, model);
    constexpr std::uint32_t row = 4 * sizeof(float);
    const std::array<VkVertexInputBindingDescription, 5> bindings{{
        {0, sizeof(std::array<float, 3>), VK_VERTEX_INPUT_RATE_VERTEX},
        {1, sizeof(Instance), VK_VERTEX_INPUT_RATE_INSTANCE},
        {2, sizeof(TexturedVertex), VK_VERTEX_INPUT_RATE_VERTEX},
        {3, sizeof(SkinInfluence), VK_VERTEX_INPUT_RATE_VERTEX},
        {4, sizeof(SurfaceBasis), VK_VERTEX_INPUT_RATE_VERTEX},
    }};
    const std::array<VkVertexInputAttributeDescription, 9> attributes{{
        {0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0},
        {1, 1, VK_FORMAT_R32G32B32A32_SFLOAT, model},
        {2, 1, VK_FORMAT_R32G32B32A32_SFLOAT, model + row},
        {3, 1, VK_FORMAT_R32G32B32A32_SFLOAT, model + 2 * row},
        {4, 1, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(Instance, rgba)},
        {5, 2, VK_FORMAT_R32G32B32_SFLOAT, 0},
        {6, 3, VK_FORMAT_R8G8B8A8_UINT, offsetof(SkinInfluence, joints)},
        {7, 3, VK_FORMAT_R8G8B8A8_UINT, offsetof(SkinInfluence, weights)},
        {8, 1, VK_FORMAT_R32_UINT, offsetof(Instance, palette_offset)},
    }};
    const std::array foliage_attributes{attributes[0], attributes[1], attributes[2], attributes[3], attributes[4], attributes[5],
        VkVertexInputAttributeDescription{6, 1, VK_FORMAT_R32_SFLOAT, offsetof(Instance, foliage_v)}};
    std::array<VkVertexInputAttributeDescription, 10> skinned_foliage_attributes{};
    std::ranges::copy(attributes, skinned_foliage_attributes.begin());
    skinned_foliage_attributes.back() = {9, 1, VK_FORMAT_R32_SFLOAT, offsetof(Instance, foliage_v)};
    std::array<VkVertexInputAttributeDescription, 12> surface_attributes{};
    auto shadow_attributes = attributes;
    auto shadow_end = std::remove_if(shadow_attributes.begin(), shadow_attributes.end(),
        [=](const auto& attribute) {
            return ((attribute.location == 4 || attribute.location == 5) && !masked) ||
                   (attribute.location >= 6 && !skinned);
        });
    const VkVertexInputBindingDescription sprite_binding{0, sizeof(Sprite), VK_VERTEX_INPUT_RATE_INSTANCE};
    const std::array<VkVertexInputAttributeDescription, 3> sprite_attributes{{
        {0, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(Sprite, rect)},
        {1, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(Sprite, uv)},
        {2, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(Sprite, rgba)},
    }};
    VkPipelineVertexInputStateCreateInfo vertex_input{};
    vertex_input.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    const bool vertex_texcoords = textured || ocean;
    vertex_input.vertexBindingDescriptionCount = skinned ? 4 : (vertex_texcoords ? 3 : 2);
    vertex_input.pVertexBindingDescriptions = bindings.data();
    vertex_input.vertexAttributeDescriptionCount = ground ? 4 : skinned ? 9 : (vertex_texcoords ? 6 : 5);
    vertex_input.pVertexAttributeDescriptions = attributes.data();
    if (foliage) {
        vertex_input.vertexBindingDescriptionCount = skinned ? 4 : 3;
        vertex_input.vertexAttributeDescriptionCount = static_cast<uint32_t>(skinned ?
            skinned_foliage_attributes.size() : foliage_attributes.size());
        vertex_input.pVertexAttributeDescriptions = skinned ? skinned_foliage_attributes.data() : foliage_attributes.data();
    }
    if (surface_basis) {
        const uint32_t basis = skinned ? 9 : 6;
        std::copy_n(attributes.begin(), basis, surface_attributes.begin());
        if (shoreline_foam) surface_attributes[5].format = VK_FORMAT_R32G32B32_SFLOAT;
        surface_attributes[basis] = {9, 4, VK_FORMAT_R32G32B32_SFLOAT, offsetof(SurfaceBasis, normal)};
        surface_attributes[basis + 1] = {10, 4, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(SurfaceBasis, tangent)};
        vertex_input.vertexBindingDescriptionCount = static_cast<uint32_t>(bindings.size());
        vertex_input.vertexAttributeDescriptionCount = basis + 2;
        if (indoor_skylight || indoor_light_mask || waterfall || riverbed || park_vertex_tint) {
            surface_attributes[5].format = VK_FORMAT_R32G32_SFLOAT;
            surface_attributes[vertex_input.vertexAttributeDescriptionCount++] = {11, 2,
                indoor_light_mask ? VK_FORMAT_R32_UINT : VK_FORMAT_R8G8B8A8_UNORM, 2 * sizeof(float)};
        }
        vertex_input.pVertexAttributeDescriptions = surface_attributes.data();
    }
    if (sprite) {
        vertex_input.vertexBindingDescriptionCount = 1;
        vertex_input.pVertexBindingDescriptions = &sprite_binding;
        vertex_input.vertexAttributeDescriptionCount = static_cast<std::uint32_t>(sprite_attributes.size());
        vertex_input.pVertexAttributeDescriptions = sprite_attributes.data();
    }
    if (depth_only) {
        vertex_input.vertexAttributeDescriptionCount = static_cast<uint32_t>(shadow_end - shadow_attributes.begin());
        vertex_input.pVertexAttributeDescriptions = shadow_attributes.data();
    }
    std::array<VkVertexInputAttributeDescription, 9> plant_attributes{};
    if (plant) {
        auto count = vertex_input.vertexAttributeDescriptionCount;
        std::copy_n(vertex_input.pVertexAttributeDescriptions, count, plant_attributes.begin());
        plant_attributes[count++] = {10, 4, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(SurfaceBasis, tangent)};
        plant_attributes[count++] = {11, 1, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(Instance, plant_wind)};
        vertex_input.vertexBindingDescriptionCount = static_cast<uint32_t>(bindings.size());
        vertex_input.vertexAttributeDescriptionCount = count;
        vertex_input.pVertexAttributeDescriptions = plant_attributes.data();
    }
    std::array<VkVertexInputAttributeDescription, 6> field_grass_attributes{};
    if (field_grass) {
        auto count = vertex_input.vertexAttributeDescriptionCount;
        std::copy_n(vertex_input.pVertexAttributeDescriptions, count, field_grass_attributes.begin());
        field_grass_attributes[count++] = {5, 2, VK_FORMAT_R32G32_SFLOAT, sizeof(float)};
        vertex_input.vertexBindingDescriptionCount = 3;
        vertex_input.vertexAttributeDescriptionCount = count;
        vertex_input.pVertexAttributeDescriptions = field_grass_attributes.data();
    }
    if (fullscreen) {
        vertex_input.vertexBindingDescriptionCount = 0;
        vertex_input.vertexAttributeDescriptionCount = 0;
    }
    VkPipelineInputAssemblyStateCreateInfo assembly{};
    assembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    assembly.topology = sprite ? VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP : VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

    const auto size = caster ? shadow_extent : furnishing_ring ? furnishing_ring_extent_ : extent_;
    const VkViewport viewport{0.0f, 0.0f, static_cast<float>(size.width), static_cast<float>(size.height), 0.0f, 1.0f};
    const VkRect2D area{{0, 0}, size};
    VkPipelineViewportStateCreateInfo viewport_state{};
    viewport_state.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    viewport_state.viewportCount = 1;
    viewport_state.pViewports = &viewport;
    viewport_state.scissorCount = 1;
    viewport_state.pScissors = &area;
    VkPipelineRasterizationStateCreateInfo raster{};
    raster.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    raster.polygonMode = VK_POLYGON_MODE_FILL;
    raster.cullMode = alpha_blend || surface_basis || surface_cutout || house_window || room_environment ?
        VK_CULL_MODE_BACK_BIT : VK_CULL_MODE_NONE;
    if (park_masked_wearable) raster.cullMode = VK_CULL_MODE_NONE;
    if (furnishing_flow || furnishing_ring || furnishing_splash) raster.cullMode = VK_CULL_MODE_NONE;
    raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    raster.lineWidth = 1.0f;
    raster.depthBiasEnable = caster;
    raster.depthBiasConstantFactor = 1.0f;
    raster.depthBiasSlopeFactor = 1.0f;
    VkPipelineMultisampleStateCreateInfo samples{};
    samples.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    samples.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineDepthStencilStateCreateInfo depth{};
    depth.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    depth.depthTestEnable = !sprite && !fullscreen && !furnishing_ring;
    depth.depthWriteEnable = !sprite && !fullscreen && !alpha_blend && !museum_water;
    depth.depthCompareOp = (furnishing_gradient || masked || surface_cutout || alpha_blend || resident_face || house_window || wisp || park_surface || museum_water || park_grass || riverbed) ?
        VK_COMPARE_OP_LESS_OR_EQUAL : VK_COMPARE_OP_LESS;
    if (material_shadows_ && !depth_only && (shadow_apply || depth.depthWriteEnable)) {
        // The nearest opaque surface owns this stencil bit, even when a fallback draw covers a native receiver.
        // The stock seabed programs (2905ec1beeded0ed, 668f14369a81bea2) read no shadow map, so the seabed
        // also opts out of the screen-space shadow.
        const VkStencilOpState stencil{VK_STENCIL_OP_KEEP, shadow_apply ? VK_STENCIL_OP_KEEP : VK_STENCIL_OP_REPLACE,
            VK_STENCIL_OP_KEEP, shadow_apply ? VK_COMPARE_OP_EQUAL : VK_COMPARE_OP_ALWAYS, 1,
            shadow_apply ? 0u : 1u, seabed ? 1u : 0u};
        depth.stencilTestEnable = VK_TRUE;
        depth.front = depth.back = stencil;
    }
    VkPipelineColorBlendAttachmentState rgba{};
    rgba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                          VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    if (sprite || alpha_blend) {
        rgba.blendEnable = VK_TRUE;
        rgba.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
        rgba.dstColorBlendFactor = emissive || (furnishing_ring && !swimming_wake) || wisp_flame || additive_mapped ?
            VK_BLEND_FACTOR_ONE : VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        rgba.colorBlendOp = VK_BLEND_OP_ADD;
        rgba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        rgba.dstAlphaBlendFactor = sprite ? VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA : VK_BLEND_FACTOR_ZERO;
        rgba.alphaBlendOp = VK_BLEND_OP_ADD;
        if (furnishing_ring || additive_mapped) {
            rgba.srcAlphaBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
            rgba.dstAlphaBlendFactor = swimming_wake ? VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA : VK_BLEND_FACTOR_ONE;
        }
    }
    if (shadow_apply || multiply_tint) {
        rgba.blendEnable = VK_TRUE;
        rgba.srcColorBlendFactor = VK_BLEND_FACTOR_ZERO;
        rgba.dstColorBlendFactor = VK_BLEND_FACTOR_SRC_COLOR;
        rgba.colorBlendOp = VK_BLEND_OP_ADD;
        rgba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
        rgba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        rgba.alphaBlendOp = VK_BLEND_OP_ADD;
    }
    VkPipelineColorBlendStateCreateInfo blend{};
    blend.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    blend.attachmentCount = depth_only ? 0 : 1;
    blend.pAttachments = &rgba;

    const std::array<VkPushConstantRange, 2> constants{{
        {VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(VertexConstants)},
        {VK_SHADER_STAGE_FRAGMENT_BIT, sizeof(VertexConstants), light_offset + sizeof(LightConstants) - sizeof(VertexConstants)},
    }};
    VkPipelineLayoutCreateInfo layout{};
    layout.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    const std::array set_layouts{texture_layout_, palette_layout_};
    const std::array grass_layouts{texture_layout_, texture_layout_, grass_layout_, texture_layout_};
    const std::array field_grass_layouts{texture_layout_, texture_layout_, grass_layout_, texture_layout_, field_grass_layout_};
    const std::array foliage_layouts{texture_layout_, texture_layout_, texture_layout_, palette_layout_};
    const std::array two_texture_layouts{texture_layout_, texture_layout_};
    const std::array animated_mask_layouts{texture_layout_, skinned ? palette_layout_ : texture_layout_, texture_layout_};
    const std::array postprocess_layouts{furnishing_layout_, texture_layout_};
    const std::array soft_depth_layouts{texture_layout_, skinned ? palette_layout_ : texture_layout_, soft_depth_layout_};
    const std::array furnishing_gradient_layouts{texture_layout_, skinned ? palette_layout_ : texture_layout_,
                                                 surface_map_layout_, furnishing_gradient_layout_};
    const std::array view_glass_layouts{texture_layout_, skinned ? palette_layout_ : texture_layout_,
                                         soft_depth_layout_, texture_layout_};
    const std::array wisp_layouts{texture_layout_, texture_layout_, soft_depth_layout_, surface_map_layout_};
    const std::array house_window_layouts{texture_layout_, house_window_layout_};
    const std::array furnishing_layouts{texture_layout_, skinned ? palette_layout_ : texture_layout_,
                                        furnishing_layout_, surface_map_layout_};
    const std::array shoreline_layouts{texture_layout_, surface_map_layout_, texture_layout_};
    const std::array seabed_stock_layouts{texture_layout_, park_surface_scene_layout_, texture_layout_};
    const std::array waterfall_layouts{texture_layout_, waterfall_layout_};
    const std::array riverbed_layouts{riverbed_layout_, grass_layout_};
    const std::array museum_water_layouts{texture_layout_, indoor_surface_layout_, furnishing_layout_, museum_water_layout_};
    const std::array rings_layouts{texture_layout_, texture_layout_, furnishing_layout_};
    const std::array surface_layouts{texture_layout_, palette_layout_,
                                     surface_basis || surface_cutout ? surface_map_layout_ : texture_layout_,
                                     resident_face ? resident_face_layout_ : surface_emission_layout_};
    const std::array ocean_layouts{water_fish ? fish_layout_ : furnishing_layout_,
                                   furnishing_layout_, furnishing_layout_, park_surface_scene_layout_};
    const std::array river_layouts{river_fish ? fish_layout_ : texture_layout_, river_wave_layout_, furnishing_layout_,
                                   park_surface_scene_layout_};
    const uint32_t water_set_count = stock_water_variant_ ? 4u : 3u;
    const std::array park_grass_layouts{park_grass_material_layout_, indoor_surface_layout_};
    // The indexed emissive variant reads its surface emission entry from set 4; surface emission meshes always
    // create the palette layout that fills set 3.
    const std::array park_layouts{texture_layout_, park_wearable || park_tint ? park_wearable_map_layout_ :
                                                   park_emissive ? park_emissive_map_layout_ : surface_map_layout_,
        indoor_surface ? indoor_surface_layout_ : park_surface_scene_layout_, indoor_skylight ? texture_layout_ : palette_layout_,
        surface_emission_layout_};
    if (field_grass) {
        layout.setLayoutCount = ground ? static_cast<uint32_t>(field_grass_layouts.size()) : 1;
        layout.pSetLayouts = ground ? field_grass_layouts.data() : &field_grass_layout_;
    } else if (park_grass) {
        layout.setLayoutCount = static_cast<uint32_t>(park_grass_layouts.size());
        layout.pSetLayouts = park_grass_layouts.data();
    } else if (park_surface) {
        layout.setLayoutCount = park_indexed_emissive ? 5 : skinned || indoor_skylight ? 4 : 3;
        layout.pSetLayouts = park_layouts.data();
    } else if (shadow_apply) {
        layout.setLayoutCount = 1;
        layout.pSetLayouts = &shadow_layout_;
    } else if (camera_filter) {
        layout.setLayoutCount = static_cast<uint32_t>(postprocess_layouts.size());
        layout.pSetLayouts = postprocess_layouts.data();
    } else if (ocean) {
        layout.setLayoutCount = water_set_count;
        layout.pSetLayouts = ocean_layouts.data();
    } else if (river_wave) {
        layout.setLayoutCount = water_set_count;
        layout.pSetLayouts = river_layouts.data();
    } else if (water_fish) {
        layout.setLayoutCount = 1;
        layout.pSetLayouts = &fish_layout_;
    } else if (fish_mask) {
        layout.setLayoutCount = 1;
        layout.pSetLayouts = &palette_layout_;
    } else if (ground) {
        layout.setLayoutCount = grass_edge || grass_detail ? 4 : 3;
        layout.pSetLayouts = grass_layouts.data();
    } else if (foliage) {
        layout.setLayoutCount = skinned ? 4 : 3;
        layout.pSetLayouts = foliage_layouts.data();
    } else if (emissive || underwater_ring) {
        layout.setLayoutCount = static_cast<std::uint32_t>(two_texture_layouts.size());
        layout.pSetLayouts = two_texture_layouts.data();
    } else if (museum_water) {
        layout.setLayoutCount = static_cast<uint32_t>(museum_water_layouts.size());
        layout.pSetLayouts = museum_water_layouts.data();
    } else if (shoreline_foam) {
        layout.setLayoutCount = static_cast<uint32_t>(shoreline_layouts.size());
        layout.pSetLayouts = shoreline_layouts.data();
    } else if (waterfall) {
        layout.setLayoutCount = static_cast<uint32_t>(waterfall_layouts.size());
        layout.pSetLayouts = waterfall_layouts.data();
    } else if (riverbed) {
        layout.setLayoutCount = static_cast<uint32_t>(riverbed_layouts.size());
        layout.pSetLayouts = riverbed_layouts.data();
    } else if (furnishing_water) {
        layout.setLayoutCount = static_cast<uint32_t>(furnishing_layouts.size());
        layout.pSetLayouts = furnishing_layouts.data();
    } else if (furnishing_ring) {
        layout.setLayoutCount = static_cast<uint32_t>(rings_layouts.size());
        layout.pSetLayouts = rings_layouts.data();
    } else if (surface_emission || resident_face) {
        layout.setLayoutCount = static_cast<uint32_t>(surface_layouts.size());
        layout.pSetLayouts = surface_layouts.data();
    } else if (furnishing_gradient) {
        layout.setLayoutCount = static_cast<uint32_t>(furnishing_gradient_layouts.size());
        layout.pSetLayouts = furnishing_gradient_layouts.data();
    } else if (view_glass) {
        layout.setLayoutCount = static_cast<uint32_t>(view_glass_layouts.size());
        layout.pSetLayouts = view_glass_layouts.data();
    } else if (wisp || wisp_flame || mapped_particle) {
        layout.setLayoutCount = static_cast<uint32_t>(wisp_layouts.size());
        layout.pSetLayouts = wisp_layouts.data();
    } else if (soft_depth) {
        layout.setLayoutCount = static_cast<uint32_t>(soft_depth_layouts.size());
        layout.pSetLayouts = soft_depth_layouts.data();
    } else if (house_window) {
        layout.setLayoutCount = static_cast<uint32_t>(house_window_layouts.size());
        layout.pSetLayouts = house_window_layouts.data();
    } else if (animated_mask) {
        layout.setLayoutCount = static_cast<uint32_t>(animated_mask_layouts.size());
        layout.pSetLayouts = animated_mask_layouts.data();
    } else if (seabed_stock) {
        layout.setLayoutCount = static_cast<uint32_t>(seabed_stock_layouts.size());
        layout.pSetLayouts = seabed_stock_layouts.data();
    } else if (textured || sprite) {
        layout.setLayoutCount = skinned ? 2 : 1;
        layout.pSetLayouts = set_layouts.data();
    }
    constexpr VkPushConstantRange filter_constants{VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(uint32_t)};
    layout.pushConstantRangeCount = camera_filter ? 1 : sprite || fullscreen ? 0 : uint32_t(constants.size());
    layout.pPushConstantRanges = camera_filter ? &filter_constants : constants.data();
    check(vkCreatePipelineLayout(device_, &layout, nullptr, &program.layout), "vkCreatePipelineLayout");

    VkGraphicsPipelineCreateInfo pipeline{};
    pipeline.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    pipeline.stageCount = program.fragment ? 2 : 1;
    pipeline.pStages = stages.data();
    pipeline.pVertexInputState = &vertex_input;
    pipeline.pInputAssemblyState = &assembly;
    pipeline.pViewportState = &viewport_state;
    pipeline.pRasterizationState = &raster;
    pipeline.pMultisampleState = &samples;
    pipeline.pDepthStencilState = &depth;
    pipeline.pColorBlendState = &blend;
    constexpr VkDynamicState receiver_stencil = VK_DYNAMIC_STATE_STENCIL_REFERENCE;
    const VkPipelineDynamicStateCreateInfo receiver_state{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
        nullptr, 0, 1, &receiver_stencil};
    if (material_shadow_receiver) pipeline.pDynamicState = &receiver_state;
    pipeline.layout = program.layout;
    pipeline.renderPass = caster ? shadow_pass_ : fish_mask ? fish_pass_ : furnishing_ring ? furnishing_ring_pass_ : render_pass_;
    pipeline.subpass = (reads_opaque_depth() && !furnishing_ring && (sprite || fullscreen || alpha_blend)) ? 1 : 0;
    check(vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &pipeline, nullptr, &program.handle),
          "vkCreateGraphicsPipelines");
    ++asset_material_generation_;
}

void OffscreenRenderer::Impl::create_commands() {
    VkCommandPoolCreateInfo pool{};
    pool.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    pool.queueFamilyIndex = queue_family_;
    check(vkCreateCommandPool(device_, &pool, nullptr, &command_pool_), "vkCreateCommandPool");
    VkCommandBufferAllocateInfo allocation{};
    allocation.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    allocation.commandPool = command_pool_;
    allocation.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocation.commandBufferCount = 1;
    check(vkAllocateCommandBuffers(device_, &allocation, &commands_), "vkAllocateCommandBuffers");

    VkFenceCreateInfo fence{};
    fence.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    check(vkCreateFence(device_, &fence, nullptr, &finished_), "vkCreateFence");
    if (timestamp_bits_) {
        VkQueryPoolCreateInfo query{};
        query.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
        query.queryType = VK_QUERY_TYPE_TIMESTAMP;
        query.queryCount = 3;
        check(vkCreateQueryPool(device_, &query, nullptr, &timestamps_), "vkCreateQueryPool");
    }
}

void OffscreenRenderer::Impl::ensure_pipeline(Pipeline& program, MaterialPass material, bool skinned, bool caster,
                                               bool plant, bool field) {
    if (program.handle) return;
    try {
        create_pipeline(program, material, skinned, caster, plant, field);
    } catch (...) {
        destroy_pipeline(program);
        program = {};
        throw;
    }
}

void OffscreenRenderer::Impl::draw_instances(const VertexConstants& constants,
                                             std::span<const Instance> instances, uint32_t first_instance,
                                             std::optional<uint32_t> edge_texture,
                                             const LightConstants& lighting,
                                             std::span<const SurfaceEmissionDraw> surface_emission,
                                             RenderReport& report, uint64_t source_frame,
                                             const std::array<float, 4>& waterfall_flow) {
    uint32_t geometry_batch = UINT32_MAX;
    const Pipeline* active = nullptr;
    std::optional<std::uint32_t> active_texture;
    std::optional<float> active_cutoff;
    std::optional<uint32_t> active_cutout_flags;
    std::optional<GrassTextures> active_grass;
    std::optional<FoliageTextures> active_foliage;
    std::optional<SurfaceEmissionBinding> active_surface_emission;
    std::optional<uint32_t> active_house_window;
    const ResidentFaceBinding* active_face = nullptr;
    const FurnishingGradientBinding* active_gradient = nullptr;
    const SoftDepthMaterial* active_soft_depth = nullptr;
    WaterSurface active_water{};
    const auto rigid = constants.without_wave();
    std::optional<bool> rigid_wave;
    bool shared_lighting_current = false;
    for (std::uint32_t first = 0; first < instances.size();) {
        const std::uint32_t mesh_index = instances[first].mesh;
        // Preserve submission order for sections that overlap at the same depth.
        const auto next_motion = surface_emission.empty() ? instances.size() : surface_emission.front().instance;
        const bool animated = next_motion == first;
        const auto stop = animated ? first + 1 : next_motion;
        const MeshOffsets& offsets = offsets_[mesh_index];
        const auto* mapped = offsets.soft_depth && offsets.soft_depth->particle_surface
            ? &*offsets.soft_depth->particle_surface : nullptr;
        const auto ceiling = offsets.underwater_particle_ceiling;
        const auto& ring = offsets.underwater_ring;
        std::uint32_t end = first + 1;
        while (!mapped && !ceiling && !ring && end < stop && instances[end].mesh == mesh_index)
            ++end;
        const UnderwaterParticleState* underwater = nullptr;
        if (ceiling || ring) {
            const auto material = std::ranges::lower_bound(underwater_particles_, first_instance + first, {},
                                                           &UnderwaterParticleState::instance);
            if (material == underwater_particles_.end() || material->instance != first_instance + first) {
                first = end;
                continue;
            }
            underwater = &*material;
        }
        uint32_t particle_slot = 0;
        if (mapped) {
            const auto slot = std::ranges::lower_bound(particle_material_instances_, first_instance + first);
            if (slot == particle_material_instances_.end() || *slot != first_instance + first) {
                first = end;
                continue;
            }
            particle_slot = static_cast<uint32_t>(slot - particle_material_instances_.begin());
        }
        if (offsets.water_mask || offsets.directional_shadow_only) {
            first = end;
            continue;
        }
        if (offsets.soft_depth && offsets.soft_depth->house_entrance && !house_entrance_ready_) {
            first = end;
            continue;
        }
        auto surface_binding = offsets.surface_emission;
        auto window_binding = offsets.house_window;
        if (animated) {
            const auto material = surface_emission.front().material;
            if (window_binding) window_binding = material;
            else surface_binding->material = material;
            surface_emission = surface_emission.subspan(1);
        }
        if (geometry_batch != offsets.geometry_batch) {
            geometry_batch = offsets.geometry_batch;
            bind_geometry(geometry_batch, instances_.handle);
        }
        if (offsets.park_grass) {
            if (indoor_surface_ready_) {
                vkCmdBindPipeline(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, park_grass_.handle);
                const std::array sets{offsets.park_grass_set, indoor_surface_set_};
                vkCmdBindDescriptorSets(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, park_grass_.layout,
                                        0, static_cast<uint32_t>(sets.size()), sets.data(), 0, nullptr);
                vkCmdPushConstants(commands_, park_grass_.layout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(rigid), &rigid);
                vkCmdDrawIndexed(commands_, offsets.index_count, end - first, offsets.first_index,
                                 offsets.first_vertex, first_instance + first);
                ++report.draws;
                ++report.greenhouse_grass_draws;
                report.indoor_projected_shade_draws += indoor_projected_shade_active_;
                report.triangles += std::uint64_t{offsets.index_count / 3} * (end - first);
                shared_lighting_current = false;
                active = nullptr;
            }
            first = end;
            continue;
        }
        if (offsets.park_surface && (!animated || offsets.park_surface->indexed_emission) &&
            (offsets.park_surface->indoor_roughness_scale ?
                indoor_surface_ready_ && (!offsets.park_surface->indoor_probe_required || indoor_surface_probe_ready_ ||
                    (offsets.park_surface->indoor_environment_intensity && indoor_local_lights_active_)) :
                park_surface_slot_.has_value())) {
            // Equipment shares its field deformation with the fallback color and shadow draws.
            const auto& draw = offsets.park_surface->equipment && !offsets.rigid_wave ? constants : rigid;
            draw_park_surface(draw, offsets, end - first, first_instance + first, report,
                              surface_binding ? surface_binding->material : 0);
            shared_lighting_current = false;
            active = nullptr;
            first = end;
            continue;
        }
        const Pipeline* selected = &flat_;
        if (offsets.field_grass_height) {
            if (offsets.grass)
                selected = &field_grass_material_[offsets.grass->normal ? (edge_texture ? 2u : 1u) : 0u];
            else selected = &field_grass_;
        }
        else if (offsets.plant_wind) selected = &plant_color_[plant_color_pipeline(offsets)];
        else if (offsets.grass) {
            selected = &grass_;
            if (offsets.grass->normal) selected = edge_texture ? &grass_edge_ : &grass_detail_;
        }
        else if (offsets.foliage) {
            if (offsets.joint_count) selected = offsets.alpha_cutoff ? &skinned_masked_foliage_ : &skinned_foliage_;
            else selected = offsets.alpha_cutoff ? &masked_foliage_ : &foliage_;
        }
        else if (offsets.emissive)
            selected = &emissive_;
        else if (offsets.resident_face)
            selected = offsets.joint_count ? &skinned_resident_face_ : &resident_face_;
        else if (offsets.furnishing_gradient)
            selected = offsets.joint_count ? &skinned_furnishing_gradient_ : &furnishing_gradient_;
        else if (offsets.house_window)
            selected = &house_window_;
        else if (offsets.room_environment)
            selected = &room_environment_;
        else if (offsets.museum_water)
            selected = &museum_water_;
        else if (offsets.furnishing_water)
            selected = offsets.joint_count ? &skinned_furnishing_water_ : &furnishing_water_;
        else if (offsets.wisp)
            selected = offsets.alpha_blend ? &wisp_inner_ : &wisp_outer_;
        else if (ring)
            selected = &underwater_ring_;
        else if (offsets.soft_depth && offsets.soft_depth->view_glass)
            selected = offsets.joint_count ? &skinned_view_glass_ : &view_glass_;
        else if (offsets.soft_depth)
            selected = offsets.soft_depth->house_entrance ? &house_entrance_ :
                offsets.soft_depth->wisp_flame ? &wisp_flame_ :
                mapped ? (mapped->mode == ParticleSurfaceMode::river_ripple ? &additive_mapped_particle_ : &mapped_particle_) :
                offsets.soft_depth->oops_star_depth_bias ? &depth_biased_particle_ :
                offsets.soft_depth->multiply_tint ? &soft_depth_multiply_ :
                offsets.soft_depth->furnishing_flow ? (offsets.soft_depth->fountain ? &fountain_jet_ : &furnishing_flow_) :
                offsets.soft_depth->furnishing_impact == FurnishingImpact::wake ? &swimming_wake_ :
                water_impact_height(offsets.soft_depth->furnishing_impact) ? &furnishing_ring_ :
                offsets.soft_depth->furnishing_impact == FurnishingImpact::splash ? &furnishing_splash_ :
                (offsets.joint_count ? &skinned_soft_depth_ : &soft_depth_);
        else if (surface_binding) {
            if (surface_binding->opacity)
                selected = offsets.joint_count ? &skinned_surface_emission_cutout_ : &surface_emission_cutout_;
            else if (surface_binding->normal != UINT32_MAX)
                selected = offsets.joint_count ? &skinned_surface_emission_edge_ : &surface_emission_edge_;
            else
                selected = offsets.joint_count ? &skinned_surface_emission_ : &surface_emission_;
        }
        else if (offsets.waterfall)
            selected = &waterfall_;
        else if (offsets.riverbed_maps && riverbed_projection_active_)
            selected = &riverbed_;
        else if (offsets.shoreline_foam)
            selected = &shoreline_foam_;
        else if (offsets.alpha_blend)
            selected = offsets.joint_count ? &skinned_alpha_blend_ : &alpha_blend_;
        else if (offsets.seabed)
            selected = &seabed_;
        else if (offsets.furnishing_opacity)
            selected = &masked_furnishing_uv_[offsets.joint_count != 0];
        else if (offsets.alpha_cutoff)
            selected = offsets.joint_count ? &skinned_masked_ : &masked_;
        else if (offsets.furnishing_uv != FurnishingUvMotion::none)
            selected = &furnishing_uv_pipelines_[offsets.furnishing_uv == FurnishingUvMotion::uniform_rotation]
                                                 [offsets.joint_count != 0];
        else if (offsets.texture)
            selected = offsets.joint_count ? &skinned_textured_ : &textured_;
        else if (offsets.water == WaterSurface::ocean)
            selected = fish_mask_active_ ? &ocean_fish_ : &ocean_;
        else if (offsets.water == WaterSurface::ocean_translucent)
            selected = &ocean_translucent_;
        else if (offsets.water == WaterSurface::river && river_waves_active_)
            selected = fish_mask_active_ ? &river_wave_fish_ : &river_wave_;
        else if (offsets.water != WaterSurface::none)
            selected = fish_mask_active_ ? &water_fish_ : &water_;
        // The stock water lighting needs the Park scene of this frame and the authored rows.
        bool stock_water = false;
        if (park_surface_slot_) {
            const std::array<std::tuple<const Pipeline*, const Pipeline*, bool>, 5> variants{{
                {&ocean_, &ocean_stock_, ocean_stock_water_.has_value()},
                {&ocean_fish_, &ocean_fish_stock_, ocean_stock_water_.has_value()},
                {&ocean_translucent_, &ocean_translucent_stock_, ocean_stock_water_.has_value()},
                {&river_wave_, &river_wave_stock_, river_stock_water_.has_value()},
                {&river_wave_fish_, &river_wave_fish_stock_, river_stock_water_.has_value()},
            }};
            for (const auto& [base, variant, ready] : variants)
                if (selected == base && ready && variant->handle) {
                    selected = variant;
                    stock_water = true;
                    break;
                }
        }
        // Stock 2905ec1beeded0ed lights the seabed from the probe atlas of the same Park scene.
        const bool stock_seabed = park_surface_slot_ && selected == &seabed_ && seabed_stock_.handle &&
                                  stock_scene_light_active_;
        if (stock_seabed) selected = &seabed_stock_;
        const Pipeline& program = *selected;
        if (active != &program) {
            vkCmdBindPipeline(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, program.handle);
            if (offsets.field_grass_height)
                vkCmdBindDescriptorSets(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, program.layout, offsets.grass ? 4u : 0u, 1,
                                        &field_grass_set_, 0, nullptr);
            if (selected == &riverbed_)
                vkCmdBindDescriptorSets(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, program.layout, 1, 1,
                                        &grass_set_, 0, nullptr);
            if (material_shadows_ && offsets.grass)
                vkCmdSetStencilReference(commands_, VK_STENCIL_FACE_FRONT_AND_BACK, material_shadow_ready_);
            if (offsets.joint_count)
                vkCmdBindDescriptorSets(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, program.layout, offsets.foliage ? 3 : 1, 1,
                                        &palette_set_, 0, nullptr);
            if (offsets.surface_emission)
                vkCmdBindDescriptorSets(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, program.layout, 3, 1,
                                        &surface_emission_set_, 0, nullptr);
            if (offsets.furnishing_gradient)
                vkCmdBindDescriptorSets(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, program.layout, 3, 1,
                                        &furnishing_gradient_set_, 0, nullptr);
            if (offsets.resident_face)
                vkCmdBindDescriptorSets(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, program.layout, 3, 1,
                                        &resident_face_set_, 0, nullptr);
            if ((offsets.soft_depth && !water_impact_height(offsets.soft_depth->furnishing_impact)) || offsets.wisp)
                vkCmdBindDescriptorSets(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, program.layout, 2, 1,
                                        &soft_depth_set_, 0, nullptr);
            if (offsets.house_window)
                vkCmdBindDescriptorSets(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, program.layout, 1, 1,
                                        &house_window_set_, 0, nullptr);
            if (selected == &water_fish_ || selected == &ocean_fish_ || selected == &river_wave_fish_ ||
                selected == &ocean_fish_stock_ || selected == &river_wave_fish_stock_)
                vkCmdBindDescriptorSets(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, program.layout, 0, 1,
                                        &fish_set_, 0, nullptr);
            const bool river_wave = selected == &river_wave_ || selected == &river_wave_fish_ ||
                                    selected == &river_wave_stock_ || selected == &river_wave_fish_stock_;
            if (stock_water)
                vkCmdBindDescriptorSets(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, program.layout, 3, 1,
                                        &park_surface_sets_[*park_surface_slot_], 0, nullptr);
            if (stock_seabed)
                vkCmdBindDescriptorSets(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, program.layout, 1, 1,
                                        &park_surface_sets_[*park_surface_slot_], 0, nullptr);
            if (river_wave)
                vkCmdBindDescriptorSets(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, program.layout, 1, 1,
                                        &river_wave_set_, 0, nullptr);
            if (offsets.museum_water)
                vkCmdBindDescriptorSets(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, program.layout, 1, 1,
                                        &indoor_surface_set_, 0, nullptr);
            if (offsets.furnishing_water || offsets.museum_water || ocean_surface(offsets.water) || river_wave ||
                selected == &furnishing_ring_ || selected == &swimming_wake_)
                vkCmdBindDescriptorSets(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, program.layout, 2, 1,
                                        &furnishing_set_, 0, nullptr);
            active = &program;
            active_texture.reset();
            active_cutoff.reset();
            active_cutout_flags.reset();
            active_grass.reset();
            active_foliage.reset();
            active_surface_emission.reset();
            active_house_window.reset();
            active_face = nullptr;
            active_gradient = nullptr;
            active_soft_depth = nullptr;
            rigid_wave.reset();
        }
        // These materials use the shared lighting bytes for their own constants.
        if (offsets.shoreline_foam || offsets.furnishing_water || offsets.emissive) {
            shared_lighting_current = false;
        } else if (!shared_lighting_current) {
            vkCmdPushConstants(commands_, program.layout, VK_SHADER_STAGE_FRAGMENT_BIT, light_offset,
                               sizeof(lighting), lighting.data());
            shared_lighting_current = true;
        }
        if (selected == &depth_biased_particle_) {
            const auto draw = constants.with_particle_depth_bias(*offsets.soft_depth->oops_star_depth_bias);
            vkCmdPushConstants(commands_, program.layout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(draw), &draw);
        } else if (rigid_wave != offsets.rigid_wave) {
            const auto& draw = offsets.rigid_wave ? rigid : constants;
            vkCmdPushConstants(commands_, program.layout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(draw), &draw);
            rigid_wave = offsets.rigid_wave;
        }
        if (offsets.grass && offsets.grass != active_grass) {
            const auto normal = offsets.grass->normal;
            const std::array sets{texture_sets_[offsets.grass->mix], texture_sets_[offsets.grass->gradient], grass_set_,
                                  normal ? texture_sets_[*normal] : VK_NULL_HANDLE};
            vkCmdBindDescriptorSets(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, program.layout, 0,
                                    normal ? 4 : 3, sets.data(), 0, nullptr);
            active_grass = offsets.grass;
        }
        if (offsets.foliage && offsets.foliage != active_foliage) {
            const auto& material = *offsets.foliage;
            const std::array sets{texture_sets_[material.gray], texture_sets_[material.gradient],
                                  texture_sets_[material.opacity.value_or(material.gray)]};
            vkCmdBindDescriptorSets(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, program.layout, 0,
                                    static_cast<std::uint32_t>(sets.size()), sets.data(), 0, nullptr);
            active_foliage = offsets.foliage;
        }
        const auto texture = offsets.resident_face ? std::optional{offsets.resident_face->albedo} : offsets.texture;
        if (selected == &riverbed_) {
            vkCmdBindDescriptorSets(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, program.layout, 0, 1,
                                    &offsets.riverbed_maps, 0, nullptr);
            ++report.riverbed_draws;
        } else if (texture && texture != active_texture) {
            vkCmdBindDescriptorSets(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, program.layout, 0, 1,
                                    &texture_sets_[*texture], 0, nullptr);
            active_texture = texture;
        }
        if (offsets.furnishing_opacity)
            vkCmdBindDescriptorSets(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, program.layout, 2, 1,
                                    &texture_sets_[*offsets.furnishing_opacity], 0, nullptr);
        // The stock seabed and submerged rock both sample the island seabed mask from set 2.
        if (selected == &seabed_stock_ && texture)
            vkCmdBindDescriptorSets(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, program.layout, 2, 1,
                                    &texture_sets_[offsets.seabed_mask.value_or(*texture)], 0, nullptr);
        if (ring)
            vkCmdBindDescriptorSets(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, program.layout, 1, 1,
                                    &texture_sets_[ring->detail_texture], 0, nullptr);
        if (offsets.waterfall) {
            vkCmdBindDescriptorSets(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, program.layout, 1, 1,
                                    &offsets.waterfall_maps, 0, nullptr);
            vkCmdPushConstants(commands_, program.layout, VK_SHADER_STAGE_FRAGMENT_BIT, sizeof(VertexConstants),
                               sizeof(waterfall_flow), waterfall_flow.data());
            ++report.waterfall_draws;
        }
        if (const auto& foam = offsets.shoreline_foam) {
            struct {
                std::array<float, 3> translation{};
                uint32_t wave;
                std::array<float, 4> factors;
            } parameters{{}, foam->wave, foam->factors};
            static_assert(sizeof(parameters) == 32);
            const auto& clip = *foam->clip;
            const float frame = static_cast<float>(std::fmod(static_cast<double>(source_frame), clip.frame_count));
            for (size_t i = 0; i < parameters.translation.size(); ++i) {
                if (clip.translate_v[i])
                    parameters.translation[i] = foam->translation_scale[i] *
                        (clip.translate_v[i]->sample(frame) - foam->translation_base[i]);
                if (clip.factor[i]) parameters.factors[i] = clip.factor[i]->sample(frame);
            }
            const std::array sets{offsets.shoreline_foam_maps, texture_sets_[foam->normal.value_or(*texture)]};
            vkCmdBindDescriptorSets(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, program.layout, 1,
                                    static_cast<uint32_t>(sets.size()), sets.data(), 0, nullptr);
            vkCmdPushConstants(commands_, program.layout, VK_SHADER_STAGE_FRAGMENT_BIT, sizeof(VertexConstants),
                               sizeof(parameters), &parameters);
        }
        if (offsets.wisp_maps)
            vkCmdBindDescriptorSets(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, program.layout, 3, 1,
                                    &offsets.wisp_maps, 0, nullptr);
        if (mapped)
            vkCmdBindDescriptorSets(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, program.layout, 3, 1,
                                    &offsets.particle_maps, 0, nullptr);
        if (const auto& wisp = offsets.wisp) {
            const auto pack = [](const auto& values) {
                const auto channel = [](float value) { return static_cast<uint32_t>(std::lround(value * 1023.f)); };
                return channel(values[0]) | channel(values[1]) << 10 | channel(values[2]) << 20;
            };
            const std::array params{pack(wisp->emission), pack(wisp->subtract) | (wisp->occlusion ? 0x80000000u : 0u),
                                    std::bit_cast<uint32_t>(wisp->rim_power), std::bit_cast<uint32_t>(wisp->intensity)};
            vkCmdPushConstants(commands_, program.layout, VK_SHADER_STAGE_FRAGMENT_BIT, sizeof(VertexConstants),
                               sizeof(params), params.data());
        }
        if (offsets.museum_water)
            vkCmdBindDescriptorSets(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, program.layout, 3, 1,
                                    &offsets.museum_water_set, 0, nullptr);
        if (const auto& water = offsets.furnishing_water) {
            const auto pack = [](const std::array<float, 3>& color) {
                const auto channel = [](float value) { return static_cast<uint32_t>(std::lround(value * 1023.f)); };
                return channel(color[0]) | channel(color[1]) << 10 | channel(color[2]) << 20;
            };
            const FurnishingWaterConstants values{pack(water->transmission), pack(water->fog_color),
                water->fog_start, water->fog_end, water->fog_alpha, water->fog_ramp ? water->fog_ramp_position : -1.f};
            vkCmdBindDescriptorSets(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, program.layout, 3, 1,
                                    &offsets.furnishing_maps, 0, nullptr);
            vkCmdPushConstants(commands_, program.layout, VK_SHADER_STAGE_FRAGMENT_BIT, sizeof(VertexConstants),
                               sizeof(values), &values);
        }
        if (const auto& emission = offsets.emissive) {
            vkCmdBindDescriptorSets(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, program.layout, 1, 1,
                                    &texture_sets_[emission->mask], 0, nullptr);
            const EmissionConstants parameters{emission->static_uv, emission->glow, emission->animated_mask};
            vkCmdPushConstants(commands_, program.layout, VK_SHADER_STAGE_FRAGMENT_BIT, sizeof(VertexConstants),
                               sizeof(parameters), &parameters);
        }
        if (surface_binding && surface_binding != active_surface_emission) {
            if (!active_surface_emission || active_surface_emission->texture != surface_binding->texture ||
                active_surface_emission->maps != surface_binding->maps) {
                const auto set = surface_binding->maps ? surface_binding->maps : texture_sets_[surface_binding->texture];
                vkCmdBindDescriptorSets(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, program.layout, 2, 1,
                                        &set, 0, nullptr);
            }
            vkCmdPushConstants(commands_, program.layout, VK_SHADER_STAGE_FRAGMENT_BIT, sizeof(VertexConstants),
                               sizeof(surface_binding->material), &surface_binding->material);
            active_surface_emission = surface_binding;
        }
        if (offsets.furnishing_gradient && &*offsets.furnishing_gradient != active_gradient) {
            active_gradient = &*offsets.furnishing_gradient;
            vkCmdBindDescriptorSets(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, program.layout, 2, 1,
                                    &active_gradient->maps, 0, nullptr);
            vkCmdPushConstants(commands_, program.layout, VK_SHADER_STAGE_FRAGMENT_BIT, sizeof(VertexConstants),
                               sizeof(active_gradient->material), &active_gradient->material);
        }
        if (offsets.resident_face && &*offsets.resident_face != active_face) {
            active_face = &*offsets.resident_face;
            vkCmdBindDescriptorSets(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, program.layout, 2, 1,
                                    &active_face->maps, 0, nullptr);
            vkCmdPushConstants(commands_, program.layout, VK_SHADER_STAGE_FRAGMENT_BIT, sizeof(VertexConstants),
                               sizeof(active_face->material), &active_face->material);
        }
        if (window_binding && window_binding != active_house_window) {
            const uint32_t material = *window_binding;
            vkCmdPushConstants(commands_, program.layout, VK_SHADER_STAGE_FRAGMENT_BIT, sizeof(VertexConstants),
                               sizeof(material), &material);
            active_house_window = material;
        }
        if (offsets.soft_depth && offsets.soft_depth->view_glass && &*offsets.soft_depth != active_soft_depth) {
            active_soft_depth = &*offsets.soft_depth;
            const auto& glass = *active_soft_depth->view_glass;
            vkCmdBindDescriptorSets(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, program.layout, 3, 1,
                                    &texture_sets_[glass.normal], 0, nullptr);
            const std::array controls{glass.exponent, glass.gain, glass.alpha_scale};
            vkCmdPushConstants(commands_, program.layout, VK_SHADER_STAGE_FRAGMENT_BIT, sizeof(VertexConstants),
                               sizeof(controls), controls.data());
        } else if (offsets.soft_depth && (mapped || &*offsets.soft_depth != active_soft_depth)) {
            active_soft_depth = &*offsets.soft_depth;
            SoftDepthConstants parameters{active_soft_depth->fade_range, active_soft_depth->alpha_reference, 0u, 0.f};
            if (mapped) {
                switch (mapped->mode) {
                case ParticleSurfaceMode::layer_mix: parameters.color_mode = 22u; break;
                case ParticleSurfaceMode::warped_mask: parameters.color_mode = 23u; break;
                case ParticleSurfaceMode::optical_sprite: parameters.color_mode = 24u; break;
                case ParticleSurfaceMode::leaf: parameters.color_mode = 30u; break;
                case ParticleSurfaceMode::leaf_palette: parameters.color_mode = 34u; break;
                case ParticleSurfaceMode::river_ripple: parameters.color_mode = 31u; break;
                case ParticleSurfaceMode::fire_smoke: parameters.color_mode = 35u; break;
                case ParticleSurfaceMode::swimming_sheet: parameters.color_mode = 39u; break;
                case ParticleSurfaceMode::swimming_foam: parameters.color_mode = 40u; break;
                case ParticleSurfaceMode::water_spray: parameters.color_mode = 41u; break;
                case ParticleSurfaceMode::field_burst: parameters.color_mode = 42u; break;
                case ParticleSurfaceMode::shovel_stamp: parameters.color_mode = 43u; break;
                case ParticleSurfaceMode::shovel_dust: parameters.color_mode = 44u; break;
                case ParticleSurfaceMode::shovel_clump: parameters.color_mode = 45u; break;
                case ParticleSurfaceMode::shovel_palette_clump: parameters.color_mode = 46u; break;
                case ParticleSurfaceMode::shovel_refill_contact: parameters.color_mode = 47u; break;
                case ParticleSurfaceMode::fire_ignition: parameters.color_mode = 48u; break;
                case ParticleSurfaceMode::watering_damp: parameters.color_mode = 49u; break;
                case ParticleSurfaceMode::mapped_field_burst: parameters.color_mode = 50u; break;
                }
                // The integer part selects the material slot; half the fraction carries the
                // emitter's authored sun incidence floor.
                parameters.effect_control = static_cast<float>(particle_slot) + 0.5f * std::min(mapped->incidence_floor, 1.f);
            } else if (active_soft_depth->multiply_tint) {
                parameters.color_mode = active_soft_depth->near_surface ? 11u : 10u;
            } else if (active_soft_depth->near_surface) {
                parameters.color_mode = active_soft_depth->optical_density ? 7u : 8u;
                parameters.effect_control = active_soft_depth->surface_cutoff;
            } else if (active_soft_depth->fountain) {
                parameters.color_mode = 27u + static_cast<uint32_t>(*active_soft_depth->fountain);
            } else if (active_soft_depth->furnishing_impact == FurnishingImpact::wake) {
                parameters.color_mode = 36u;
            } else if (active_soft_depth->furnishing_impact == FurnishingImpact::wake_additive) {
                parameters.color_mode = 37u;
            } else if (active_soft_depth->water_droplet || (active_soft_depth->surface_splash && !active_soft_depth->unlit_pigment)) {
                parameters.color_mode = 38u;
            } else if (active_soft_depth->flame) {
                switch (*active_soft_depth->flame) {
                case furnishing_flame::Style::fireplace: parameters.color_mode = 6u; break;
                case furnishing_flame::Style::campfire: parameters.color_mode = 25u; break;
                case furnishing_flame::Style::bonfire: parameters.color_mode = 26u; break;
                }
            } else if (active_soft_depth->chimney_smoke) {
                parameters.color_mode = 9u;
                // The stock light model packs the sun divided by pi with its exposure.
                parameters.effect_control = stock_scene_light_active_ ? 1.f :
                    1.f / (outdoor_light_exposure * std::numbers::pi_v<float>);
            } else if (active_soft_depth->furnishing_steam) {
                parameters.color_mode = 14u;
            } else if (active_soft_depth->reaction_wind) {
                parameters.color_mode = 15u;
                parameters.effect_control = *active_soft_depth->reaction_wind == ReactionWind::wisp ? 1.f : 0.f;
            } else if (active_soft_depth->oops_star_depth_bias) {
                parameters.color_mode = 17u;
            } else if (active_soft_depth->love_glow) {
                parameters.color_mode = 19u;
            } else if (active_soft_depth->sleep_bubble_warp) {
                parameters.color_mode = 20u;
                parameters.effect_control = *active_soft_depth->sleep_bubble_warp;
            } else if (active_soft_depth->wisp_flame) {
                parameters.color_mode = 21u;
            } else if (active_soft_depth->fresnel_alpha_bias) {
                parameters.color_mode = 4u;
                parameters.effect_control = *active_soft_depth->fresnel_alpha_bias;
            } else if (active_soft_depth->normal_billboard_shadow) {
                const auto& shadow = *active_soft_depth->normal_billboard_shadow;
                const auto pack = [](float channel) { return uint32_t(std::lround(channel * 1023.f)); };
                parameters.color_mode = 13u;
                parameters.effect_control = std::bit_cast<float>(pack(shadow[0]) | pack(shadow[1]) << 10 | pack(shadow[2]) << 20);
            } else if (active_soft_depth->optical_density) {
                parameters.color_mode = active_soft_depth->hdr_optical_density ? 12u : 1u;
                parameters.effect_control = active_soft_depth->palette_terminal;
            } else if (active_soft_depth->furnishing_shutoff) {
                parameters.color_mode = 16u;
            } else if (active_soft_depth->unlit_pigment) {
                parameters.color_mode = active_soft_depth->square_depth_fade ? 5u : 2u;
                parameters.effect_control = active_soft_depth->fade_start;
            }
            vkCmdPushConstants(commands_, program.layout, VK_SHADER_STAGE_FRAGMENT_BIT, sizeof(VertexConstants),
                               sizeof(parameters), &parameters);
        }
        const auto cutoff = offsets.foliage ? std::optional{offsets.alpha_cutoff.value_or(-1.0f)} : offsets.alpha_cutoff;
        if (!ring && !surface_binding && cutoff && cutoff != active_cutoff) {
            vkCmdPushConstants(commands_, program.layout, VK_SHADER_STAGE_FRAGMENT_BIT, sizeof(VertexConstants),
                               sizeof(float), &*cutoff);
            active_cutoff = cutoff;
        }
        const uint32_t cutout_flags = uint32_t(offsets.front_faces_only) | (ceiling ? 2u : 0u);
        if (!ring && (offsets.alpha_cutoff || offsets.foliage) && cutout_flags != active_cutout_flags) {
            vkCmdPushConstants(commands_, program.layout, VK_SHADER_STAGE_FRAGMENT_BIT, front_faces_only_offset,
                               sizeof(cutout_flags), &cutout_flags);
            active_cutout_flags = cutout_flags;
        }
        if (ceiling) {
            const struct { uint32_t tint; float ceiling; } material{underwater->color, *ceiling};
            vkCmdPushConstants(commands_, program.layout, VK_SHADER_STAGE_FRAGMENT_BIT, water_kind_offset,
                               sizeof(material), &material);
        }
        if (ring) {
            constexpr uint32_t shore_cutout_flag = 1u << 24;
            const struct { float cutoff; uint32_t tint; float opacity; uint32_t offsets; }
                material{*cutoff, underwater->color | (ring->shore_cutout ? shore_cutout_flag : 0u),
                         underwater->opacity, underwater->texture_offsets};
            vkCmdPushConstants(commands_, program.layout, VK_SHADER_STAGE_FRAGMENT_BIT, sizeof(VertexConstants),
                               sizeof(material), &material);
        }
        if (offsets.water != WaterSurface::none && offsets.water != active_water) {
            vkCmdPushConstants(commands_, program.layout, VK_SHADER_STAGE_FRAGMENT_BIT, water_kind_offset,
                               sizeof(offsets.water), &offsets.water);
            active_water = offsets.water;
        }
        vkCmdDrawIndexed(commands_, offsets.index_count, end - first, offsets.first_index, offsets.first_vertex,
                         first_instance + first);
        ++report.draws;
        report.material_shadow_terrain_draws += material_shadow_ready_ && offsets.grass.has_value();
        report.museum_water_draws += offsets.museum_water.has_value();
        report.ocean_wave_draws += ocean_waves_active_ && ocean_surface(offsets.water);
        report.plant_wind_draws += offsets.plant_wind.has_value();
        if (field_grass_wind_active_ && offsets.field_grass_height) {
            ++report.field_grass_draws;
            report.field_grass_instances += end - first;
        }
        report.ocean_base_wave_draws += ocean_waves_active_ && ocean_base_wave_ && ocean_surface(offsets.water);
        report.river_wave_draws += selected == &river_wave_ || selected == &river_wave_fish_ ||
                                   selected == &river_wave_stock_ || selected == &river_wave_fish_stock_;
        report.stock_water_draws += selected == &ocean_stock_ || selected == &ocean_fish_stock_ ||
                                    selected == &ocean_translucent_stock_ || selected == &river_wave_stock_ ||
                                    selected == &river_wave_fish_stock_;
        report.mapped_particle_draws += mapped != nullptr;
        if (mapped && mapped->mode == ParticleSurfaceMode::watering_damp)
            report.watering_damp_draws += end - first;
        if (offsets.soft_depth && offsets.soft_depth->rain_streak)
            report.rain_streak_instances += end - first;
        if (offsets.soft_depth && offsets.soft_depth->surface_splash) {
            auto& count = offsets.soft_depth->unlit_pigment ? report.surface_ring_instances : report.surface_splash_instances;
            count += end - first;
        }
        report.underwater_particle_draws += ceiling.has_value();
        report.underwater_ring_draws += ring.has_value();
        report.shore_contact_draws += ring && ring->shore_cutout;
        report.triangles += std::uint64_t{offsets.index_count / 3} * (end - first);
        first = end;
    }
}

void OffscreenRenderer::Impl::upload_sprites(std::span<const Sprite> sprites) {
    if (sprites.empty()) return;
    ensure_pipeline(sprite_, MaterialPass::sprite);
    grow_upload(sprites_, sprite_mapping_, sprite_capacity_, static_cast<std::uint32_t>(sprites.size()),
                max_sprites, sizeof(Sprite), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
    std::memcpy(sprite_mapping_, sprites.data(), sprites.size_bytes());
}

void OffscreenRenderer::Impl::draw_sprites(std::span<const Sprite> sprites, RenderReport& report) {
    vkCmdBindPipeline(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, sprite_.handle);
    constexpr VkDeviceSize start = 0;
    vkCmdBindVertexBuffers(commands_, 0, 1, &sprites_.handle, &start);
    for (std::uint32_t first = 0; first < sprites.size();) {
        const auto texture = sprites[first].texture;
        std::uint32_t end = first + 1;
        while (end < sprites.size() && sprites[end].texture == texture) ++end;
        vkCmdBindDescriptorSets(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, sprite_.layout, 0, 1,
                                &texture_sets_[texture], 0, nullptr);
        vkCmdDraw(commands_, 4, end - first, 0, first);
        ++report.sprite_draws;
        first = end;
    }
}

void OffscreenRenderer::Impl::create_shadow_pipelines() {
    for (const auto& mesh : offsets_) shadow_caster_ready(mesh, true);
    create_pipeline(shadow_apply_, MaterialPass::shadow_apply);
}

Pipeline& OffscreenRenderer::Impl::shadow_caster_pipeline(const MeshOffsets& mesh) {
    if (mesh.field_grass_height) return field_grass_shadow_;
    if (mesh.plant_wind) return plant_depth_[mesh.alpha_cutoff.has_value()];
    if (mesh.joint_count) return mesh.alpha_cutoff ? shadow_skinned_masked_ : shadow_skinned_;
    return mesh.alpha_cutoff ? shadow_masked_ : shadow_flat_;
}

bool OffscreenRenderer::Impl::shadow_caster_ready(const MeshOffsets& mesh, bool create) {
    if (!casts_shadow(mesh)) return true;
    auto& pipeline = shadow_caster_pipeline(mesh);
    const bool skinned = mesh.joint_count != 0;
    const auto pass = mesh.field_grass_height ? MaterialPass::field_grass :
        mesh.alpha_cutoff ? MaterialPass::masked : skinned ? MaterialPass::textured : MaterialPass::flat;
    if (create) ensure_pipeline(pipeline, pass, skinned, true, mesh.plant_wind.has_value());
    return pipeline.handle != VK_NULL_HANDLE;
}

// Stock open sea (fa26b7e08e326558) drops its surface specular where tcb_1E marks an object hanging over the
// water, such as the airport deck. Native records the same coverage as straight-down depth, in unbent world
// space over the whole sea, of rigid opaque casters that stand in the sea and rise above it.
void OffscreenRenderer::Impl::prepare_overhead(const VertexConstants& constants, std::span<const Instance> instances,
                                               std::span<const BoneMatrix> palette) {
    overhead_.reset();
    overhead_casters_.clear();
    if (!material_shadows_ || instances.empty()) return;
    constexpr double infinity = std::numeric_limits<double>::infinity();
    double sea = -infinity;
    std::array<double, 2> sea_lo{infinity, infinity}, sea_hi{-infinity, -infinity};
    for (const auto& instance : instances) {
        const auto& mesh = offsets_[instance.mesh];
        if (!ocean_surface(mesh.water) || mesh.joint_count) continue;
        const auto affine = affine_bounds(bounds_[instance.mesh], instance.model);
        if (!affine.bounded) continue;
        sea = std::max(sea, affine.hi[1]);
        sea_lo = {std::min(sea_lo[0], affine.lo[0]), std::min(sea_lo[1], affine.lo[2])};
        sea_hi = {std::max(sea_hi[0], affine.hi[0]), std::max(sea_hi[1], affine.hi[2])};
    }
    if (!std::isfinite(sea) || sea_hi[0] <= sea_lo[0] || sea_hi[1] <= sea_lo[1]) return;
    double top = sea + 1.0;
    // Park structures such as the airport deck and seaplane are skinned to a few joints; characters carry
    // 22 or more and stay out of the mask, as in stock.
    constexpr uint32_t structure_joints = 16;
    for (const auto& instance : instances) {
        const auto& mesh = offsets_[instance.mesh];
        if (!casts_shadow(mesh) || mesh.joint_count > structure_joints || mesh.alpha_cutoff || mesh.field_grass_height ||
            mesh.grass || mesh.foliage || mesh.plant_wind || mesh.directional_shadow_only)
            continue;
        const auto affine = mesh.joint_count
            ? skin_world_bounds(skin_bounds_[instance.mesh], palette.subspan(instance.palette_offset, mesh.joint_count), instance)
            : affine_bounds(bounds_[instance.mesh], instance.model);
        if (!affine.bounded || affine.lo[1] >= sea - 0.25 || affine.hi[1] <= sea + 0.5) continue;
        if (affine.hi[0] < sea_lo[0] || affine.lo[0] > sea_hi[0] || affine.hi[2] < sea_lo[1] || affine.lo[2] > sea_hi[1])
            continue;
        top = std::max(top, affine.hi[1] + 1.0);
        overhead_casters_.push_back(instance);
    }
    static int area_frame = 0;
    if (overhead_casters_.empty()) return;
    const double bottom = sea - 8.0, span = top - bottom;
    const std::array<double, 2> center{0.5 * (sea_lo[0] + sea_hi[0]), 0.5 * (sea_lo[1] + sea_hi[1])};
    const double half_x = 0.5 * (sea_hi[0] - sea_lo[0]), half_z = 0.5 * (sea_hi[1] - sea_lo[1]);
    Matrix projection{};
    projection[0] = static_cast<float>(1.0 / half_x);
    projection[3] = static_cast<float>(-center[0] / half_x);
    projection[6] = static_cast<float>(1.0 / half_z);
    projection[7] = static_cast<float>(-center[1] / half_z);
    projection[9] = static_cast<float>(-1.0 / span);
    projection[11] = static_cast<float>(top / span);
    projection[15] = 1.0f;
    // A caster must hang at least half a unit above the water it covers.
    overhead_bias_ = static_cast<float>(0.5 / span);
    overhead_top_ = static_cast<float>(top);
    overhead_span_ = static_cast<float>(span);
    std::ranges::sort(overhead_casters_, {}, &Instance::mesh);
    constexpr auto limit = std::min<std::uint64_t>(UINT32_MAX, std::numeric_limits<std::size_t>::max() / sizeof(Instance));
    grow_upload(overhead_instances_, overhead_instance_mapping_, overhead_instance_capacity_,
                static_cast<uint32_t>(overhead_casters_.size()), static_cast<uint32_t>(limit),
                sizeof(Instance), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
    std::memcpy(overhead_instance_mapping_, overhead_casters_.data(), overhead_casters_.size() * sizeof(Instance));
    // Unbent world space: the water samples it with its undeformed position.
    overhead_ = VertexConstants{projection, DrumParameters{}};
    (void)constants;
}

std::optional<VertexConstants> OffscreenRenderer::Impl::prepare_shadows(const VertexConstants& constants,
    std::span<const Instance> instances, std::span<const BoneMatrix> palette, const OutdoorLighting& light,
    const WorldBounds& receivers, std::span<const SurfaceEmissionMotion> emission_motion, RenderReport& report) {
    const auto brightness = [](const auto& color) {
        return color[0] * 0.2126f + color[1] * 0.7152f + color[2] * 0.0722f;
    };
    const float direct = brightness(light.direct_color) * light.direct_intensity;
    if (instances.empty() || direct < 0.01f || light.direction[1] >= -0.01f) return std::nullopt;
    const auto inverse_camera = inverse(constants.camera);
    if (!inverse_camera) return std::nullopt;
    const auto receiver_error = receivers.bounded && receivers.lo[0] <= receivers.hi[0] ?
        shadow_receiver_error(constants.camera, *inverse_camera, receivers, extent_) : std::nullopt;

    const auto& direction = light.direction;
    const Point forward = normalized({direction[0], direction[1], direction[2]});
    const Point up = std::abs(forward[1]) > 0.95 ? Point{1, 0, 0} : Point{0, 1, 0};
    const Point right = normalized(cross(up, forward));
    const std::array axes{right, cross(forward, right), forward};
    const auto receiver_region = receiver_error ?
        shadow_receiver_region(receivers, axes, constants.camera, extent_) : std::array<Interval, 3>{};
    const auto deformation = prepare_deformation_bounds(constants.deformation.wave, constants.deformation.drum);
    const bool reuse_rigid_bounds = options_.frustum_culling &&
        (deformation.displacement_x || deformation.displacement_z || constants.deformation.drum[2] != 0.0f);
    constexpr double infinity = std::numeric_limits<double>::infinity();
    Point lo{infinity, infinity, infinity};
    Point hi{-infinity, -infinity, -infinity};
    Point caster_magnitude{};
    shadow_casters_.clear();
    shadow_casters_.reserve(instances.size());
    if (receiver_error) {
        shadow_caster_regions_.clear();
        shadow_caster_regions_.reserve(instances.size());
    }
    // Consider the full scene roster: an offscreen caster can still reach the view.
    for (size_t index = 0; index < instances.size(); ++index) {
        const Instance& instance = instances[index];
        const MeshOffsets& mesh = offsets_[instance.mesh];
        if (!casts_shadow(mesh)) continue;
        WorldBounds world;
        if (reuse_rigid_bounds && !mesh.joint_count) {
            world = world_bounds_[index].world;
        } else {
            Bounds local = bounds_[instance.mesh];
            if (mesh.joint_count)
                local = posed_bounds(local, palette.subspan(instance.palette_offset, mesh.joint_count), true);
            world = affine_bounds(local, instance.model);
            if (mesh.field_grass_height) extend_field_grass_bounds(world, instance, *mesh.field_grass_height);
            world.bounded = bound_deformation(world.lo, world.hi, world.magnitude, deformation);
        }
        if (!world.bounded) continue;
        std::array<Interval, 3> region{};
        for (size_t row = 0; row < axes.size(); ++row) {
            Interval range{};
            for (size_t axis = 0; axis < lo.size(); ++axis)
                range = sum(range, scaled({world.lo[axis], world.hi[axis]}, axes[row][axis]));
            lo[row] = std::min(lo[row], range.lo);
            hi[row] = std::max(hi[row], range.hi);
            region[row] = range;
        }
        if (receiver_error) {
            for (size_t axis = 0; axis < caster_magnitude.size(); ++axis)
                caster_magnitude[axis] = std::max(caster_magnitude[axis], world.magnitude[axis]);
            shadow_caster_regions_.push_back(region);
        }
        shadow_casters_.push_back(instance);
        if (mesh.alpha_cutoff) {
            std::array transform{1.f, 1.f, 0.f, 0.f};
            if (const auto& emission = mesh.surface_emission; emission && emission->opacity) {
                transform = surface_emission_materials_.at(emission->material).uv_transform;
                const auto motion = std::ranges::lower_bound(emission_motion, index, {}, &SurfaceEmissionMotion::instance);
                if (motion != emission_motion.end() && motion->instance == index) transform = motion->uv_transform;
            } else if (mesh.furnishing_opacity) {
                transform = instance.rgba;
            }
            shadow_casters_.back().rgba = transform;
        }
    }
    if (shadow_casters_.empty()) return std::nullopt;

    // Spend the map's XY resolution on visible receivers. Keep the full caster
    // depth range, including objects between the light and the camera frustum.
    if (receiver_error) {
        for (size_t row = 0; row < axes.size(); ++row) {
            double guard = 0.0;
            for (size_t axis = 0; axis < axes.size(); ++axis)
                guard += std::abs(axes[row][axis]) * ((*receiver_error)[axis] +
                                                      receivers.magnitude[axis] * shadow_roundoff);
            const auto receiver = sum(receiver_region[row], {-guard, guard});
            if (row < 2) {
                lo[row] = receiver.lo;
                hi[row] = receiver.hi;
            } else {
                lo[row] = std::min(lo[row], receiver.lo);
                hi[row] = std::max(hi[row], receiver.hi);
            }
        }
    }

    Matrix projection{};
    for (size_t row = 0; row < axes.size(); ++row) {
        auto& previous = shadow_light_region_[row];
        const auto fitted = fit_shadow_interval({lo[row], hi[row]}, previous,
                                                row == 1 ? shadow_extent.height : shadow_extent.width);
        report.shadow_projection_refitted |= fitted.lo != previous.lo || fitted.hi != previous.hi;
        previous = fitted;
        lo[row] = fitted.lo;
        hi[row] = fitted.hi;
        const double clip_span = row == 2 ? 1.0 : 2.0;
        const double scale = clip_span / (hi[row] - lo[row]);
        for (size_t col = 0; col < axes.size(); ++col)
            projection[row * 4 + col] = static_cast<float>(axes[row][col] * scale);
        projection[row * 4 + 3] = static_cast<float>(-lo[row] * scale - (row == 2 ? 0.0 : 1.0));
    }
    projection[15] = 1.0f;
    const float ambient = light.hemisphere_intensity * (brightness(light.sky_color) + brightness(light.ground_color)) * 0.5f;
    const float opacity = 0.6f * direct / (direct + ambient + 0.05f);
    const double texel = std::max(hi[0] - lo[0], hi[1] - lo[1]) / shadow_extent.width;
    const float bias = static_cast<float>(1.5 * texel / (hi[2] - lo[2]));
    shadow_depth_bias_ = bias;
    const ShadowUniform uniform{*inverse_camera, projection, {1.0f / extent_.width, 1.0f / extent_.height, opacity, bias}};
    std::memcpy(shadow_mapping_, &uniform, sizeof(uniform));

    if (receiver_error) {
        std::array<Interval, 3> region{};
        for (size_t row = 0; row < region.size(); ++row) {
            const bool depth = row == 2;
            const double scale = (depth ? 1.0 : 2.0) / (hi[row] - lo[row]);
            const double translate = -lo[row] * scale - (depth ? 0.0 : 1.0);
            const double offset = projection[row * 4 + 3];
            const double texels = row == 0 ? shadow_extent.width : shadow_extent.height;
            // The filter reaches two texels in XY and compares the same depth at each tap.
            const double filter = depth ? 0.0 : 4 / texels;
            double margin = (filter + 2 * (std::abs(offset - translate) + std::abs(offset) * shadow_roundoff)) / scale;
            for (size_t axis = 0; axis < axes.size(); ++axis) {
                const double coefficient = projection[row * 4 + axis];
                const double coefficient_error = std::abs(coefficient - axes[row][axis] * scale) +
                                                 shadow_roundoff * std::abs(coefficient);
                margin += ((caster_magnitude[axis] + receivers.magnitude[axis]) * coefficient_error +
                           (*receiver_error)[axis] * std::abs(coefficient) * (1 + shadow_roundoff)) / scale;
            }
            region[row] = sum(receiver_region[row], {-margin, margin});
        }
        size_t visible_count = 0;
        for (size_t i = 0; i < shadow_casters_.size(); ++i) {
            const auto& caster = shadow_caster_regions_[i];
            // A caster beyond the farthest receiver in the light's direction cannot occlude it.
            if (caster[0].hi < region[0].lo || caster[0].lo > region[0].hi ||
                caster[1].hi < region[1].lo || caster[1].lo > region[1].hi || caster[2].lo > region[2].hi)
                continue;
            shadow_casters_[visible_count++] = shadow_casters_[i];
        }
        report.culled_shadow_casters = static_cast<uint32_t>(shadow_casters_.size() - visible_count);
        shadow_casters_.resize(visible_count);
    }
    if (shadow_casters_.empty()) return VertexConstants{projection, constants.deformation};
    std::ranges::sort(shadow_casters_, {}, &Instance::mesh);
    constexpr auto limit = std::min<std::uint64_t>(UINT32_MAX, std::numeric_limits<std::size_t>::max() / sizeof(Instance));
    grow_upload(shadow_instances_, shadow_instance_mapping_, shadow_instance_capacity_,
                static_cast<uint32_t>(shadow_casters_.size()), static_cast<uint32_t>(limit),
                sizeof(Instance), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
    std::memcpy(shadow_instance_mapping_, shadow_casters_.data(), shadow_casters_.size() * sizeof(Instance));
    return VertexConstants{projection, constants.deformation};
}

void OffscreenRenderer::Impl::draw_shadows(const VertexConstants& constants, RenderReport& report) {
    draw_casters(shadow_framebuffer_, shadow_casters_, shadow_instances_.handle, constants, &report);
}

void OffscreenRenderer::Impl::draw_casters(VkFramebuffer framebuffer, std::span<const Instance> casters,
                                           VkBuffer instance_buffer, const VertexConstants& constants,
                                           RenderReport* report) {
    VkClearValue clear{};
    clear.depthStencil = {1.0f, 0};
    VkRenderPassBeginInfo pass{};
    pass.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    pass.renderPass = shadow_pass_;
    pass.framebuffer = framebuffer;
    pass.renderArea = {{0, 0}, shadow_extent};
    pass.clearValueCount = 1;
    pass.pClearValues = &clear;
    vkCmdBeginRenderPass(commands_, &pass, VK_SUBPASS_CONTENTS_INLINE);
    if (casters.empty()) {
        vkCmdEndRenderPass(commands_);
        return;
    }
    uint32_t geometry_batch = UINT32_MAX;
    const Pipeline* active = nullptr;
    const auto rigid = constants.without_wave();
    std::optional<bool> rigid_wave;
    for (uint32_t first = 0; first < casters.size();) {
        const auto mesh_index = casters[first].mesh;
        uint32_t end = first + 1;
        while (end < casters.size() && casters[end].mesh == mesh_index) ++end;
        const MeshOffsets& mesh = offsets_[mesh_index];
        if (geometry_batch != mesh.geometry_batch) {
            geometry_batch = mesh.geometry_batch;
            bind_geometry(geometry_batch, instance_buffer);
        }
        const Pipeline& program = shadow_caster_pipeline(mesh);
        if (active != &program) {
            vkCmdBindPipeline(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, program.handle);
            if (mesh.field_grass_height)
                vkCmdBindDescriptorSets(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, program.layout, 0, 1,
                                        &field_grass_set_, 0, nullptr);
            if (mesh.joint_count)
                vkCmdBindDescriptorSets(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, program.layout, 1, 1,
                                        &palette_set_, 0, nullptr);
            active = &program;
            rigid_wave.reset();
        }
        if (rigid_wave != mesh.rigid_wave) {
            const auto& draw = mesh.rigid_wave ? rigid : constants;
            vkCmdPushConstants(commands_, program.layout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(draw), &draw);
            rigid_wave = mesh.rigid_wave;
        }
        if (mesh.alpha_cutoff) {
            auto opacity = mesh.directional_shadow_opacity;
            if (mesh.surface_emission && mesh.surface_emission->opacity)
                opacity = texture_sets_[*mesh.surface_emission->opacity];
            if (mesh.furnishing_opacity) opacity = texture_sets_[*mesh.furnishing_opacity];
            const bool authored_opacity = opacity != VK_NULL_HANDLE;
            if (!opacity) {
                const auto texture = mesh.foliage ? mesh.foliage->opacity.value_or(mesh.foliage->gray) : *mesh.texture;
                opacity = texture_sets_[texture];
            }
            const bool authored_mips = authored_opacity || (mesh.foliage && mesh.foliage->authored_shadow_mips);
            struct { float cutoff; uint32_t use_red, front_faces_only, use_opacity_mips; }
                mask{*mesh.alpha_cutoff, mesh.foliage || authored_opacity ? 1u : 0u,
                     mesh.front_faces_only ? 1u : 0u, authored_mips ? 1u : 0u};
            vkCmdBindDescriptorSets(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, program.layout, 0, 1,
                                    &opacity, 0, nullptr);
            vkCmdPushConstants(commands_, program.layout, VK_SHADER_STAGE_FRAGMENT_BIT, sizeof(VertexConstants),
                               sizeof(mask), &mask);
        }
        vkCmdDrawIndexed(commands_, mesh.index_count, end - first, mesh.first_index, mesh.first_vertex, first);
        if (report) {
            ++report->shadow_draws;
            report->plant_wind_shadow_draws += mesh.plant_wind.has_value();
            report->field_grass_shadow_draws += field_grass_wind_active_ && mesh.field_grass_height.has_value();
            report->shadow_only_draws += mesh.directional_shadow_only;
            report->shadow_triangles += static_cast<uint64_t>(mesh.index_count / 3) * (end - first);
        }
        first = end;
    }
    vkCmdEndRenderPass(commands_);
}

bool OffscreenRenderer::Impl::draw_fish_mask(const VertexConstants& constants, std::span<const Instance> instances) {
    if (!water_.handle || !fish_mask_.handle) return false;
    bool active = false;
    uint32_t batch = UINT32_MAX;
    for (uint32_t first = 0; first < instances.size();) {
        const auto id = instances[first].mesh;
        const auto& mesh = offsets_[id];
        uint32_t end = first + 1;
        while (end < instances.size() && instances[end].mesh == id) ++end;
        if (mesh.water_mask) {
            if (!active) {
                const VkClearValue clear{.depthStencil = {1.f, 0}};
                const VkRenderPassBeginInfo pass{.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
                    .renderPass = fish_pass_, .framebuffer = fish_framebuffer_, .renderArea = {{0, 0}, extent_},
                    .clearValueCount = 1, .pClearValues = &clear};
                vkCmdBeginRenderPass(commands_, &pass, VK_SUBPASS_CONTENTS_INLINE);
                vkCmdBindPipeline(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, fish_mask_.handle);
                vkCmdBindDescriptorSets(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, fish_mask_.layout, 0, 1,
                                        &palette_set_, 0, nullptr);
                const auto rigid = constants.without_wave();
                vkCmdPushConstants(commands_, fish_mask_.layout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(rigid), &rigid);
                active = true;
            }
            if (batch != mesh.geometry_batch) {
                batch = mesh.geometry_batch;
                bind_geometry(batch, instances_.handle);
            }
            vkCmdDrawIndexed(commands_, mesh.index_count, end - first, mesh.first_index, mesh.first_vertex, first);
        }
        first = end;
    }
    if (active) vkCmdEndRenderPass(commands_);
    return active;
}

void OffscreenRenderer::Impl::begin_frame_commands() {
    check(vkResetCommandPool(device_, command_pool_, 0), "vkResetCommandPool");
    VkCommandBufferBeginInfo recording{};
    recording.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    recording.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    check(vkBeginCommandBuffer(commands_, &recording), "vkBeginCommandBuffer");
    if (timestamps_) {
        vkCmdResetQueryPool(commands_, timestamps_, 0, 3);
        vkCmdWriteTimestamp(commands_, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, timestamps_, 0);
    }
}

RenderReport OffscreenRenderer::Impl::render_opaque_hud(std::span<const Sprite> sprites) {
    if (!borrowed_ || options_.read_pixels || sprites.empty() || sprites.size() > max_sprites ||
        !std::ranges::all_of(sprites, [&](const Sprite& sprite) { return valid_sprite(sprite, texture_sets_.size()); }))
        throw std::invalid_argument("invalid native opaque HUD inputs");
    wait_for_submission();
    upload_sprites(sprites);
    const auto begin = Clock::now();
    begin_frame_commands();
    timed_shadows_ = false;
    if (timestamps_) vkCmdWriteTimestamp(commands_, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, timestamps_, 1);
    std::array<VkClearValue, 2> clear{};
    clear[0].color = {{0.f, 0.f, 0.f, 1.f}};
    clear[1].depthStencil = {1.f, 0};
    const VkRenderPassBeginInfo pass{.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
        .renderPass = render_pass_, .framebuffer = framebuffer_, .renderArea = {{0, 0}, extent_},
        .clearValueCount = static_cast<uint32_t>(clear.size()), .pClearValues = clear.data()};
    RenderReport report;
    vkCmdBeginRenderPass(commands_, &pass, VK_SUBPASS_CONTENTS_INLINE);
    if (reads_opaque_depth()) vkCmdNextSubpass(commands_, VK_SUBPASS_CONTENTS_INLINE);
    draw_sprites(sprites, report);
    vkCmdEndRenderPass(commands_);
    if (timestamps_) vkCmdWriteTimestamp(commands_, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, timestamps_, 2);
    report.cpu_submission_ms = std::chrono::duration<double, std::milli>(submit_commands(!options_.queue_ordered) - begin).count();
    image_ready_ = true;
    return report;
}

double OffscreenRenderer::Impl::submit(const VertexConstants& constants,
                                       std::span<const Instance> instances, std::span<const Sprite> sprites,
                                       std::optional<uint32_t> edge_texture, const LightConstants& lighting,
                                       float water_phase, uint32_t opaque_count, uint32_t ring_count, uint32_t refraction_count,
                                       uint32_t translucent_ocean_count,
                                       const std::optional<VertexConstants>& shadow,
                                       std::span<const SurfaceEmissionDraw> surface_emission,
                                       const std::optional<SkyAtmosphereDraw>& sky, std::optional<ParkCloudModel> clouds,
                                       const std::optional<SceneTone>& scene_tone, std::optional<size_t> moon_phase,
                                       const ParkProbeTerrainInputs& probe, const std::optional<ParkCloudState>& probe_clouds,
                                       const std::optional<ParkFacadeControls>& park_facade,
                                       const std::optional<RoomProbeFrame>& room_probe,
                                       const HomeRoomProbeScene* home_room_probe, const RoomProbeScene* greenhouse_probe,
                                       const std::optional<IndoorSurfaceScene>& indoor_scene,
                                       const IndoorLocalLights* indoor_local_lights,
                                       uint64_t source_frame,
                                       RenderReport& report, const std::array<float, 4>& waterfall_flow,
                                       std::optional<CameraFilter> camera_filter,
                                       const MenuPreviewDraw* menu_preview, uint32_t preview_opaque_count) {
    const auto begin = Clock::now();
    begin_frame_commands();
    // Material receivers have a statically bound depth descriptor, including on a first unlit frame.
    if (shadow || (material_shadows_ && !shadow_image_initialized_)) {
        draw_shadows(shadow.value_or(VertexConstants{}), report);
        shadow_image_initialized_ = true;
    }
    if (material_shadows_ && (overhead_ || !overhead_initialized_)) {
        draw_casters(overhead_framebuffer_, overhead_ ? std::span<const Instance>(overhead_casters_) : std::span<const Instance>{},
                     overhead_instances_.handle, overhead_.value_or(VertexConstants{}), nullptr);
        overhead_initialized_ = true;
    }
    if (material_shadows_) {
        material_shadow_ready_ = shadow && probe.surface && valid_park_probe_surface(*probe.surface);
        MaterialShadowUniform uniform{};
        if (material_shadow_ready_) {
            uniform.light_camera = shadow->camera;
            uniform.parameters = {std::clamp(probe.surface->directional_shadow_weight, 0.f, 1.f), shadow_depth_bias_, 0, 0};
        }
        if (overhead_) {
            uniform.overhead_camera = overhead_->camera;
            uniform.overhead_parameters = {1.f, overhead_bias_, overhead_top_, overhead_span_};
        }
        std::memcpy(material_shadow_mapping_, &uniform, sizeof(uniform));
    }
    if (timestamps_)
        vkCmdWriteTimestamp(commands_, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, timestamps_, 1);
    if (sky) record_sky_atlas(sky->parameters.scatter);
    record_park_probe(sky.has_value(), probe, probe_clouds, source_frame, report);
    record_room_probe(room_probe, source_frame, report);
    record_room_probe_scene(greenhouse_probe, source_frame, report);
    record_home_room_probe(home_room_probe, source_frame, report);
    record_park_surface(sky, probe, park_facade, scene_tone);
    std::optional<VkDescriptorImageInfo> indoor_probe;
    if (indoor_scene) {
        if (home_room_probe) {
            if (const auto slot = home_room_probe_cycle_.active_slot_for(indoor_scene->probe_eye_gain)) {
                indoor_probe = home_room_probe_atlas_->sampled(*slot);
                report.home_room_probe_atlas_sampled = true;
            }
        } else if (const auto slot = room_probe_cycle_.active_slot()) {
            indoor_probe = room_probe_atlas_->sampled(*slot);
        }
    }
    if (indoor_scene && greenhouse_probe) {
        if (const auto slot = room_probe_scene_cycle_.active_greenhouse_atlas(*greenhouse_probe, indoor_scene->probe_eye_gain)) {
            indoor_probe = room_probe_scene_atlas_->sampled(*slot);
            report.greenhouse_probe_atlas_sampled = true;
        }
    }
    auto receiver_scene = indoor_scene;
    if (receiver_scene) receiver_scene->probe_controls[2] = float(report.greenhouse_probe_atlas_sampled);
    record_indoor_surface(std::move(receiver_scene), indoor_probe, indoor_local_lights);
    fish_mask_active_ = draw_fish_mask(constants, instances);

    std::array<VkClearValue, 2> clear{};
    clear[0].color = {{0.0f, 0.0f, 0.0f, 1.0f}};
    clear[1].depthStencil = {1.0f, 0};
    VkRenderPassBeginInfo pass{};
    pass.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    pass.renderPass = refraction_count ? furnishing_prepare_pass_ : render_pass_;
    pass.framebuffer = framebuffer_;
    pass.renderArea = {{0, 0}, extent_};
    pass.clearValueCount = static_cast<std::uint32_t>(clear.size());
    pass.pClearValues = clear.data();
    const bool linear_sky = sky && scene_tone && sky_tone_.pass;
    const auto draw_background = [&] {
        if (sky) {
            draw_sky(linear_sky);
            report.sky_drawn = true;
        }
        if (moon_phase) {
            draw_vr_moon(*moon_phase, linear_sky);
            report.moon_drawn = true;
        }
        if (clouds) {
            draw_park_clouds(*clouds, linear_sky);
            report.clouds_drawn = true;
        }
    };
    if (linear_sky) {
        const VkRenderPassBeginInfo background{.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
            .renderPass = sky_tone_.pass, .framebuffer = sky_tone_.framebuffer, .renderArea = {{0, 0}, extent_},
            .clearValueCount = 1, .pClearValues = clear.data()};
        vkCmdBeginRenderPass(commands_, &background, VK_SUBPASS_CONTENTS_INLINE);
        draw_background();
        vkCmdEndRenderPass(commands_);
    }
    vkCmdBeginRenderPass(commands_, &pass, VK_SUBPASS_CONTENTS_INLINE);
    if (linear_sky) {
        resolve_sky(*scene_tone);
        report.sky_tone_applied = true;
    } else draw_background();
    if (!instances.empty()) {
        if (water_.handle)
            vkCmdPushConstants(commands_, fish_mask_active_ ? water_fish_.layout : water_.layout,
                               VK_SHADER_STAGE_FRAGMENT_BIT, water_phase_offset,
                               sizeof(water_phase), &water_phase);
        draw_instances(constants, instances.first(opaque_count), 0, edge_texture, lighting, surface_emission, report);
    }
    if (reads_opaque_depth()) {
        vkCmdNextSubpass(commands_, VK_SUBPASS_CONTENTS_INLINE);
        if (shadow) {
            vkCmdBindPipeline(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, shadow_apply_.handle);
            vkCmdBindDescriptorSets(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, shadow_apply_.layout, 0, 1,
                                    &shadow_set_, 0, nullptr);
            vkCmdDraw(commands_, 3, 1, 0, 0);
        }
    }
    const auto first_refractive = opaque_count + ring_count;
    if (refraction_count) {
        vkCmdEndRenderPass(commands_);
        copy_furnishing_water_inputs();
        if (ring_count || !furnishing_ring_ready_) {
            const VkClearValue zero{};
            const VkRenderPassBeginInfo heights{.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
                .renderPass = furnishing_ring_pass_, .framebuffer = furnishing_ring_target_,
                .renderArea = {{0, 0}, furnishing_ring_extent_}, .clearValueCount = 1, .pClearValues = &zero};
            vkCmdBeginRenderPass(commands_, &heights, VK_SUBPASS_CONTENTS_INLINE);
            draw_instances(constants, instances.subspan(opaque_count, ring_count), opaque_count,
                           std::nullopt, lighting, {}, report);
            vkCmdEndRenderPass(commands_);
            furnishing_ring_ready_ = true;
        }
        pass.renderPass = furnishing_resume_pass_;
        pass.clearValueCount = 0;
        pass.pClearValues = nullptr;
        vkCmdBeginRenderPass(commands_, &pass, VK_SUBPASS_CONTENTS_INLINE);
        const auto opaque_refractors = refraction_count - translucent_ocean_count;
        draw_instances(constants, instances.subspan(first_refractive, opaque_refractors), first_refractive,
                       std::nullopt, lighting, {}, report);
        if (reads_opaque_depth()) vkCmdNextSubpass(commands_, VK_SUBPASS_CONTENTS_INLINE);
        const auto first_ocean_overlay = first_refractive + opaque_refractors;
        if (translucent_ocean_count)
            draw_instances(constants, instances.subspan(first_ocean_overlay, translucent_ocean_count), first_ocean_overlay,
                           std::nullopt, lighting, {}, report);
    }
    const auto first_alpha = first_refractive + refraction_count;
    if (first_alpha != instances.size())
        draw_instances(constants, instances.subspan(first_alpha), first_alpha, std::nullopt, lighting, {}, report,
                       source_frame, waterfall_flow);
    if (camera_filter) {
        vkCmdEndRenderPass(commands_);
        copy_postprocess_color();
        pass.renderPass = postprocess_resume_pass_;
        pass.clearValueCount = 0;
        pass.pClearValues = nullptr;
        vkCmdBeginRenderPass(commands_, &pass, VK_SUBPASS_CONTENTS_INLINE);
        if (reads_opaque_depth()) vkCmdNextSubpass(commands_, VK_SUBPASS_CONTENTS_INLINE);
        vkCmdBindPipeline(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, camera_filter_.handle);
        const std::array sets{furnishing_set_, texture_sets_[camera_filter->texture]};
        vkCmdBindDescriptorSets(commands_, VK_PIPELINE_BIND_POINT_GRAPHICS, camera_filter_.layout, 0,
                                static_cast<uint32_t>(sets.size()), sets.data(), 0, nullptr);
        vkCmdPushConstants(commands_, camera_filter_.layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                           sizeof(camera_filter->preset), &camera_filter->preset);
        vkCmdDraw(commands_, 3, 1, 0, 0);
        report.camera_filter_applied = true;
    }
    if (!sprites.empty())
        draw_sprites(sprites, report);
    vkCmdEndRenderPass(commands_);
    if (menu_preview && !menu_preview->instances.empty()) {
        // Keep the title's HUD color and give the evaluated model view its own depth.
        constexpr auto attachment_stages = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
            VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
        constexpr VkMemoryBarrier preserve{.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
            .srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT |
                VK_ACCESS_INPUT_ATTACHMENT_READ_BIT,
            .dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT};
        vkCmdPipelineBarrier(commands_, attachment_stages | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                             attachment_stages, 0, 1, &preserve, 0, nullptr, 0, nullptr);
        pass.renderPass = menu_preview_pass_;
        pass.clearValueCount = static_cast<uint32_t>(clear.size());
        pass.pClearValues = clear.data();
        vkCmdBeginRenderPass(commands_, &pass, VK_SUBPASS_CONTENTS_INLINE);
        const VertexConstants preview_camera{menu_preview->camera, {}};
        const auto first = static_cast<uint32_t>(instances.size());
        const auto before = report.draws;
        draw_instances(preview_camera, menu_preview->instances.first(preview_opaque_count), first, {}, {}, {}, report);
        if (reads_opaque_depth()) vkCmdNextSubpass(commands_, VK_SUBPASS_CONTENTS_INLINE);
        draw_instances(preview_camera, menu_preview->instances.subspan(preview_opaque_count),
                       first + preview_opaque_count, {}, {}, {}, report);
        report.menu_preview_draws = report.draws - before;
        vkCmdEndRenderPass(commands_);
    }
    if (timestamps_)
        vkCmdWriteTimestamp(commands_, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, timestamps_, 2);

    if (options_.read_pixels) {
        VkBufferImageCopy copy{};
        copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        copy.imageExtent = {extent_.width, extent_.height, 1};
        vkCmdCopyImageToBuffer(commands_, color_.handle, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                               readback_.handle, 1, &copy);
        VkBufferMemoryBarrier to_host{};
        to_host.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
        to_host.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        to_host.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
        to_host.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        to_host.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        to_host.buffer = readback_.handle;
        to_host.size = VK_WHOLE_SIZE;
        vkCmdPipelineBarrier(commands_, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
                             0, 0, nullptr, 1, &to_host, 0, nullptr);
    }
    return std::chrono::duration<double, std::milli>(submit_commands(!options_.queue_ordered) - begin).count();
}

Clock::time_point OffscreenRenderer::Impl::submit_commands(bool wait) {
    check(vkEndCommandBuffer(commands_), "vkEndCommandBuffer");

    VkSubmitInfo submission{};
    submission.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submission.commandBufferCount = 1;
    submission.pCommandBuffers = &commands_;
    check(vkResetFences(device_, 1, &finished_), "vkResetFences");
    check(vkQueueSubmit(queue_, 1, &submission, finished_), "vkQueueSubmit");
    submission_unfinished_ = true;
    const auto submitted = Clock::now();
    if (wait) wait_for_submission();
    return submitted;
}

void OffscreenRenderer::Impl::wait_for_submission() {
    if (!submission_unfinished_) return;
    check(vkWaitForFences(device_, 1, &finished_, VK_TRUE, UINT64_MAX), "vkWaitForFences");
    submission_unfinished_ = false;
}

std::optional<GpuRenderTiming> OffscreenRenderer::Impl::gpu_timing() const {
    if (!timestamps_)
        return std::nullopt;
    std::array<std::uint64_t, 3> ticks{};
    check(vkGetQueryPoolResults(device_, timestamps_, 0, static_cast<uint32_t>(ticks.size()), sizeof(ticks), ticks.data(),
                                sizeof(ticks[0]), VK_QUERY_RESULT_64_BIT),
          "vkGetQueryPoolResults");
    const auto mask = timestamp_bits_ == 64 ? UINT64_MAX : (std::uint64_t{1} << timestamp_bits_) - 1;
    const auto elapsed_ms = [&](uint64_t end) {
        return static_cast<double>((end - ticks[0]) & mask) * properties_.limits.timestampPeriod / 1e6;
    };
    GpuRenderTiming timing{.frame_ms = elapsed_ms(ticks[2])};
    if (timed_shadows_) timing.shadow_casters_ms = elapsed_ms(ticks[1]);
    return timing;
}

void OffscreenRenderer::Impl::initialize(std::span<const Mesh> meshes, std::span<const Texture> textures) {
    if (options_.queue_ordered && (!borrowed_ || options_.read_pixels))
        throw std::invalid_argument("queue-ordered native rendering needs a supplied device and no readback");
    if (!extent_.width || !extent_.height ||
        std::uint64_t{extent_.width} * extent_.height > std::numeric_limits<std::size_t>::max() / 4)
        throw std::invalid_argument("invalid native scene render dimensions");
    // The standalone viewer can append a local status atlas to a full catalog.
    if (textures.size() > max_snapshot_textures + 1)
        throw std::invalid_argument("too many native scene textures");
    VkDeviceSize texture_bytes = 0;
    for (const Texture& texture : textures) {
        const auto pixels = VkDeviceSize{texture.width} * texture.height;
        if (!texture.width || !texture.height || texture.width > 8192 || texture.height > 8192 ||
            pixels > (16ull << 20) || texture_payload_bytes(texture) != texture.rgba.size() ||
            !valid_texture_encoding(texture) || !valid_texture_mips(texture))
            throw std::invalid_argument("invalid native scene texture dimensions or encoded bytes");
        if ((texture.repeat_v && !texture.clamp) || (texture.clamp_v && texture.clamp))
            throw std::invalid_argument("invalid asymmetric native scene sampler");
        texture_bytes = texture_offset(texture_bytes, texture) + texture_storage_bytes(texture);
    }
    if (texture_bytes > (512ull << 20))
        throw std::invalid_argument("native scene texture bytes exceed the upload limit");
    const auto geometry_bytes = prepare_geometry(meshes, textures);
    create_device(textures);
    upload_geometry(meshes, geometry_bytes);
    create_targets();
    if (options_.sky_tone) create_sky_tone();
    if (options_.shadows) create_shadow_targets();
    create_commands();
    create_pipeline(flat_, MaterialPass::flat);
    if (has_water_) create_pipeline(water_, MaterialPass::water);
    if (std::ranges::any_of(offsets_, [](const auto& mesh) { return ocean_surface(mesh.water); }))
        create_furnishing_water_resources();
    if (std::ranges::any_of(offsets_, [](const auto& mesh) { return mesh.water == WaterSurface::ocean; }))
        create_pipeline(ocean_, MaterialPass::ocean);
    if (std::ranges::any_of(offsets_, [](const auto& mesh) { return mesh.water == WaterSurface::ocean_translucent; }))
        create_pipeline(ocean_translucent_, MaterialPass::ocean_translucent);
    if (!textures.empty()) {
        upload_textures(textures, texture_bytes);
        create_texture_descriptors(textures);
        create_pipeline(textured_, MaterialPass::textured);
        if (std::ranges::any_of(offsets_, &MeshOffsets::seabed)) {
            create_pipeline(seabed_, MaterialPass::seabed);
        }
        if (std::ranges::any_of(offsets_, [](const MeshOffsets& mesh) { return mesh.alpha_blend && !mesh.joint_count; }))
            create_pipeline(alpha_blend_, MaterialPass::alpha_blend);
        if (std::ranges::any_of(offsets_, [](const MeshOffsets& mesh) { return mesh.texture && mesh.alpha_cutoff && !mesh.joint_count; }))
            create_pipeline(masked_, MaterialPass::masked);
        if (has_foliage_) create_pipeline(foliage_, MaterialPass::foliage);
        if (has_masked_foliage_) create_pipeline(masked_foliage_, MaterialPass::masked_foliage);
        if (has_skin_) {
            const std::array bindings{VkDescriptorSetLayoutBinding{
                0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr}};
            create_descriptor(bindings, palette_layout_, palette_pool_, palette_set_);
            if (std::ranges::any_of(offsets_, [](const MeshOffsets& mesh) {
                    return mesh.joint_count && !mesh.alpha_cutoff && !mesh.alpha_blend;
                }))
                create_pipeline(skinned_textured_, MaterialPass::textured, true);
            if (std::ranges::any_of(offsets_, [](const MeshOffsets& mesh) { return mesh.joint_count && mesh.alpha_cutoff; }))
                create_pipeline(skinned_masked_, MaterialPass::masked, true);
            if (std::ranges::any_of(offsets_, [](const MeshOffsets& mesh) { return mesh.joint_count && mesh.alpha_blend; }))
                create_pipeline(skinned_alpha_blend_, MaterialPass::alpha_blend, true);
        }
        if (has_grass_) {
            const std::array bindings{
                VkDescriptorSetLayoutBinding{0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1,
                    VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
                VkDescriptorSetLayoutBinding{1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
                    VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
                VkDescriptorSetLayoutBinding{2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
                    VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
                VkDescriptorSetLayoutBinding{3, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1,
                    VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
            };
            create_descriptor(std::span(bindings).first(material_shadows_ ? 4 : has_grass_normal_ ? 2 : 1),
                              grass_layout_, grass_pool_, grass_set_);
            create_buffer(grass_buffer_, sizeof(GrassUniform), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
            check(vkMapMemory(device_, grass_buffer_.memory, 0, VK_WHOLE_SIZE, 0, &grass_mapping_), "vkMapMemory (grass parameters)");
            write_buffer_descriptor(grass_set_, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, grass_buffer_, sizeof(GrassUniform));
            if (material_shadows_) write_material_shadow_descriptors(grass_set_, 2, 3);
            create_pipeline(grass_, MaterialPass::grass);
            if (has_grass_normal_) create_pipeline(grass_detail_, MaterialPass::grass_detail);
        }
    }
    if (options_.shadows) create_shadow_pipelines();
    if (options_.prepare_streamed_effects) {
        // Prepare material profiles without reserving any streamed mesh or texture IDs.
        MeshOffsets fish_mask{};
        fish_mask.water_mask = true;
        fish_mask.joint_count = 1;
        asset_materials_ready(std::span(&fish_mask, 1), AssetMaterialLayouts{.palette = true}, true);

        if (options_.soft_depth && texture_layout_) {
            MeshOffsets mapped{};
            mapped.texture = 0;
            mapped.alpha_blend = true;
            mapped.soft_depth = SoftDepthMaterial{.particle_surface = ParticleSurfaceMaterial{ParticleSurfaceMode::water_spray, 0}};
            auto additive = mapped;
            additive.soft_depth->particle_surface->mode = ParticleSurfaceMode::river_ripple;
            auto soft_depth = mapped;
            soft_depth.soft_depth->particle_surface.reset();
            auto skinned = soft_depth;
            skinned.joint_count = 1;
            const std::array effects{mapped, additive, soft_depth, skinned};
            asset_materials_ready(effects, AssetMaterialLayouts{.palette = true, .surface_maps = true}, true);
        }
    }
}

void OffscreenRenderer::Impl::bind_geometry(uint32_t batch, VkBuffer instances) {
    if (batch) {
        const auto& geometry = geometry_batches_[batch - 1];
        const auto vertices = geometry.buffer.handle;
        const std::array buffers{vertices, instances, vertices, vertices, vertices};
        const std::array<VkDeviceSize, 5> starts{0, 0, geometry.uv_offset, geometry.skin_offset, geometry.surface_offset};
        const uint32_t bindings = geometry.surface_offset != geometry.index_offset ? 5 :
                                  geometry.skin_offset != geometry.surface_offset ? 4 : 3;
        vkCmdBindVertexBuffers(commands_, 0, bindings, buffers.data(), starts.data());
        vkCmdBindIndexBuffer(commands_, geometry.buffer.handle, geometry.index_offset, VK_INDEX_TYPE_UINT32);
        return;
    }
    const std::array buffers{geometry_.handle, instances, geometry_.handle, geometry_.handle};
    const std::array<VkDeviceSize, 4> starts{0, 0, texcoords_offset_, skin_offset_};
    vkCmdBindVertexBuffers(commands_, 0, has_skin_ ? 4 : (has_texcoords_ ? 3 : 2), buffers.data(), starts.data());
    vkCmdBindIndexBuffer(commands_, geometry_.handle, index_offset_, VK_INDEX_TYPE_UINT32);
}

#include "park_grass_vulkan.inc"
#include "sky_capture/room_probe_scene_vulkan.inc"

bool OffscreenRenderer::Impl::asset_materials_ready(std::span<const MeshOffsets> meshes,
    const AssetMaterialLayouts& layouts, bool create) {
    bool ready = true;
    const auto require_layout = [&](VkDescriptorSetLayout handle, auto create_layout) {
        if (handle) return;
        if (create) {
            create_layout();
            ++asset_material_generation_;
        } else {
            ready = false;
        }
    };
    const auto require_pipeline = [&](Pipeline& pipeline, MaterialPass pass, bool skinned = false, bool plant = false,
                                      bool field = false) {
        if (pipeline.handle) return;
        if (create) ensure_pipeline(pipeline, pass, skinned, false, plant, field);
        else ready = false;
    };
    if (layouts.palette) require_layout(palette_layout_, [&] {
        const std::array bindings{VkDescriptorSetLayoutBinding{
            0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr}};
        create_descriptor(bindings, palette_layout_, palette_pool_, palette_set_);
    });
    if (layouts.surface_emission) require_layout(surface_emission_layout_, [&] {
        const std::array bindings{VkDescriptorSetLayoutBinding{
            0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr}};
        create_descriptor(bindings, surface_emission_layout_, surface_emission_pool_, surface_emission_set_);
    });
    if (layouts.furnishing_gradient) require_layout(furnishing_gradient_layout_, [&] {
        const std::array bindings{VkDescriptorSetLayoutBinding{
            0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr}};
        create_descriptor(bindings, furnishing_gradient_layout_, furnishing_gradient_pool_, furnishing_gradient_set_);
    });
    if (layouts.resident_face) require_layout(resident_face_layout_, [&] {
        const std::array bindings{VkDescriptorSetLayoutBinding{
            0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr}};
        create_descriptor(bindings, resident_face_layout_, resident_face_pool_, resident_face_set_);
    });
    if (layouts.house_window) require_layout(house_window_layout_, [&] {
        const std::array bindings{VkDescriptorSetLayoutBinding{
            0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr}};
        create_descriptor(bindings, house_window_layout_, house_window_pool_, house_window_set_);
    });
    if (layouts.surface_maps) require_layout(surface_map_layout_, [&] {
        const std::array bindings{
            VkDescriptorSetLayoutBinding{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT},
            VkDescriptorSetLayoutBinding{1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT},
        };
        VkDescriptorSetLayoutCreateInfo info{};
        info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        info.bindingCount = static_cast<uint32_t>(bindings.size());
        info.pBindings = bindings.data();
        check(vkCreateDescriptorSetLayout(device_, &info, nullptr, &surface_map_layout_),
              "vkCreateDescriptorSetLayout (mapped surface textures)");
    });
    if (layouts.park_grass) require_layout(park_grass_material_layout_, [&] { create_park_grass_resources(); });
    if (layouts.museum_water) require_layout(museum_water_layout_, [&] {
        require_layout(indoor_surface_layout_, [&] { create_indoor_surface_scene(); });
        const std::array bindings{
            VkDescriptorSetLayoutBinding{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
            VkDescriptorSetLayoutBinding{1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        };
        const VkDescriptorSetLayoutCreateInfo info{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
            .bindingCount = static_cast<uint32_t>(bindings.size()), .pBindings = bindings.data()};
        check(vkCreateDescriptorSetLayout(device_, &info, nullptr, &museum_water_layout_),
              "vkCreateDescriptorSetLayout (museum water)");
    });
    if (layouts.waterfall) require_layout(waterfall_layout_, [&] {
        const std::array bindings{
            VkDescriptorSetLayoutBinding{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT},
            VkDescriptorSetLayoutBinding{1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT},
            VkDescriptorSetLayoutBinding{2, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT},
        };
        const VkDescriptorSetLayoutCreateInfo info{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
            .bindingCount = static_cast<uint32_t>(bindings.size()), .pBindings = bindings.data()};
        check(vkCreateDescriptorSetLayout(device_, &info, nullptr, &waterfall_layout_),
              "vkCreateDescriptorSetLayout (waterfall)");
    });
    if (layouts.riverbed && grass_layout_) require_layout(riverbed_layout_, [&] {
        const VkSamplerCreateInfo sampler{.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
            .magFilter = VK_FILTER_LINEAR, .minFilter = VK_FILTER_LINEAR, .mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR,
            .addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT, .addressModeV = VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT,
            .addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT, .anisotropyEnable = sampler_anisotropy_,
            .maxAnisotropy = sampler_anisotropy_ ? std::min(4.0f, properties_.limits.maxSamplerAnisotropy) : 1.f,
            .maxLod = VK_LOD_CLAMP_NONE};
        if (!riverbed_mirror_v_sampler_)
            check(vkCreateSampler(device_, &sampler, nullptr, &riverbed_mirror_v_sampler_), "vkCreateSampler (riverbed)");
        std::array<VkDescriptorSetLayoutBinding, 6> bindings{};
        for (uint32_t binding = 0; binding < 5; ++binding)
            bindings[binding] = {binding, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT};
        bindings.back() = {5, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT};
        const VkDescriptorSetLayoutCreateInfo info{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
            .bindingCount = static_cast<uint32_t>(bindings.size()), .pBindings = bindings.data()};
        check(vkCreateDescriptorSetLayout(device_, &info, nullptr, &riverbed_layout_),
              "vkCreateDescriptorSetLayout (riverbed)");
    });
    for (const auto& mesh : meshes) {
        if (mesh.field_grass_height) {
            require_layout(field_grass_layout_, [&] {
                const std::array bindings{VkDescriptorSetLayoutBinding{
                    0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr}};
                create_descriptor(bindings, field_grass_layout_, field_grass_pool_, field_grass_set_);
                try {
                    create_buffer(field_grass_buffer_, sizeof(FieldGrassUniform), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
                    check(vkMapMemory(device_, field_grass_buffer_.memory, 0, VK_WHOLE_SIZE, 0, &field_grass_mapping_),
                          "map field grass wind parameters");
                    write_buffer_descriptor(field_grass_set_, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
                                            field_grass_buffer_, sizeof(FieldGrassUniform));
                } catch (...) {
                    destroy_buffer(field_grass_buffer_);
                    vkDestroyDescriptorPool(device_, std::exchange(field_grass_pool_, VK_NULL_HANDLE), nullptr);
                    vkDestroyDescriptorSetLayout(device_, std::exchange(field_grass_layout_, VK_NULL_HANDLE), nullptr);
                    field_grass_set_ = {};
                    throw;
                }
            });
            if (!mesh.grass) require_pipeline(field_grass_, MaterialPass::field_grass);
            else if (mesh.grass->normal) {
                require_pipeline(field_grass_material_[1], MaterialPass::grass_detail, false, false, true);
                require_pipeline(field_grass_material_[2], MaterialPass::grass_edge, false, false, true);
            } else require_pipeline(field_grass_material_[0], MaterialPass::grass, false, false, true);
        }
        if (options_.shadows && !shadow_caster_ready(mesh, create)) ready = false;
        if (mesh.directional_shadow_only) continue;
        const bool skin = mesh.joint_count != 0;
        if (mesh.park_grass) {
            require_pipeline(park_grass_, MaterialPass::park_grass);
        } else if (mesh.park_surface && mesh.park_surface->indoor_roughness_scale) {
            require_layout(indoor_surface_layout_, [&] { create_indoor_surface_scene(); });
            if (mesh.park_surface->indoor_skylight)
                require_pipeline(indoor_skylight_, MaterialPass::park_indoor_skylight);
            else if (mesh.park_surface->indoor_light_mask)
                require_pipeline(indoor_light_mask_, MaterialPass::park_indoor_light_mask);
            else
                require_pipeline(skin ? skinned_indoor_surface_ : indoor_surface_, MaterialPass::park_indoor_surface, skin);
        }
        if (mesh.water_mask) {
            require_layout(fish_layout_, [&] { create_fish_targets(); });
            require_pipeline(fish_mask_, MaterialPass::fish_mask, true);
            require_pipeline(water_fish_, MaterialPass::water_fish);
            if (river_wave_.handle) require_pipeline(river_wave_fish_, MaterialPass::river_wave_fish);
            if (ocean_.handle) require_pipeline(ocean_fish_, MaterialPass::ocean_fish);
        } else if (mesh.furnishing_gradient) {
            require_pipeline(skin ? skinned_furnishing_gradient_ : furnishing_gradient_, MaterialPass::furnishing_gradient, skin);
        } else if (mesh.museum_water) {
            require_layout(furnishing_layout_, [&] { create_furnishing_water_resources(); });
            require_pipeline(museum_water_, MaterialPass::museum_water);
        } else if (mesh.furnishing_water) {
            require_layout(furnishing_layout_, [&] { create_furnishing_water_resources(); });
            require_pipeline(skin ? skinned_furnishing_water_ : furnishing_water_, MaterialPass::furnishing_water, skin);
        } else if (mesh.water != WaterSurface::none) {
            require_pipeline(water_, MaterialPass::water);
            if (ocean_surface(mesh.water))
                require_layout(furnishing_layout_, [&] { create_furnishing_water_resources(); });
            if (mesh.water == WaterSurface::ocean) {
                require_pipeline(ocean_, MaterialPass::ocean);
                if (fish_layout_) require_pipeline(ocean_fish_, MaterialPass::ocean_fish);
            }
            if (mesh.water == WaterSurface::ocean_translucent)
                require_pipeline(ocean_translucent_, MaterialPass::ocean_translucent);
        } else if (mesh.plant_wind) {
            const auto pass = mesh.foliage ? (mesh.alpha_cutoff ? MaterialPass::masked_foliage : MaterialPass::foliage) :
                                           (mesh.alpha_cutoff ? MaterialPass::masked : MaterialPass::textured);
            require_pipeline(plant_color_[plant_color_pipeline(mesh)], pass, false, true);
        } else if (mesh.foliage) {
            if (mesh.alpha_cutoff) {
                require_pipeline(skin ? skinned_masked_foliage_ : masked_foliage_, MaterialPass::masked_foliage, skin);
            } else {
                require_pipeline(skin ? skinned_foliage_ : foliage_, MaterialPass::foliage, skin);
            }
        } else if (!mesh.texture && mesh.animated_texture_shape == UINT32_MAX) {
            continue;
        } else if (mesh.emissive) {
            require_pipeline(emissive_, MaterialPass::emissive);
        } else if (mesh.resident_face) {
            require_pipeline(skin ? skinned_resident_face_ : resident_face_, MaterialPass::resident_face, skin);
        } else if (mesh.house_window) {
            require_pipeline(house_window_, MaterialPass::house_window);
        } else if (mesh.room_environment) {
            require_pipeline(room_environment_, MaterialPass::room_environment);
        } else if (mesh.wisp) {
            require_layout(soft_depth_layout_, [&] { create_soft_depth_resources(); });
            if (mesh.alpha_blend) require_pipeline(wisp_inner_, MaterialPass::wisp_inner);
            else require_pipeline(wisp_outer_, MaterialPass::wisp_outer);
        } else if (options_.soft_depth && mesh.soft_depth) {
            require_layout(soft_depth_layout_, [&] { create_soft_depth_resources(); });
            if (mesh.soft_depth->house_entrance)
                require_pipeline(house_entrance_, MaterialPass::house_entrance);
            else if (mesh.soft_depth->view_glass)
                require_pipeline(skin ? skinned_view_glass_ : view_glass_, MaterialPass::view_glass, skin);
            else if (mesh.soft_depth->wisp_flame)
                require_pipeline(wisp_flame_, MaterialPass::wisp_flame);
            else if (mesh.soft_depth->particle_surface) {
                if (mesh.soft_depth->particle_surface->mode == ParticleSurfaceMode::river_ripple)
                    require_pipeline(additive_mapped_particle_, MaterialPass::additive_mapped_particle);
                else
                    require_pipeline(mapped_particle_, MaterialPass::mapped_particle);
            }
            else if (mesh.soft_depth->oops_star_depth_bias)
                require_pipeline(depth_biased_particle_, MaterialPass::depth_biased_particle);
            else if (mesh.soft_depth->furnishing_flow) {
                const bool fountain = mesh.soft_depth->fountain.has_value();
                require_pipeline(fountain ? fountain_jet_ : furnishing_flow_,
                                 fountain ? MaterialPass::fountain_jet : MaterialPass::furnishing_flow);
            }
            else if (water_impact_height(mesh.soft_depth->furnishing_impact)) {
                require_layout(furnishing_layout_, [&] { create_furnishing_water_resources(); });
                if (mesh.soft_depth->furnishing_impact == FurnishingImpact::wake)
                    require_pipeline(swimming_wake_, MaterialPass::swimming_wake);
                else
                    require_pipeline(furnishing_ring_, MaterialPass::furnishing_ring);
            } else if (mesh.soft_depth->furnishing_impact == FurnishingImpact::splash)
                require_pipeline(furnishing_splash_, MaterialPass::furnishing_splash);
            else if (mesh.soft_depth->multiply_tint)
                require_pipeline(soft_depth_multiply_, MaterialPass::soft_depth_multiply);
            else
                require_pipeline(skin ? skinned_soft_depth_ : soft_depth_, MaterialPass::soft_depth, skin);
        } else if (mesh.surface_emission) {
            if (mesh.surface_emission->opacity)
                require_pipeline(skin ? skinned_surface_emission_cutout_ : surface_emission_cutout_,
                                 MaterialPass::surface_emission_cutout, skin);
            else if (mesh.surface_emission->normal != UINT32_MAX)
                require_pipeline(skin ? skinned_surface_emission_edge_ : surface_emission_edge_,
                                MaterialPass::surface_emission_edge, skin);
            else
                require_pipeline(skin ? skinned_surface_emission_ : surface_emission_, MaterialPass::surface_emission, skin);
        } else if (mesh.waterfall) {
            require_pipeline(waterfall_, MaterialPass::waterfall);
        } else if (mesh.riverbed) {
            if (grass_layout_) require_pipeline(riverbed_, MaterialPass::riverbed);
            require_pipeline(textured_, MaterialPass::textured);
        } else if (mesh.shoreline_foam) {
            require_pipeline(shoreline_foam_, MaterialPass::shoreline_foam);
        } else if (mesh.underwater_ring) {
            require_pipeline(underwater_ring_, MaterialPass::underwater_ring);
        } else if (mesh.furnishing_opacity) {
            require_pipeline(masked_furnishing_uv_[skin], MaterialPass::masked_furnishing_uv, skin);
        } else if (mesh.furnishing_uv != FurnishingUvMotion::none) {
            const bool rotation = mesh.furnishing_uv == FurnishingUvMotion::uniform_rotation;
            require_pipeline(furnishing_uv_pipelines_[rotation][skin],
                             rotation ? MaterialPass::rotating_furnishing_uv : MaterialPass::animated_furnishing_uv,
                             skin);
        } else if (mesh.alpha_blend) {
            require_pipeline(skin ? skinned_alpha_blend_ : alpha_blend_, MaterialPass::alpha_blend, skin);
        } else {
            auto& color = mesh.seabed ? seabed_ : mesh.alpha_cutoff ? (skin ? skinned_masked_ : masked_) :
                                            (skin ? skinned_textured_ : textured_);
            const auto material = mesh.seabed ? MaterialPass::seabed :
                                  mesh.alpha_cutoff ? MaterialPass::masked : MaterialPass::textured;
            require_pipeline(color, material, skin);
        }
    }
    return ready;
}

std::optional<uint32_t> OffscreenRenderer::Impl::register_asset(const Scene& asset, bool resident_materials,
    std::span<const StreamedTextureDigest> digests, AssetRegistrationMode mode, uint64_t geometry_ticket) {
    if ((!texture_layout_ && (!asset.textures.empty() || !std::ranges::all_of(asset.meshes, &Mesh::water_mask))) ||
        asset.meshes.empty() || asset.meshes.size() > UINT32_MAX - offsets_.size() ||
        asset.textures.size() > UINT32_MAX - texture_images_.size() ||
        (!digests.empty() && digests.size() != asset.textures.size()))
        throw std::invalid_argument("invalid streamed asset catalog");
    if (asset.ocean_normal_maps &&
        (!std::ranges::any_of(asset.meshes, [](const auto& mesh) { return ocean_surface(mesh.water); }) ||
         !std::ranges::all_of(*asset.ocean_normal_maps, [&](uint32_t index) {
             return index < asset.textures.size() && asset.textures[index].bc5_signed &&
                    !asset.textures[index].clamp && !asset.textures[index].clamp_v;
         })))
        throw std::invalid_argument("invalid original ocean normal maps");
    if (const auto& base = asset.ocean_base_wave) {
        if (!asset.ocean_normal_maps || !base->clip || !base->clip->translate_v[2] ||
            base->clip->translate_v[2]->keys.empty() || !(base->clip->frame_count > 0.f) ||
            !std::isfinite(base->translation_v) || !finite(base->normal_uv) || !finite(base->indirect_scale) ||
            !std::ranges::all_of(base->textures, [&](uint32_t index) {
                return index < asset.textures.size() && asset.textures[index].bc5_signed &&
                       !asset.textures[index].clamp && !asset.textures[index].clamp_v;
            }) || std::ranges::any_of(asset.meshes, [](const auto& mesh) {
                return ocean_surface(mesh.water) && (mesh.texcoords.size() != mesh.positions.size() ||
                                                      mesh.vertex_coverage.size() != mesh.positions.size());
            }))
            throw std::invalid_argument("invalid original ocean base wave");
    }

    const auto first_texture = static_cast<uint32_t>(texture_images_.size());
    const auto first_mesh = static_cast<uint32_t>(offsets_.size());
    const auto batch = static_cast<uint32_t>(geometry_batches_.size() + 1);
    const auto texture_limit = resident_materials ? texture_images_.size() : asset.textures.size();
    std::vector<MeshOffsets> offsets;
    std::vector<Bounds> bounds;
    std::vector<std::vector<JointRestBounds>> skin_bounds;
    if (options_.frustum_culling) skin_bounds.reserve(asset.meshes.size());
    std::vector<SurfaceEmissionConstants> surface_emission_materials;
    std::vector<FurnishingGradientConstants> furnishing_gradient_materials;
    std::vector<ResidentFaceConstants> resident_face_materials;
    std::vector<HouseWindowMaterial> house_window_materials;
    std::vector<ParkSurfaceGrazing> park_grazing;
    const auto grazing_profile = [&](const std::optional<ParkGrazingDiffuse>& material) -> std::optional<uint32_t> {
        if (!material) return UINT32_MAX;
        if (!material->valid()) return std::nullopt;
        const auto& [first, second, exponent, gain] = *material;
        const ParkSurfaceGrazing profile{{first[0], first[1], first[2], exponent}, {second[0], second[1], second[2], gain}};
        const auto registered = std::ranges::find(park_surface_grazing_, profile);
        if (registered != park_surface_grazing_.end())
            return static_cast<uint32_t>(registered - park_surface_grazing_.begin());
        const auto pending = std::ranges::find(park_grazing, profile);
        const auto index = static_cast<uint32_t>(park_surface_grazing_.size() + (pending - park_grazing.begin()));
        if (index >= park_surface_grazing_capacity) return std::nullopt;
        if (pending == park_grazing.end()) park_grazing.push_back(profile);
        return index;
    };
    uint32_t vertices = 0, indices = 0;
    uint32_t surface_map_count = 0, museum_water_count = 0, park_grass_count = 0, waterfall_count = 0, riverbed_count = 0;
    bool skinned = false;
    for (const auto& mesh : asset.meshes) {
        const bool textured = mesh.texture || mesh.foliage || mesh.animated_texture_unbound;
        const bool carries_uv = textured || (ocean_surface(mesh.water) && !mesh.texcoords.empty());
        if (mesh.positions.empty() || mesh.positions.size() > INT32_MAX - vertices ||
            mesh.indices.empty() || mesh.indices.size() > UINT32_MAX - indices || mesh.indices.size() % 3 ||
            (mesh.grass && !resident_materials) || !valid_water_mesh(mesh) ||
            mesh.joint_count > 256 || mesh.skin.size() != (mesh.joint_count ? mesh.positions.size() : 0) ||
            !std::ranges::all_of(mesh.skin, [&](const auto& influence) { return valid_influence(influence, mesh.joint_count); }) ||
            (mesh.texture && (*mesh.texture >= texture_limit ||
                             (!resident_materials && asset.textures[*mesh.texture].bc5_signed != (mesh.furnishing_water.has_value() || mesh.museum_water.has_value())))) ||
            (mesh.animated_texture_unbound && (mesh.animated_texture_shape == UINT32_MAX || mesh.texture ||
                                               mesh.alpha_cutoff || mesh.alpha_blend || mesh.foliage)) ||
            (!textured && !mesh.water_mask && (mesh.joint_count || mesh.alpha_cutoff)) ||
            mesh.texcoords.size() != (carries_uv ? mesh.positions.size() : 0) ||
            !std::ranges::all_of(mesh.positions, finite<3>) || !std::ranges::all_of(mesh.texcoords, finite<2>) ||
            std::ranges::any_of(mesh.indices, [&](uint32_t index) { return index >= mesh.positions.size(); }) ||
            (mesh.alpha_cutoff && !(*mesh.alpha_cutoff >= 0.0f && *mesh.alpha_cutoff <= 1.0f)) ||
            !valid_alpha_blend_mesh(mesh) || !valid_vertex_coverage(mesh) || !valid_textured_vertex_colors(mesh))
            throw std::invalid_argument("unsupported streamed mesh");
        skinned |= mesh.joint_count != 0;
        const auto texture = mesh.texture ? std::optional{(resident_materials ? 0 : first_texture) + *mesh.texture} :
                                            std::nullopt;
        auto foliage = mesh.foliage;
        if (foliage) {
            if (resident_materials || texture || mesh.grass ||
                bool(mesh.alpha_cutoff) != bool(foliage->opacity) || !valid_foliage_textures(*foliage, asset.textures))
                throw std::invalid_argument("invalid streamed foliage material");
            foliage->gray += first_texture;
            foliage->gradient += first_texture;
            if (foliage->opacity) *foliage->opacity += first_texture;
        }
        auto emissive = mesh.emissive;
        if (emissive) {
            if (resident_materials || !mesh.alpha_blend || mesh.joint_count || emissive->mask >= texture_limit ||
                asset.textures[emissive->mask].bc5_signed ||
                !finite<4>(emissive->static_uv) || !finite<3>(emissive->glow))
                throw std::invalid_argument("invalid streamed emissive material");
            emissive->mask += first_texture;
        }
        std::optional<SurfaceEmissionBinding> surface_emission;
        if (const auto& emission = mesh.surface_emission) {
            const bool alpha_mask = emission->alpha_mask_color.has_value();
            const auto opacity = emission->opacity;
            if (resident_materials || !texture || mesh.grass || mesh.foliage || mesh.alpha_blend ||
                (opacity ? (mesh.alpha_cutoff != .5f || !mesh.front_faces_only || emission->edge || alpha_mask ||
                            *opacity >= asset.textures.size() || asset.textures[*opacity].srgb ||
                            asset.textures[*opacity].bc5_signed) : mesh.alpha_cutoff.has_value()) ||
                emission->texture >= asset.textures.size() || asset.textures[emission->texture].srgb == alpha_mask ||
                (alpha_mask && (emission->edge || !asset.textures[emission->texture].bc7 ||
                               !finite(*emission->alpha_mask_color))) ||
                !finite(emission->uv_transform) || !std::isfinite(emission->intensity) || emission->intensity < 0.f)
                throw std::invalid_argument("invalid streamed surface emission");
            const auto material = surface_emission_materials_.size() + surface_emission_materials.size();
            if (surface_frame_slots + material >= properties_.limits.maxStorageBufferRange / sizeof(SurfaceEmissionConstants))
                throw std::length_error("too many opaque emission materials");
            surface_emission = SurfaceEmissionBinding{first_texture + emission->texture,
                                                       static_cast<uint32_t>(material), emission->shape};
            SurfaceEmissionConstants parameters{emission->uv_transform, emission->intensity};
            if (opacity) {
                surface_emission->opacity = first_texture + *opacity;
                parameters.alpha_cutoff = *mesh.alpha_cutoff;
                ++surface_map_count;
            }
            if (const auto& color = emission->alpha_mask_color)
                parameters.alpha_mask_color = {(*color)[0], (*color)[1], (*color)[2], 1.f};
            if (const auto& edge = emission->edge) {
                if (edge->normal >= asset.textures.size() || !asset.textures[edge->normal].bc5_signed ||
                    !std::isfinite(edge->sharpness) || edge->sharpness < 0.f ||
                    !std::isfinite(edge->intensity) || edge->intensity < 0.f || !valid_surface_basis(mesh))
                    throw std::invalid_argument("invalid opaque surface emission normal map or basis");
                surface_emission->normal = first_texture + edge->normal;
                parameters.edge_sharpness = edge->sharpness;
                parameters.edge_intensity = edge->intensity;
                ++surface_map_count;
            }
            surface_emission_materials.push_back(parameters);
        }
        std::optional<ResidentFaceBinding> resident_face;
        if (const auto& face = mesh.resident_face) {
            const auto textures = std::span(asset.textures);
            if (resident_materials || !texture || mesh.grass || mesh.foliage || mesh.alpha_blend || mesh.alpha_cutoff ||
                emissive || surface_emission || face->albedo >= textures.size() || face->mix >= textures.size() ||
                face->normal >= textures.size() || !textures[face->albedo].srgb || textures[face->albedo].bc5_signed ||
                textures[face->mix].srgb || textures[face->mix].bc5_signed || !textures[face->normal].bc5_signed ||
                !finite(face->skin) || !finite(face->rim) || !finite(face->iris) || !valid_surface_basis(mesh))
                throw std::invalid_argument("invalid streamed resident face material");
            const auto material = resident_face_materials_.size() + resident_face_materials.size();
            if (surface_frame_slots + material >= properties_.limits.maxStorageBufferRange / sizeof(ResidentFaceConstants))
                throw std::length_error("too many resident face materials");
            resident_face = ResidentFaceBinding{first_texture + face->albedo, first_texture + face->mix,
                                                first_texture + face->normal, static_cast<uint32_t>(material)};
            resident_face_materials.push_back({
                {face->skin[0], face->skin[1], face->skin[2], static_cast<float>(face->eye)},
                {face->rim[0], face->rim[1], face->rim[2], 0.f},
                {face->iris[0], face->iris[1], face->iris[2], 0.f},
            });
            ++surface_map_count;
        }
        if (mesh.soft_depth && (resident_materials || !texture || !mesh.alpha_blend || mesh.alpha_cutoff ||
                               mesh.grass || mesh.foliage || emissive || surface_emission || resident_face ||
                               !std::isfinite(mesh.soft_depth->fade_range) || mesh.soft_depth->fade_range < 0.f ||
                               (mesh.soft_depth->fade_range == 0.f && !mesh.soft_depth->unlit_pigment &&
                                !mesh.soft_depth->optical_density && !mesh.soft_depth->view_glass &&
                                !mesh.soft_depth->water_droplet && !mesh.soft_depth->surface_splash &&
                                (!mesh.soft_depth->particle_surface ||
                                 (mesh.soft_depth->particle_surface->mode != ParticleSurfaceMode::leaf &&
                                  mesh.soft_depth->particle_surface->mode != ParticleSurfaceMode::leaf_palette &&
                                  mesh.soft_depth->particle_surface->mode != ParticleSurfaceMode::river_ripple &&
                                  mesh.soft_depth->particle_surface->mode != ParticleSurfaceMode::fire_smoke &&
                                  mesh.soft_depth->particle_surface->mode != ParticleSurfaceMode::water_spray &&
                                  mesh.soft_depth->particle_surface->mode != ParticleSurfaceMode::watering_damp &&
                                  mesh.soft_depth->particle_surface->mode != ParticleSurfaceMode::field_burst &&
                                  mesh.soft_depth->particle_surface->mode != ParticleSurfaceMode::mapped_field_burst &&
                                  mesh.soft_depth->particle_surface->mode != ParticleSurfaceMode::shovel_dust &&
                                  mesh.soft_depth->particle_surface->mode != ParticleSurfaceMode::shovel_clump &&
                                  mesh.soft_depth->particle_surface->mode != ParticleSurfaceMode::shovel_refill_contact &&
                                  mesh.soft_depth->particle_surface->mode != ParticleSurfaceMode::shovel_palette_clump))) ||
                               (mesh.soft_depth->unlit_pigment && mesh.soft_depth->optical_density) ||
                               (mesh.soft_depth->hdr_optical_density &&
                                (!mesh.soft_depth->optical_density || mesh.soft_depth->near_surface)) ||
                               (!std::isfinite(mesh.soft_depth->surface_cutoff) || mesh.soft_depth->surface_cutoff < 0.f ||
                                (mesh.soft_depth->surface_cutoff > 0.f &&
                                 (!mesh.soft_depth->near_surface || !mesh.soft_depth->optical_density))) ||
                               (mesh.soft_depth->normal_billboard_shadow &&
                                (!mesh.soft_depth->optical_density || mesh.soft_depth->near_surface ||
                                 mesh.soft_depth->hdr_optical_density ||
                                 !std::ranges::all_of(*mesh.soft_depth->normal_billboard_shadow,
                                                       [](float value) { return value >= 0.f && value <= 1.f; }))) ||
                               (mesh.soft_depth->fresnel_alpha_bias &&
                                (!(*mesh.soft_depth->fresnel_alpha_bias >= 0.f && *mesh.soft_depth->fresnel_alpha_bias <= 1.f) ||
                                 !mesh.soft_depth->unlit_pigment || mesh.soft_depth->fade_range != 0.f ||
                                 mesh.soft_depth->house_entrance || mesh.soft_depth->square_depth_fade)) ||
                               (mesh.soft_depth->square_depth_fade &&
                                (!mesh.soft_depth->unlit_pigment || mesh.soft_depth->fade_range <= 0.f ||
                                 mesh.soft_depth->house_entrance)) ||
                               (mesh.soft_depth->flame &&
                                (!mesh.soft_depth->unlit_pigment || mesh.soft_depth->fade_range <= 0.f ||
                                 mesh.soft_depth->house_entrance || mesh.soft_depth->square_depth_fade)) ||
                               (mesh.soft_depth->near_surface &&
                                (!(mesh.soft_depth->unlit_pigment || mesh.soft_depth->optical_density) ||
                                 mesh.soft_depth->fade_range <= 0.f || mesh.soft_depth->fade_start != 0.f ||
                                 mesh.soft_depth->house_entrance || mesh.soft_depth->square_depth_fade ||
                                 mesh.soft_depth->fresnel_alpha_bias || mesh.soft_depth->flame)) ||
                               (mesh.soft_depth->multiply_tint &&
                                (!mesh.soft_depth->unlit_pigment || mesh.joint_count || mesh.soft_depth->house_entrance ||
                                 mesh.soft_depth->fresnel_alpha_bias || mesh.soft_depth->square_depth_fade ||
                                 mesh.soft_depth->fade_start != 0.f || mesh.soft_depth->flame)) ||
                               (mesh.soft_depth->chimney_smoke &&
                                (mesh.soft_depth->fade_range <= 0.f || mesh.soft_depth->house_entrance ||
                                 mesh.soft_depth->flame || mesh.soft_depth->optical_density ||
                                 mesh.soft_depth->fresnel_alpha_bias)) ||
                               (mesh.soft_depth->furnishing_shutoff && !mesh.soft_depth->furnishing_flow) ||
                               (mesh.soft_depth->furnishing_flow &&
                                (mesh.joint_count || !valid_surface_basis(mesh) || mesh.soft_depth->house_entrance ||
                                 mesh.soft_depth->fade_range != 0.f || !mesh.soft_depth->unlit_pigment ||
                                 mesh.soft_depth->fresnel_alpha_bias || mesh.soft_depth->square_depth_fade)) ||
                               (mesh.soft_depth->furnishing_impact != FurnishingImpact::none &&
                                (mesh.joint_count || mesh.soft_depth->house_entrance || mesh.soft_depth->furnishing_flow ||
                                 mesh.soft_depth->fade_range != 0.f || !mesh.soft_depth->unlit_pigment ||
                                 mesh.soft_depth->near_surface || mesh.soft_depth->multiply_tint ||
                                 (mesh.soft_depth->furnishing_impact == FurnishingImpact::splash && !valid_surface_basis(mesh)))) ||
                               (mesh.soft_depth->furnishing_steam &&
                                (mesh.joint_count || mesh.soft_depth->fade_range <= 0.f || !mesh.soft_depth->unlit_pigment ||
                                 mesh.soft_depth->house_entrance || mesh.soft_depth->near_surface || mesh.soft_depth->multiply_tint ||
                                 mesh.soft_depth->furnishing_flow || mesh.soft_depth->furnishing_impact != FurnishingImpact::none)) ||
                               (mesh.soft_depth->reaction_wind &&
                                (mesh.joint_count || !mesh.soft_depth->optical_density || mesh.soft_depth->near_surface ||
                                 mesh.soft_depth->house_entrance || mesh.soft_depth->hdr_optical_density)) ||
                               (mesh.soft_depth->oops_star_depth_bias &&
                                (mesh.joint_count || !mesh.soft_depth->optical_density || mesh.soft_depth->near_surface ||
                                 mesh.soft_depth->house_entrance || mesh.soft_depth->reaction_wind ||
                                 !std::isfinite(*mesh.soft_depth->oops_star_depth_bias) ||
                                 *mesh.soft_depth->oops_star_depth_bias < 0.f)) ||
                               (mesh.soft_depth->love_glow &&
                                (mesh.joint_count || !mesh.soft_depth->optical_density || mesh.soft_depth->near_surface ||
                                 mesh.soft_depth->house_entrance || mesh.soft_depth->reaction_wind ||
                                 mesh.soft_depth->oops_star_depth_bias)) ||
                               (mesh.soft_depth->sleep_bubble_warp &&
                                (!mesh.soft_depth->optical_density || mesh.soft_depth->fade_range <= 0.f ||
                                 !std::isfinite(*mesh.soft_depth->sleep_bubble_warp) ||
                                 *mesh.soft_depth->sleep_bubble_warp < 0.f || *mesh.soft_depth->sleep_bubble_warp > 1.f)) ||
                               !std::isfinite(mesh.soft_depth->fade_start) || mesh.soft_depth->fade_start < 0.f ||
                               (mesh.soft_depth->fade_start != 0.f && !mesh.soft_depth->unlit_pigment) ||
                               !std::isfinite(mesh.soft_depth->alpha_reference) || mesh.soft_depth->alpha_reference < 0.f ||
                               mesh.soft_depth->alpha_reference > 1.f ||
                               (mesh.soft_depth->palette_terminal != -1.f &&
                                (!mesh.soft_depth->optical_density || !(mesh.soft_depth->palette_terminal >= 0.f &&
                                                                      mesh.soft_depth->palette_terminal <= 1.f)))))
            throw std::invalid_argument("invalid streamed soft depth material");
        if (mesh.soft_depth && mesh.soft_depth->house_entrance) {
            const auto& panel = *mesh.soft_depth->house_entrance;
            const auto unit = [](float x) { return x >= 0.f && x <= 1.f; };
            const auto unit_color = [&](const auto& color) { return std::ranges::all_of(color, unit); };
            if (mesh.joint_count || mesh.soft_depth->optical_density || mesh.soft_depth->unlit_pigment ||
                !std::ranges::all_of(panel.colors, unit_color) || !unit_color(panel.fill_color) ||
                !unit(panel.force_alpha) || !unit(panel.prepass_alpha) || !unit(panel.fill_ratio) ||
                !std::isfinite(panel.emission) || panel.emission < 0.f ||
                !std::ranges::all_of(mesh.texcoords, [&](const auto& uv) { return unit(uv[0]); }))
                throw std::invalid_argument("invalid streamed house entrance material");
        }
        std::optional<uint32_t> house_window;
        if (const auto& pane = mesh.house_window) {
            const auto unit = [](float value) { return value >= 0.f && value <= 1.f; };
            if (resident_materials || !mesh.texture || asset.textures[*mesh.texture].srgb ||
                asset.textures[*mesh.texture].bc5_signed || mesh.alpha_blend || mesh.alpha_cutoff || mesh.joint_count ||
                mesh.water != WaterSurface::none || mesh.grass || mesh.foliage || mesh.soft_depth ||
                emissive || surface_emission || resident_face || !finite(pane->emission_uv) || !finite(pane->controls) ||
                pane->controls[0] < 0.f || !unit(pane->controls[2]) ||
                (mesh.house_window_shape != UINT32_MAX && mesh.house_window_shape > UINT16_MAX) ||
                !std::ranges::all_of(pane->emission_colors, [&](const auto& row) { return std::ranges::all_of(row, unit); }))
                throw std::invalid_argument("invalid streamed house window material");
            const auto index = house_window_materials_.size() + house_window_materials.size();
            if (index + 1 >= properties_.limits.maxStorageBufferRange / sizeof(HouseWindowMaterial))
                throw std::length_error("too many house window materials");
            house_window = static_cast<uint32_t>(index);
            house_window_materials.push_back(*pane);
            house_window_materials.back().controls[3] = 0.f;
        }
        if (mesh.room_environment && (resident_materials || !mesh.texture || !asset.textures[*mesh.texture].srgb ||
                                     mesh.alpha_blend || mesh.alpha_cutoff || mesh.joint_count || mesh.grass ||
                                     mesh.foliage || mesh.water != WaterSurface::none || mesh.soft_depth ||
                                     emissive || surface_emission || resident_face || house_window))
            throw std::invalid_argument("invalid streamed room environment material");
        auto furnishing_water = mesh.furnishing_water;
        if (furnishing_water) {
            auto& water = *furnishing_water;
            const auto unit = [](float value) { return value >= 0.f && value <= 1.f; };
            if (resident_materials || !texture || mesh.water != WaterSurface::none || mesh.water_mask ||
                mesh.alpha_blend || mesh.alpha_cutoff || mesh.room_environment || mesh.emissive || mesh.surface_emission ||
                mesh.grass || mesh.foliage || mesh.resident_face || mesh.house_window || mesh.soft_depth ||
                !valid_surface_basis(mesh) || water.second_normal >= asset.textures.size() ||
                !asset.textures[water.second_normal].bc5_signed ||
                (water.fog_ramp && (*water.fog_ramp >= asset.textures.size() || !asset.textures[*water.fog_ramp].srgb)) ||
                !std::ranges::all_of(water.transmission, unit) || !std::ranges::all_of(water.fog_color, unit) ||
                !std::isfinite(water.fog_start) || !std::isfinite(water.fog_end) || water.fog_start >= water.fog_end ||
                !unit(water.fog_alpha) || !unit(water.fog_ramp_position))
                throw std::invalid_argument("invalid streamed furnishing water material");
            water.second_normal += first_texture;
            if (water.fog_ramp) *water.fog_ramp += first_texture;
            ++surface_map_count;
        }
        offsets.push_back({static_cast<int32_t>(vertices), indices, static_cast<uint32_t>(mesh.indices.size()),
                           texture, mesh.alpha_cutoff, mesh.joint_count, mesh.grass, foliage, mesh.water,
                           mesh.alpha_blend, batch, mesh.front_faces_only, emissive, mesh.rigid_wave, surface_emission,
                           resident_face, (options_.soft_depth || (mesh.soft_depth && mesh.soft_depth->house_entrance))
                                              ? mesh.soft_depth : std::nullopt, house_window, surface_emission_shape(mesh),
                           mesh.room_environment, mesh.water_mask, furnishing_water});
        if (mesh.furnishing_uv != FurnishingUvMotion::none && (!texture || mesh.alpha_blend ||
            mesh.alpha_cutoff.has_value() != mesh.furnishing_opacity.has_value() ||
            mesh.grass || mesh.foliage || mesh.park_surface || mesh.soft_depth || mesh.furnishing_water ||
            mesh.museum_water || mesh.water_mask || mesh.water != WaterSurface::none || mesh.surface_emission ||
            mesh.emissive || mesh.resident_face || mesh.house_window || mesh.room_environment))
            throw std::invalid_argument("invalid animated furnishing UV material");
        offsets.back().furnishing_uv = mesh.furnishing_uv;
        if (const auto opacity = mesh.furnishing_opacity) {
            if (mesh.furnishing_uv != FurnishingUvMotion::axis_aligned || !mesh.alpha_cutoff ||
                *opacity >= asset.textures.size() || asset.textures[*opacity].srgb ||
                asset.textures[*opacity].bc5_signed)
                throw std::invalid_argument("invalid animated furnishing opacity");
            offsets.back().furnishing_opacity = first_texture + *opacity;
        }
        auto bounds_for_mesh = *local_bounds(mesh.positions);
        if (mesh.field_grass) {
            const auto& pin = mesh.field_grass->pin;
            if (textured || mesh.joint_count || mesh.alpha_blend || mesh.water != WaterSurface::none ||
                mesh.water_mask || mesh.park_grass || mesh.park_surface || mesh.plant_wind ||
                mesh.soft_depth || mesh.emissive || mesh.surface_emission || mesh.room_environment ||
                pin.size() != mesh.positions.size() ||
                !std::ranges::all_of(pin, [](float value) { return value >= 0.f && value <= 1.f; }))
                throw std::invalid_argument("unsupported procedural field grass geometry");
            offsets.back().field_grass_height = std::max(std::abs(bounds_for_mesh.lo[1]), std::abs(bounds_for_mesh.hi[1]));
        }
        if (mesh.plant_wind) {
            const auto& [material, pivots] = *mesh.plant_wind;
            if (resident_materials || (!texture && !foliage) || mesh.joint_count || mesh.alpha_blend ||
                mesh.water != WaterSurface::none || mesh.water_mask || mesh.park_surface || mesh.grass ||
                mesh.park_grass || mesh.soft_depth || mesh.room_environment || mesh.house_window ||
                mesh.museum_water || mesh.furnishing_water || mesh.furnishing_gradient || mesh.resident_face ||
                mesh.surface_emission || mesh.emissive || pivots.size() != mesh.positions.size() ||
                !finite(std::array{material.speed, material.distance, material.rotate_x, material.rotate_z}) ||
                !std::ranges::all_of(pivots, finite<4>))
                throw std::invalid_argument("invalid streamed field plant wind material");
            offsets.back().plant_wind = material;
            // Rotating a uniformly placed vertex around its authored pivot stays within this sphere.
            for (uint32_t i : mesh.indices) {
                const auto& pivot = pivots[i];
                if (pivot[3] == 0.f) continue;
                const auto& position = mesh.positions[i];
                const float radius = std::hypot(position[0] - pivot[0], position[1] - pivot[1], position[2] - pivot[2]);
                rigid_bounds::extend_bounds(bounds_for_mesh, {pivot[0] - radius, pivot[1] - radius, pivot[2] - radius});
                rigid_bounds::extend_bounds(bounds_for_mesh, {pivot[0] + radius, pivot[1] + radius, pivot[2] + radius});
            }
        }
        if (mesh.underwater_particle_ceiling || mesh.underwater_ring) {
            if (!texture || !mesh.alpha_cutoff || *mesh.alpha_cutoff <= 0.f || mesh.alpha_blend ||
                mesh.water != WaterSurface::none || mesh.soft_depth || mesh.casts_directional_shadow ||
                (mesh.underwater_particle_ceiling && !std::isfinite(*mesh.underwater_particle_ceiling)) ||
                (mesh.underwater_ring && (mesh.underwater_particle_ceiling ||
                    mesh.underwater_ring->detail_texture >= asset.textures.size())))
                throw std::invalid_argument("invalid streamed underwater particle material");
            offsets.back().underwater_particle_ceiling = mesh.underwater_particle_ceiling;
            if (auto ring = mesh.underwater_ring) {
                ring->detail_texture += first_texture;
                offsets.back().underwater_ring = ring;
            }
        }
        if (auto foam = mesh.shoreline_foam) {
            const auto slot_valid = [&](std::optional<uint32_t> slot) { return !slot || *slot < asset.textures.size(); };
            if (resident_materials || !texture || !mesh.alpha_blend || mesh.joint_count ||
                mesh.emissive || mesh.surface_emission || mesh.resident_face || mesh.house_window ||
                mesh.room_environment || mesh.soft_depth || mesh.wisp || mesh.furnishing_water ||
                mesh.museum_water || mesh.park_grass || mesh.park_surface || mesh.furnishing_gradient ||
                !foam->indirection || !slot_valid(foam->indirection) || !slot_valid(foam->normal) ||
                !slot_valid(foam->origin) || (foam->wave && (!foam->normal || !foam->origin)) ||
                !foam->clip || !(foam->clip->frame_count > 0.f) || !std::isfinite(foam->clip->frame_count) ||
                !finite(foam->factors) || !finite(foam->translation_base) || !finite(foam->translation_scale) ||
                mesh.shoreline_foam_vertices.size() != mesh.positions.size() ||
                std::ranges::any_of(mesh.shoreline_foam_vertices, [](const auto& vertex) {
                    return !finite(vertex.indirection_uv_and_blend) || !finite(vertex.origin_uv_and_indirect_scale);
                }))
                throw std::invalid_argument("invalid streamed shoreline foam material");
            *foam->indirection += first_texture;
            if (foam->origin) *foam->origin += first_texture;
            if (foam->normal) *foam->normal += first_texture;
            offsets.back().shoreline_foam = std::move(foam);
            ++surface_map_count;
        }
        if (auto water = mesh.waterfall) {
            if (resident_materials || !texture || !valid_surface_basis(mesh) ||
                mesh.park_surface || mesh.surface_emission || mesh.soft_depth || mesh.furnishing_water ||
                mesh.room_environment || mesh.museum_water || mesh.shoreline_foam ||
                water->normal >= asset.textures.size() || water->specular >= asset.textures.size() ||
                !asset.textures[water->normal].bc5_signed || asset.textures[water->specular].bc5_signed ||
                !std::ranges::all_of(water->uv, finite<4>) || !finite(water->optics) || !finite(water->tone) ||
                !finite(water->deep_color) || !finite(water->edge_color) || !finite(water->foam_color))
                throw std::invalid_argument("invalid streamed waterfall material");
            water->normal += first_texture;
            water->specular += first_texture;
            offsets.back().waterfall = *water;
            ++waterfall_count;
        }
        if (auto bed = mesh.riverbed) {
            const auto valid_color = [&](uint32_t index) {
                return index < asset.textures.size() && !asset.textures[index].srgb && !asset.textures[index].bc5_signed;
            };
            if (resident_materials || !texture || !valid_surface_basis(mesh) || mesh.park_surface || mesh.waterfall ||
                mesh.water != WaterSurface::none || !asset.textures[*mesh.texture].srgb ||
                bed->normal >= asset.textures.size() || !asset.textures[bed->normal].bc5_signed ||
                !valid_color(bed->mix) || !valid_color(bed->bed) || !valid_color(bed->gray) ||
                !std::ranges::all_of(bed->gray_uv, finite<4>) || !std::ranges::all_of(bed->bed_uv, finite<4>) ||
                !finite(bed->tint) || !(bed->roughness > 0.f && bed->roughness <= 1.f))
                throw std::invalid_argument("invalid streamed riverbed material");
            bed->normal += first_texture;
            bed->mix += first_texture;
            bed->bed += first_texture;
            bed->gray += first_texture;
            offsets.back().riverbed = *bed;
            ++riverbed_count;
        }
        offsets.back().casts_directional_shadow = mesh.casts_directional_shadow;
        offsets.back().directional_shadow_only = mesh.directional_shadow_only;
        offsets.back().directional_shadow_fallback = mesh.directional_shadow_fallback;
        if (!valid_directional_shadow_mesh(mesh)) throw std::invalid_argument("invalid streamed directional shadow geometry");
        if (mesh.park_grass) {
            if (resident_materials || !valid_park_grass(mesh, asset.textures))
                throw std::invalid_argument("invalid streamed greenhouse grass material");
            auto grass = *mesh.park_grass;
            grass.normal += first_texture;
            grass.mix += first_texture;
            grass.gradation += first_texture;
            grass.edge_gradation += first_texture;
            offsets.back().park_grass = grass;
            ++park_grass_count;
        }
        if (mesh.museum_water) {
            auto water = *mesh.museum_water;
            const auto nonnegative = [](float value) { return std::isfinite(value) && value >= 0.f; };
            if (resident_materials || !texture || mesh.water != WaterSurface::none || mesh.water_mask ||
                mesh.alpha_blend || mesh.alpha_cutoff || mesh.room_environment || mesh.emissive || mesh.surface_emission ||
                mesh.grass || mesh.foliage || mesh.resident_face || mesh.house_window || mesh.soft_depth ||
                mesh.furnishing_water || mesh.furnishing_gradient || mesh.park_surface || mesh.seabed || mesh.wisp || mesh.joint_count ||
                !mesh.front_faces_only || !valid_surface_basis(mesh) || water.second_normal == *mesh.texture ||
                water.second_normal >= asset.textures.size() || asset.textures[*mesh.texture].clamp ||
                asset.textures[water.second_normal].clamp ||
                !asset.textures[water.second_normal].bc5_signed || !finite(water.uv0) || !finite(water.uv1) ||
                !finite(water.color0) || !finite(water.color1) ||
                !nonnegative(water.refraction) || !nonnegative(water.normal_base_gain) ||
                !nonnegative(water.normal_second_gain) || !std::isfinite(water.fog_start) ||
                !std::isfinite(water.fog_end) || water.fog_start >= water.fog_end ||
                !(water.fog_alpha >= 0.f && water.fog_alpha <= 1.f) ||
                !(water.roughness >= 0.f && water.roughness <= 1.f) ||
                !nonnegative(water.fresnel_power) || !nonnegative(water.fresnel_scale) ||
                !nonnegative(water.specular_lod) || !nonnegative(water.coverage_multiplier))
                throw std::invalid_argument("invalid streamed museum water material");
            water.second_normal += first_texture;
            offsets.back().museum_water = water;
            ++museum_water_count;
        }
        if (mesh.seabed && (!texture || !mesh.alpha_cutoff || mesh.joint_count || mesh.alpha_blend))
            throw std::invalid_argument("invalid streamed seabed material");
        if (const auto& soft_depth = mesh.soft_depth; soft_depth && soft_depth->view_glass) {
            const auto& glass = *soft_depth->view_glass;
            if (!texture || !mesh.alpha_blend || mesh.alpha_cutoff || !valid_surface_basis(mesh) ||
                glass.normal >= asset.textures.size() || !asset.textures[glass.normal].bc5_signed ||
                !std::isfinite(glass.exponent) || glass.exponent < 0.f || !std::isfinite(glass.gain) ||
                !(glass.alpha_scale >= 0.f && glass.alpha_scale <= 1.f))
                throw std::invalid_argument("invalid streamed view-dependent glass material");
            if (options_.soft_depth) offsets.back().soft_depth->view_glass->normal += first_texture;
        }
        if (const auto& gradient = mesh.furnishing_gradient) {
            const std::array parameters{gradient->indirect_scale[0], gradient->indirect_scale[1],
                gradient->row, gradient->mix_blue_scale, gradient->emission_u_scale, gradient->emission_exponent,
                gradient->diffuse_probe_gain, gradient->emission_intensity};
            if (resident_materials || !mesh.texture || mesh.alpha_cutoff || mesh.alpha_blend || mesh.foliage ||
                mesh.grass || mesh.water != WaterSurface::none || mesh.water_mask || mesh.seabed || mesh.room_environment ||
                mesh.emissive || mesh.surface_emission || mesh.resident_face || mesh.house_window || mesh.soft_depth ||
                mesh.furnishing_water || mesh.wisp || mesh.park_surface || !valid_surface_basis(mesh) ||
                gradient->normal >= asset.textures.size() || !asset.textures[gradient->normal].bc5_signed ||
                gradient->mix >= asset.textures.size() || asset.textures[gradient->mix].bc5_signed ||
                asset.textures[gradient->mix].srgb || !asset.textures[*mesh.texture].srgb ||
                !asset.textures[*mesh.texture].clamp || !finite(parameters) ||
                gradient->row < 0.f || gradient->row > 1.f || gradient->emission_exponent < 0.f ||
                gradient->emission_intensity < 0.f)
                throw std::invalid_argument("invalid streamed furnishing gradient");
            const auto material = furnishing_gradient_materials_.size() + furnishing_gradient_materials.size();
            if (surface_frame_slots + material >= properties_.limits.maxStorageBufferRange / sizeof(FurnishingGradientConstants))
                throw std::length_error("too many furnishing gradient materials");
            offsets.back().furnishing_gradient = FurnishingGradientBinding{
                gradient->mix + first_texture, gradient->normal + first_texture, static_cast<uint32_t>(material)};
            furnishing_gradient_materials.push_back({gradient->indirect_scale, gradient->row,
                gradient->mix_blue_scale, gradient->emission_u_scale, gradient->emission_exponent,
                gradient->diffuse_probe_gain, gradient->emission_intensity});
            ++surface_map_count;
        }
        offsets.back().seabed = mesh.seabed;
        if (mesh.seabed_mask) {
            if (!mesh.seabed || *mesh.seabed_mask >= asset.textures.size())
                throw std::invalid_argument("invalid streamed seabed mask");
            offsets.back().seabed_mask = *mesh.seabed_mask + first_texture;
        }
        if (options_.park_surfaces && mesh.park_surface && !resident_materials && texture && !mesh.alpha_blend &&
            !mesh.grass && !mesh.foliage && mesh.water == WaterSurface::none &&
            !mesh.water_mask && !mesh.soft_depth && !mesh.seabed && !mesh.wisp && !mesh.room_environment &&
            (!mesh.surface_emission || (!mesh.surface_emission->edge && mesh.surface_emission->intensity == 0.f) ||
             (mesh.park_surface->indexed_emission && offsets.back().surface_emission)) &&
            !mesh.house_window && !mesh.resident_face && !mesh.emissive &&
            !mesh.furnishing_water && valid_surface_basis(mesh)) {
            const auto& surface = *mesh.park_surface;
            const auto& textures = asset.textures;
            const bool masked_wearable = surface.equipment && surface.equipment->profile == ParkEquipmentProfile::masked_wearable;
            const bool masked_hair = surface.equipment && surface.equipment->profile == ParkEquipmentProfile::masked_hair;
            const bool wearable = masked_wearable || masked_hair ||
                (surface.equipment && surface.equipment->profile == ParkEquipmentProfile::opaque_wearable);
            // The ordinary fallback uses a zero cutoff to cull back faces on opaque museum meshes.
            const bool room_front_only = surface.indoor_environment_intensity && mesh.front_faces_only && mesh.alpha_cutoff == 0.f;
            const auto& skylight = surface.indoor_skylight;
            const bool valid_skylight = !skylight || (surface.indoor_roughness_scale && !mesh.joint_count &&
                skylight->texture < textures.size() && textures[skylight->texture].srgb &&
                !textures[skylight->texture].repeat_v && !textures[skylight->texture].clamp_v && finite(skylight->uv));
            const bool valid_opacity = masked_hair ?
                mesh.alpha_cutoff == .5f && mesh.front_faces_only && !surface.opacity &&
                    mesh.vertex_coverage.size() == mesh.positions.size() : masked_wearable ?
                mesh.alpha_cutoff == .5f && !mesh.front_faces_only && mesh.vertex_coverage.empty() &&
                    surface.opacity && *surface.opacity < textures.size() && !textures[*surface.opacity].srgb &&
                    !textures[*surface.opacity].bc5_signed : (!mesh.alpha_cutoff || room_front_only) && !surface.opacity;
            const bool valid_equipment = !surface.equipment || ((wearable || surface.equipment->profile == ParkEquipmentProfile::opaque_tool) &&
                !surface.indoor_roughness_scale && !surface.grazing_diffuse &&
                !surface.probe_roughness_floor && (!wearable ||
                    std::ranges::all_of(std::array{surface.equipment->edge_width, surface.equipment->edge_coordinate_brightness,
                        surface.equipment->edge_specular_width, surface.equipment->edge_specular_intensity},
                        [](float value) { return std::isfinite(value) && value >= 0.f; })));
            if (valid_equipment && valid_opacity && valid_skylight && surface.albedo < textures.size() &&
                surface.normal < textures.size() && surface.mix < textures.size() &&
                textures[surface.albedo].srgb && !textures[surface.albedo].bc5_signed && textures[surface.normal].bc5_signed &&
                (!surface.indoor_light_mask || textures[surface.mix].bc7) &&
                !textures[surface.mix].srgb && !textures[surface.mix].bc5_signed && (surface.roughness_channel == (wearable ? 3u : 2u) ||
                 (!wearable && surface.roughness_channel == 3 && textures[surface.mix].bc7 && !surface.indoor_roughness_scale)) &&
                // Hair albedo is the gray map tinted by the live dye on the CPU, not original blocks.
                (!wearable || ((textures[surface.albedo].bc7 || masked_hair) && textures[surface.mix].bc7)) &&
                surface.dielectric_f0 >= 0.f && surface.dielectric_f0 <= 1.f &&
                (!surface.indoor_environment_intensity || (surface.indoor_roughness_scale &&
                    std::isfinite(*surface.indoor_environment_intensity))) &&
                (!surface.indoor_roughness_scale || (!surface.grazing_diffuse && !surface.probe_roughness_floor &&
                    *surface.indoor_roughness_scale >= 0.f && *surface.indoor_roughness_scale <= 1.f)) &&
                (!surface.probe_roughness_floor || (!surface.grazing_diffuse && *surface.probe_roughness_floor >= 0.f &&
                                                    *surface.probe_roughness_floor <= 1.f))) {
                if (const auto profile = grazing_profile(surface.grazing_diffuse)) {
                    offsets.back().park_surface = ParkSurfaceBinding{surface.albedo + first_texture,
                        surface.normal + first_texture, surface.mix + first_texture, surface.dielectric_f0, *profile,
                        surface.probe_roughness_floor.value_or(-1.f), {}, surface.indoor_roughness_scale,
                        surface.indoor_probe_required, surface.equipment,
                        surface.opacity ? std::optional{*surface.opacity + first_texture} : std::nullopt,
                        surface.indoor_environment_intensity,
                        skylight ? std::optional{ParkSurfaceMaterial::IndoorSkylight{skylight->texture + first_texture, skylight->uv}}
                                 : std::nullopt, surface.indoor_light_mask};
                    offsets.back().park_surface->alpha_roughness = !wearable && surface.roughness_channel == 3;
                    if (surface.emission) {
                        if (*surface.emission >= asset.textures.size() || wearable || surface.indoor_roughness_scale ||
                            !std::isfinite(surface.emission_intensity) || surface.emission_intensity < 0.f)
                            throw std::invalid_argument("invalid Park surface emission");
                        offsets.back().park_surface->emission = *surface.emission + first_texture;
                        offsets.back().park_surface->emission_intensity = surface.emission_intensity;
                        if (surface.indexed_emission) {
                            const auto& binding = offsets.back().surface_emission;
                            if (!binding || binding->opacity || binding->texture != *surface.emission + first_texture)
                                throw std::invalid_argument("invalid indexed Park surface emission");
                            offsets.back().park_surface->indexed_emission = true;
                        }
                    }
                    if (const auto& tint = surface.tint) {
                        const bool mask_valid = tint->mask ? *tint->mask < asset.textures.size() &&
                            asset.textures[*tint->mask].bc4 && !asset.textures[*tint->mask].srgb :
                            mesh.vertex_colors.size() == mesh.positions.size();
                        if (!mask_valid || wearable || surface.emission || surface.indoor_roughness_scale ||
                            !std::ranges::all_of(tint->fixed, [](float value) { return value >= 0.f && value <= 1.f; }))
                            throw std::invalid_argument("invalid Park surface tint");
                        offsets.back().park_surface->tint = ParkSurfaceMaterial::Tint{
                            tint->mask ? std::optional{*tint->mask + first_texture} : std::nullopt, tint->fixed, tint->live_c13};
                    }
                    ++surface_map_count;
                }
            }
        }
        if (auto& depth = offsets.back().soft_depth; depth && depth->wisp_flame) {
            auto& flame = *depth->wisp_flame;
            const auto mask = [&](uint32_t slot, bool clamp) {
                return slot < asset.textures.size() && !asset.textures[slot].srgb && !asset.textures[slot].bc5_signed &&
                       asset.textures[slot].clamp == clamp && !asset.textures[slot].repeat_v;
            };
            if (!texture || mesh.joint_count || !mesh.alpha_blend || mesh.wisp || furnishing_water ||
                resident_face || surface_emission || emissive || house_window ||
                !mask(flame.pattern, false) || !mask(flame.gradation, true))
                throw std::invalid_argument("invalid streamed Wisp flame material");
            flame.pattern += first_texture;
            flame.gradation += first_texture;
            ++surface_map_count;
        }
        if (mesh.soft_depth && mesh.soft_depth->particle_surface && !options_.soft_depth)
            throw std::invalid_argument("mapped particles require soft depth");
        if (auto& depth = offsets.back().soft_depth; depth && depth->particle_surface) {
            auto& surface = *depth->particle_surface;
            const auto& textures = asset.textures;
            const auto color = [&](uint32_t slot, bool srgb, bool either_encoding = false) {
                return slot < textures.size() && (either_encoding || textures[slot].srgb == srgb) &&
                       !textures[slot].bc5_signed;
            };
            const bool layered = surface.mode == ParticleSurfaceMode::layer_mix;
            const bool leaf = surface.mode == ParticleSurfaceMode::leaf || surface.mode == ParticleSurfaceMode::leaf_palette;
            const bool paletted = surface.mode == ParticleSurfaceMode::leaf_palette ||
                                  surface.mode == ParticleSurfaceMode::shovel_palette_clump;
            const bool clump = surface.mode == ParticleSurfaceMode::shovel_clump ||
                               surface.mode == ParticleSurfaceMode::shovel_palette_clump;
            const bool mapped_burst = surface.mode == ParticleSurfaceMode::mapped_field_burst;
            const bool ripple = surface.mode == ParticleSurfaceMode::river_ripple;
            const bool swim_sheet = surface.mode == ParticleSurfaceMode::swimming_sheet;
            const bool swim_foam = surface.mode == ParticleSurfaceMode::swimming_foam;
            const bool ignition = surface.mode == ParticleSurfaceMode::fire_ignition;
            const bool signed_normal = surface.secondary_texture < textures.size() &&
                textures[surface.secondary_texture].bc5_signed && !textures[surface.secondary_texture].srgb;
            if (!mesh.texture || mesh.joint_count || !mesh.alpha_blend || mesh.wisp || furnishing_water ||
                resident_face || surface_emission || emissive || house_window || depth->house_entrance ||
                depth->wisp_flame || depth->multiply_tint || depth->furnishing_flow ||
                depth->furnishing_impact != FurnishingImpact::none ||
                (!layered && !leaf && !clump && !mapped_burst && !ripple && !swim_sheet && !swim_foam && !ignition &&
                 surface.mode != ParticleSurfaceMode::warped_mask &&
                 surface.mode != ParticleSurfaceMode::fire_smoke &&
                 surface.mode != ParticleSurfaceMode::water_spray &&
                 surface.mode != ParticleSurfaceMode::watering_damp &&
                 surface.mode != ParticleSurfaceMode::field_burst &&
                 surface.mode != ParticleSurfaceMode::shovel_stamp &&
                 surface.mode != ParticleSurfaceMode::shovel_dust &&
                 surface.mode != ParticleSurfaceMode::shovel_refill_contact &&
                 surface.mode != ParticleSurfaceMode::optical_sprite) ||
                !color(*mesh.texture, layered || (leaf && !paletted) || ignition, ripple) ||
                !((leaf || clump || mapped_burst || swim_sheet || ignition) ? signed_normal :
                    color(surface.secondary_texture, layered, ripple)) ||
                (layered || paletted || swim_sheet || ignition) != surface.mask_texture.has_value() ||
                (surface.mask_texture && !color(*surface.mask_texture, paletted || ignition)))
                throw std::invalid_argument("invalid mapped particle material");
            surface.secondary_texture += first_texture;
            if (surface.mask_texture) *surface.mask_texture += first_texture;
            ++surface_map_count;
        }
        if (mesh.wisp) {
            auto wisp = *mesh.wisp;
            const auto unit = [](float value) { return value >= 0.f && value <= 1.f; };
            if (resident_materials || !texture || mesh.joint_count || mesh.alpha_cutoff || mesh.soft_depth ||
                mesh.grass || foliage || emissive || surface_emission || resident_face || house_window ||
                !valid_surface_basis(mesh) || wisp.normal >= asset.textures.size() ||
                !asset.textures[wisp.normal].bc5_signed || mesh.alpha_blend == wisp.occlusion.has_value() ||
                (wisp.occlusion && (*wisp.occlusion >= asset.textures.size() || asset.textures[*wisp.occlusion].srgb ||
                                    asset.textures[*wisp.occlusion].bc5_signed)) ||
                !std::ranges::all_of(wisp.emission, unit) || !std::ranges::all_of(wisp.subtract, unit) ||
                !(wisp.rim_power > 0.f && wisp.rim_power <= 8.f && wisp.intensity >= 0.f && wisp.intensity <= 8.f))
                throw std::invalid_argument("invalid streamed Wisp material");
            wisp.normal += first_texture;
            if (wisp.occlusion) *wisp.occlusion += first_texture;
            offsets.back().wisp = wisp;
            ++surface_map_count;
        }
        offsets.back().animated_texture_shape = mesh.animated_texture_shape;
        vertices += static_cast<uint32_t>(mesh.positions.size());
        indices += static_cast<uint32_t>(mesh.indices.size());
        bounds.push_back(bounds_for_mesh);
        if (options_.frustum_culling) skin_bounds.push_back(joint_rest_bounds(mesh));
    }
    VkDeviceSize texture_bytes = 0;
    uint64_t reused_textures = 0;
    VkDeviceSize immediate_texture_bytes = 0, adopted_texture_bytes = 0;
    std::map<StreamedTextureKey, uint32_t> new_textures;
    std::vector<uint32_t> image_sources;
    image_sources.reserve(digests.size());
    for (size_t i = 0; i < asset.textures.size(); ++i) {
        const auto& texture = asset.textures[i];
        validate_streamed_asset_texture(texture);
        const auto bytes = texture_storage_bytes(texture);
        if (!digests.empty()) {
            const auto key = streamed_texture_key(texture, digests[i]);
            const auto cached = streamed_texture_images_.find(key);
            const auto slot = first_texture + static_cast<uint32_t>(i);
            const auto source = cached != streamed_texture_images_.end() ? cached->second :
                                new_textures.try_emplace(key, slot).first->second;
            image_sources.push_back(source);
            if (source != slot) {
                ++reused_textures;
                continue;
            }
            if (const auto staged = staged_texture_images_.find(key); staged != staged_texture_images_.end()) {
                texture_bytes = texture_offset(texture_bytes, texture) + bytes;
                adopted_texture_bytes += staged->second.bytes;
                continue;
            }
        }
        immediate_texture_bytes = texture_offset(immediate_texture_bytes, texture) + bytes;
        texture_bytes = texture_offset(texture_bytes, texture) + bytes;
    }
    const bool surface_basis = surface_map_count || museum_water_count || waterfall_count || riverbed_count || park_grass_count || std::ranges::any_of(asset.meshes, [](const auto& mesh) {
        return mesh.plant_wind || (mesh.soft_depth && (mesh.soft_depth->view_glass || mesh.soft_depth->furnishing_flow ||
                                   mesh.soft_depth->furnishing_impact == FurnishingImpact::splash));
    });
    auto geometry_layout = streamed_geometry_layout(vertices, indices, skinned, surface_basis);
    const auto staged_geometry = staged_geometry_.find(geometry_ticket);
    VkDeviceSize adopted_geometry_bytes = 0;
    if (geometry_ticket) {
        if (staged_geometry == staged_geometry_.end() || !staged_geometry->second.ready() ||
            !std::ranges::equal(asset.meshes, staged_geometry->second.sources, {}, geometry_source))
            throw std::invalid_argument("streamed geometry ticket is incomplete or refers to a different asset");
        const auto& prepared = staged_geometry->second.layout;
        if (prepared.surface_offset != geometry_layout.surface_offset || prepared.index_offset < geometry_layout.index_offset)
            throw std::invalid_argument("staged geometry layout does not match the streamed asset");
        geometry_layout = prepared;
        adopted_geometry_bytes = prepared.size;
    }
    const auto geometry_bytes = geometry_layout.size;
    if (texture_bytes + geometry_bytes > max_streamed_asset_bytes ||
        live_asset_bytes_ + texture_bytes + geometry_bytes + staged_texture_bytes() + staged_geometry_bytes_ -
            adopted_texture_bytes - adopted_geometry_bytes >
            max_streamed_cache_bytes)
        throw std::length_error("streamed asset exceeds the graphics cache budget");

    const AssetMaterialLayouts layouts{
        .palette = skinned || !surface_emission_materials.empty() || !resident_face_materials.empty(),
        .surface_emission = !surface_emission_materials.empty(),
        .furnishing_gradient = !furnishing_gradient_materials.empty(),
        .resident_face = !resident_face_materials.empty(),
        .house_window = !house_window_materials.empty(),
        .surface_maps = surface_map_count != 0,
        .park_grass = park_grass_count != 0,
        .museum_water = museum_water_count != 0,
        .waterfall = waterfall_count != 0,
        .riverbed = riverbed_count != 0,
    };
    if (mode == AssetRegistrationMode::ready_only && !asset_materials_ready(offsets, layouts, false))
        return std::nullopt;

    // The graphics thread owns Vulkan queue submissions. The worker supplies only decoded CPU data.
    wait_for_submission();
    if (mode != AssetRegistrationMode::ready_only) asset_materials_ready(offsets, layouts, true);
    if (mode == AssetRegistrationMode::prepare_pipelines) return std::nullopt;

    auto& geometry = geometry_batches_.emplace_back(
        GeometryBatch{{}, geometry_layout.uv_offset, geometry_layout.skin_offset,
                      geometry_layout.surface_offset, geometry_layout.index_offset});
    if (geometry_ticket) {
        geometry.buffer = staged_geometry->second.buffer;
        staged_geometry_bytes_ -= adopted_geometry_bytes;
        staged_geometry_.erase(staged_geometry);
    } else {
        create_buffer(geometry.buffer, geometry_bytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
        void* mapped = nullptr;
        check(vkMapMemory(device_, geometry.buffer.memory, 0, geometry_bytes, 0, &mapped), "vkMapMemory (streamed asset)");
        auto* data = static_cast<std::byte*>(mapped);
        for (size_t i = 0; i < asset.meshes.size(); ++i) {
            const auto& mesh = asset.meshes[i];
            const auto& offset = offsets[i];
            upload_streamed_vertices(data, geometry_layout, mesh, offset.first_vertex, 0, mesh.positions.size(),
                                     needs_streamed_basis(mesh, offset.park_surface.has_value()));
            std::memcpy(data + geometry.index_offset + VkDeviceSize(offset.first_index) * sizeof(uint32_t),
                        mesh.indices.data(), mesh.indices.size() * sizeof(uint32_t));
        }
        vkUnmapMemory(device_, geometry.buffer.memory);
    }

    if (!asset.textures.empty()) {
        if (immediate_texture_bytes)
            check(vkResetCommandPool(device_, command_pool_, 0), "vkResetCommandPool (streamed asset)");
        upload_textures(asset.textures, immediate_texture_bytes, image_sources, digests);
        append_texture_descriptors(asset.textures);
    }
    if (asset.ocean_normal_maps && !ocean_normal_maps_ready_) {
        for (uint32_t layer = 0; layer < asset.ocean_normal_maps->size(); ++layer) {
            const auto index = (*asset.ocean_normal_maps)[layer];
            write_texture_descriptor(furnishing_set_, 4 + layer, first_texture + index, sampler_for(asset.textures[index]));
        }
        ocean_normal_maps_ready_ = true;
    }
    if (asset.ocean_stock_water && !ocean_stock_water_) ocean_stock_water_ = asset.ocean_stock_water;
    if (asset.ocean_base_wave && !ocean_base_wave_) {
        const auto& base = *asset.ocean_base_wave;
        for (uint32_t layer = 0; layer < base.textures.size(); ++layer) {
            const auto index = base.textures[layer];
            write_texture_descriptor(furnishing_set_, 6 + layer, first_texture + index, sampler_for(asset.textures[index]));
        }
        ocean_base_wave_ = base;
    }
    if (surface_map_count) append_surface_maps(offsets, asset.textures, first_texture, surface_map_count);
    if (park_grass_count) append_park_grass_materials(offsets, asset.textures, first_texture, park_grass_count);
    if (museum_water_count) append_museum_water_materials(offsets, asset.textures, first_texture, museum_water_count);
    if (waterfall_count) append_waterfall_materials(offsets, asset.textures, first_texture, waterfall_count);
    if (riverbed_count && riverbed_layout_) append_riverbed_materials(offsets, riverbed_count);
    park_surface_grazing_.insert(park_surface_grazing_.end(), park_grazing.begin(), park_grazing.end());
    has_park_surfaces_ |= std::ranges::any_of(offsets, [](const auto& mesh) {
        return mesh.park_surface && !mesh.park_surface->indoor_roughness_scale;
    });
    has_park_emission_ |= std::ranges::any_of(offsets, [](const auto& mesh) {
        return mesh.park_surface && mesh.park_surface->emission && !mesh.park_surface->indexed_emission;
    });
    has_park_indexed_emission_ |= std::ranges::any_of(offsets, [](const auto& mesh) {
        return mesh.park_surface && mesh.park_surface->indexed_emission;
    });
    has_park_tint_ |= std::ranges::any_of(offsets, [](const auto& mesh) {
        return mesh.park_surface && mesh.park_surface->tint && mesh.park_surface->tint->mask;
    });
    has_park_vertex_tint_ |= std::ranges::any_of(offsets, [](const auto& mesh) {
        return mesh.park_surface && mesh.park_surface->tint && !mesh.park_surface->tint->mask;
    });
    for (const auto& mesh : offsets)
        if (mesh.park_surface && mesh.park_surface->wearable())
            park_wearables_[mesh.park_surface->masked_hair() ? 2 : mesh.park_surface->opacity.has_value()]
                .used[mesh.joint_count != 0] = true;
    if (!surface_emission_materials.empty()) {
        upload_surface_emission(surface_emission_materials);
        surface_emission_materials_.insert(surface_emission_materials_.end(),
                                           surface_emission_materials.begin(), surface_emission_materials.end());
    }
    if (!furnishing_gradient_materials.empty()) upload_furnishing_gradients(furnishing_gradient_materials);
    if (!resident_face_materials.empty()) upload_resident_faces(resident_face_materials);
    if (!house_window_materials.empty()) {
        upload_house_windows(house_window_materials);
        house_window_materials_.insert(house_window_materials_.end(), house_window_materials.begin(),
                                       house_window_materials.end());
    }
    has_alpha_blend_ |= std::ranges::any_of(offsets, &MeshOffsets::alpha_blend);
    bounds_.resize(offsets_.size());
    bounds_.insert(bounds_.end(), bounds.begin(), bounds.end());
    skin_bounds_.insert(skin_bounds_.end(), std::make_move_iterator(skin_bounds.begin()),
                        std::make_move_iterator(skin_bounds.end()));
    offsets_.insert(offsets_.end(), offsets.begin(), offsets.end());
    live_asset_bytes_ += texture_bytes + geometry_bytes;
    reused_live_textures_ += reused_textures;
    streamed_texture_images_.merge(new_textures);
    return first_mesh;
}

uint32_t OffscreenRenderer::Impl::register_terrain(std::span<Mesh> geometry,
                                                   std::span<const uint32_t> placeholders) {
    if (geometry.empty() || geometry.size() != placeholders.size())
        throw std::invalid_argument("streamed terrain and material counts differ");
    Scene asset;
    asset.meshes.reserve(geometry.size());
    for (size_t i = 0; i < geometry.size(); ++i) {
        const auto& material = offsets_.at(placeholders[i]);
        auto& mesh = asset.meshes.emplace_back(std::move(geometry[i]));
        if (material.geometry_batch || material.joint_count || material.foliage || material.alpha_blend)
            throw std::invalid_argument("invalid streamed terrain material slot");
        mesh.texture = material.texture;
        mesh.alpha_cutoff = material.alpha_cutoff;
        mesh.grass = material.grass;
        mesh.water = material.water;
    }
    return register_asset(asset, true).value();
}

void OffscreenRenderer::Impl::append_texture_descriptors(std::span<const Texture> textures) {
    const auto first_texture = static_cast<uint32_t>(texture_sets_.size());
    const auto count = static_cast<uint32_t>(textures.size());
    const VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, count};
    VkDescriptorPoolCreateInfo pool{};
    pool.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pool.maxSets = count;
    pool.poolSizeCount = 1;
    pool.pPoolSizes = &size;
    auto& descriptor_pool = asset_descriptor_pools_.emplace_back();
    check(vkCreateDescriptorPool(device_, &pool, nullptr, &descriptor_pool), "vkCreateDescriptorPool (streamed asset)");
    const std::vector layouts(count, texture_layout_);
    texture_sets_.resize(texture_sets_.size() + count);
    VkDescriptorSetAllocateInfo allocation{};
    allocation.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocation.descriptorPool = descriptor_pool;
    allocation.descriptorSetCount = count;
    allocation.pSetLayouts = layouts.data();
    check(vkAllocateDescriptorSets(device_, &allocation, texture_sets_.data() + first_texture),
          "vkAllocateDescriptorSets (streamed asset)");
    for (uint32_t i = 0; i < count; ++i)
        write_texture_descriptor(texture_sets_[first_texture + i], 0, first_texture + i, sampler_for(textures[i]));
    edge_atlases_.resize(texture_sets_.size(), false);
}

const Buffer& OffscreenRenderer::Impl::wearable_edge_uniform(const ParkEquipmentMaterial& material) {
    return park_vec4_uniform({material.edge_width, material.edge_coordinate_brightness,
                              material.edge_specular_width, material.edge_specular_intensity});
}

const Buffer& OffscreenRenderer::Impl::park_vec4_uniform(const std::array<float, 4>& edge) {
    const auto found = std::ranges::find(wearable_edge_uniforms_, edge,
                                         &std::pair<std::array<float, 4>, Buffer>::first);
    if (found != wearable_edge_uniforms_.end()) return found->second;
    auto& allocation = wearable_edge_uniforms_.emplace_back(edge, Buffer{});
    try {
        create_buffer(allocation.second, sizeof(edge), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
        void* data{};
        check(vkMapMemory(device_, allocation.second.memory, 0, sizeof(edge), 0, &data), "map Park wearable edge uniform");
        std::memcpy(data, edge.data(), sizeof(edge));
        vkUnmapMemory(device_, allocation.second.memory);
    } catch (...) {
        destroy_buffer(allocation.second);
        wearable_edge_uniforms_.pop_back();
        throw;
    }
    return allocation.second;
}

void OffscreenRenderer::Impl::append_surface_maps(std::span<MeshOffsets> meshes, std::span<const Texture> textures,
                                                 uint32_t first_texture, uint32_t count) {
    const auto wearable_count = static_cast<uint32_t>(std::ranges::count_if(meshes, [](const auto& mesh) {
        return mesh.park_surface && mesh.park_surface->wearable();
    }));
    const auto use_shadow_opacity = [this](const auto& mesh) {
        return options_.shadows && mesh.alpha_cutoff && casts_shadow(mesh) && mesh.park_surface &&
               mesh.park_surface->opacity;
    };
    const auto shadow_opacity_count = static_cast<uint32_t>(std::ranges::count_if(meshes, use_shadow_opacity));
    const auto emissive_count = static_cast<uint32_t>(std::ranges::count_if(meshes, [](const auto& mesh) {
        return mesh.park_surface && mesh.park_surface->emission;
    }));
    const auto tint_count = static_cast<uint32_t>(std::ranges::count_if(meshes, [](const auto& mesh) {
        return mesh.park_surface && mesh.park_surface->tint;
    }));
    if ((wearable_count || tint_count) && !park_wearable_map_layout_) {
        const std::array bindings{
            VkDescriptorSetLayoutBinding{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT},
            VkDescriptorSetLayoutBinding{1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT},
            VkDescriptorSetLayoutBinding{2, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT},
            VkDescriptorSetLayoutBinding{3, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT},
        };
        const VkDescriptorSetLayoutCreateInfo layout{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
            nullptr, 0, static_cast<uint32_t>(bindings.size()), bindings.data()};
        check(vkCreateDescriptorSetLayout(device_, &layout, nullptr, &park_wearable_map_layout_),
              "create Park wearable material layout");
    }
    const std::array sizes{VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                               count * 2 + wearable_count + shadow_opacity_count + emissive_count +
                                               tint_count},
                           VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, wearable_count + tint_count}};
    VkDescriptorPoolCreateInfo pool{};
    pool.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pool.maxSets = count + shadow_opacity_count;
    pool.poolSizeCount = wearable_count || tint_count ? 2 : 1;
    pool.pPoolSizes = sizes.data();
    auto& descriptor_pool = asset_descriptor_pools_.emplace_back();
    check(vkCreateDescriptorPool(device_, &pool, nullptr, &descriptor_pool), "vkCreateDescriptorPool (mapped surface textures)");

    const std::vector layouts(count - wearable_count - emissive_count - tint_count, surface_map_layout_);
    std::vector<VkDescriptorSet> sets(layouts.size());
    VkDescriptorSetAllocateInfo allocation{};
    allocation.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocation.descriptorPool = descriptor_pool;
    allocation.descriptorSetCount = static_cast<uint32_t>(layouts.size());
    allocation.pSetLayouts = layouts.data();
    if (!sets.empty())
        check(vkAllocateDescriptorSets(device_, &allocation, sets.data()), "vkAllocateDescriptorSets (mapped surface textures)");
    uint32_t index = 0;
    for (auto& mesh : meshes) {
        if (auto& surface = mesh.park_surface; surface && surface->wearable()) {
            allocation.descriptorSetCount = 1;
            allocation.pSetLayouts = &park_wearable_map_layout_;
            check(vkAllocateDescriptorSets(device_, &allocation, &surface->maps), "allocate Park wearable material set");
            write_texture_descriptor(surface->maps, 0, surface->normal, sampler_for(textures[surface->normal - first_texture]));
            write_texture_descriptor(surface->maps, 1, surface->mix, sampler_for(textures[surface->mix - first_texture]));
            if (surface->opacity) {
                const auto id = *surface->opacity;
                write_texture_descriptor(surface->maps, 3, id, wearable_opacity_sampler_);
                if (use_shadow_opacity(mesh)) {
                    allocation.pSetLayouts = &texture_layout_;
                    check(vkAllocateDescriptorSets(device_, &allocation, &mesh.directional_shadow_opacity),
                          "allocate Park wearable shadow opacity set");
                    write_texture_descriptor(mesh.directional_shadow_opacity, 0, id, wearable_opacity_sampler_);
                }
            }
            const auto& uniform = wearable_edge_uniform(*surface->equipment);
            write_buffer_descriptor(surface->maps, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, uniform, sizeof(std::array<float, 4>), 2);
            continue;
        }
        if (auto& surface = mesh.park_surface; surface && surface->tint) {
            // Normal and mix, the authored c13 (binding 2), and the tint mask (binding 3).
            allocation.descriptorSetCount = 1;
            allocation.pSetLayouts = &park_wearable_map_layout_;
            check(vkAllocateDescriptorSets(device_, &allocation, &surface->maps), "allocate Park tint material set");
            write_texture_descriptor(surface->maps, 0, surface->normal, sampler_for(textures[surface->normal - first_texture]));
            write_texture_descriptor(surface->maps, 1, surface->mix, sampler_for(textures[surface->mix - first_texture]));
            // The vertex-masked variant reads no mask texture; its binding repeats the mix map.
            const auto mask = surface->tint->mask.value_or(surface->mix);
            write_texture_descriptor(surface->maps, 3, mask, sampler_for(textures[mask - first_texture]));
            const auto& fixed = surface->tint->fixed;
            const auto& uniform = park_vec4_uniform({fixed[0], fixed[1], fixed[2], surface->tint->live_c13 ? 1.f : 0.f});
            write_buffer_descriptor(surface->maps, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, uniform, sizeof(std::array<float, 4>), 2);
            continue;
        }
        if (auto& surface = mesh.park_surface; surface && surface->emission) {
            create_park_emissive_map_layout();
            allocation.descriptorSetCount = 1;
            allocation.pSetLayouts = &park_emissive_map_layout_;
            check(vkAllocateDescriptorSets(device_, &allocation, &surface->maps), "allocate Park emissive material set");
            write_texture_descriptor(surface->maps, 0, surface->normal, sampler_for(textures[surface->normal - first_texture]));
            write_texture_descriptor(surface->maps, 1, surface->mix, sampler_for(textures[surface->mix - first_texture]));
            write_texture_descriptor(surface->maps, 2, *surface->emission,
                                     sampler_for(textures[*surface->emission - first_texture]));
            // Indexed emission keeps its surface emission maps for the fallback draw before the Park scene is ready.
            if (!surface->indexed_emission) continue;
        }
        auto& emission = mesh.surface_emission;
        auto& face = mesh.resident_face;
        std::array<uint32_t, 2> slots;
        if (const auto& foam = mesh.shoreline_foam) {
            mesh.shoreline_foam_maps = sets[index];
            slots = {*foam->indirection, foam->origin.value_or(*mesh.texture)};
        } else if (face) {
            face->maps = sets[index];
            slots = {face->mix, face->normal};
        } else if (emission && (emission->opacity || emission->normal != UINT32_MAX)) {
            emission->maps = sets[index];
            slots = {emission->texture, emission->opacity.value_or(emission->normal)};
        } else if (auto& gradient = mesh.furnishing_gradient) {
            gradient->maps = sets[index];
            slots = {gradient->mix, gradient->normal};
        } else if (const auto& water = mesh.furnishing_water) {
            mesh.furnishing_maps = sets[index];
            slots = {water->second_normal, water->fog_ramp.value_or(water->second_normal)};
        } else if (const auto& wisp = mesh.wisp) {
            mesh.wisp_maps = sets[index];
            slots = {wisp->normal, wisp->occlusion.value_or(wisp->normal)};
        } else if (mesh.soft_depth && mesh.soft_depth->wisp_flame) {
            mesh.wisp_maps = sets[index];
            const auto& flame = *mesh.soft_depth->wisp_flame;
            slots = {flame.pattern, flame.gradation};
        } else if (mesh.soft_depth && mesh.soft_depth->particle_surface) {
            mesh.particle_maps = sets[index];
            const auto& surface = *mesh.soft_depth->particle_surface;
            slots = {surface.secondary_texture, surface.mask_texture.value_or(surface.secondary_texture)};
        } else if (auto& surface = mesh.park_surface) {
            surface->maps = sets[index];
            slots = {surface->normal, surface->mix};
        } else {
            continue;
        }
        for (uint32_t binding = 0; binding < slots.size(); ++binding) {
            const auto texture = slots[binding];
            write_texture_descriptor(sets[index], binding, texture, sampler_for(textures[texture - first_texture]));
        }
        ++index;
    }
}

void OffscreenRenderer::Impl::append_museum_water_materials(std::span<MeshOffsets> meshes,
                                                            std::span<const Texture> textures,
                                                            uint32_t first_texture, uint32_t count) {
    const std::array sizes{VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, count},
                           VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, count}};
    VkDescriptorPoolCreateInfo pool{};
    pool.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pool.maxSets = count;
    pool.poolSizeCount = static_cast<uint32_t>(sizes.size());
    pool.pPoolSizes = sizes.data();
    auto& descriptor_pool = asset_descriptor_pools_.emplace_back();
    check(vkCreateDescriptorPool(device_, &pool, nullptr, &descriptor_pool), "vkCreateDescriptorPool (museum water)");

    const std::vector layouts(count, museum_water_layout_);
    std::vector<VkDescriptorSet> sets(count);
    VkDescriptorSetAllocateInfo allocation{};
    allocation.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocation.descriptorPool = descriptor_pool;
    allocation.descriptorSetCount = count;
    allocation.pSetLayouts = layouts.data();
    check(vkAllocateDescriptorSets(device_, &allocation, sets.data()), "vkAllocateDescriptorSets (museum water)");

    const auto alignment = std::max<VkDeviceSize>(1, properties_.limits.minUniformBufferOffsetAlignment);
    const auto stride = (sizeof(MuseumWaterConstants) + alignment - 1) / alignment * alignment;
    auto& constants = museum_water_buffers_.emplace_back();
    create_buffer(constants, count * stride, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
    void* mapped = nullptr;
    check(vkMapMemory(device_, constants.memory, 0, count * stride, 0, &mapped), "vkMapMemory (museum water)");
    const auto uv_row = [](const std::array<float, 6>& affine, size_t offset) {
        return std::array{affine[offset], affine[offset + 1], affine[offset + 2], 0.f};
    };
    uint32_t index = 0;
    for (auto& mesh : meshes) {
        if (!mesh.museum_water) continue;
        const auto& water = *mesh.museum_water;
        const MuseumWaterConstants material{
            {uv_row(water.uv0, 0), uv_row(water.uv0, 3), uv_row(water.uv1, 0), uv_row(water.uv1, 3)},
            water.color0, water.color1,
            {water.refraction, water.normal_base_gain, water.normal_second_gain, water.roughness},
            {water.fresnel_power, water.fresnel_scale, water.specular_lod, water.coverage_multiplier}
        };
        const auto offset = index * stride;
        std::memcpy(static_cast<std::byte*>(mapped) + offset, &material, sizeof(material));
        const auto set = sets[index++];
        mesh.museum_water_set = set;
        write_texture_descriptor(set, 0, water.second_normal,
                                 sampler_for(textures[water.second_normal - first_texture]));
        const VkDescriptorBufferInfo info{constants.handle, offset, sizeof(material)};
        VkWriteDescriptorSet write{};
        write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        write.dstSet = set;
        write.dstBinding = 1;
        write.descriptorCount = 1;
        write.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        write.pBufferInfo = &info;
        vkUpdateDescriptorSets(device_, 1, &write, 0, nullptr);
    }
    vkUnmapMemory(device_, constants.memory);
    live_asset_bytes_ += count * stride;
}

void OffscreenRenderer::Impl::append_waterfall_materials(std::span<MeshOffsets> meshes,
                                                         std::span<const Texture> textures,
                                                         uint32_t first_texture, uint32_t count) {
    const std::array sizes{VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 2 * count},
                           VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, count}};
    const VkDescriptorPoolCreateInfo pool{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = count,
        .poolSizeCount = static_cast<uint32_t>(sizes.size()), .pPoolSizes = sizes.data()};
    auto& descriptor_pool = asset_descriptor_pools_.emplace_back();
    check(vkCreateDescriptorPool(device_, &pool, nullptr, &descriptor_pool), "vkCreateDescriptorPool (waterfall)");
    const std::vector layouts(count, waterfall_layout_);
    std::vector<VkDescriptorSet> sets(count);
    const VkDescriptorSetAllocateInfo allocation{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .descriptorPool = descriptor_pool, .descriptorSetCount = count, .pSetLayouts = layouts.data()};
    check(vkAllocateDescriptorSets(device_, &allocation, sets.data()), "vkAllocateDescriptorSets (waterfall)");

    struct WaterfallConstants {
        std::array<std::array<float, 4>, 3> uv;
        std::array<float, 4> optics;
        std::array<float, 4> tone, deep_color, edge_color, foam_color;
    };
    static_assert(sizeof(WaterfallConstants) == 128);
    const auto alignment = std::max<VkDeviceSize>(1, properties_.limits.minUniformBufferOffsetAlignment);
    const auto stride = (sizeof(WaterfallConstants) + alignment - 1) / alignment * alignment;
    const auto bytes = count * stride;
    auto& constants = waterfall_buffers_.emplace_back();
    create_buffer(constants, bytes, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
    void* mapped = nullptr;
    check(vkMapMemory(device_, constants.memory, 0, bytes, 0, &mapped), "vkMapMemory (waterfall)");
    uint32_t index = 0;
    for (auto& mesh : meshes) {
        if (!mesh.waterfall) continue;
        const auto& water = *mesh.waterfall;
        const WaterfallConstants material{water.uv, water.optics, water.tone,
                                           water.deep_color, water.edge_color, water.foam_color};
        const auto offset = index * stride;
        std::memcpy(static_cast<std::byte*>(mapped) + offset, &material, sizeof(material));
        const auto set = sets[index++];
        mesh.waterfall_maps = set;
        write_texture_descriptor(set, 0, water.normal, sampler_for(textures[water.normal - first_texture]));
        write_texture_descriptor(set, 1, water.specular, sampler_for(textures[water.specular - first_texture]));
        const VkDescriptorBufferInfo info{constants.handle, offset, sizeof(material)};
        const VkWriteDescriptorSet write{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            .dstSet = set, .dstBinding = 2, .descriptorCount = 1,
            .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, .pBufferInfo = &info};
        vkUpdateDescriptorSets(device_, 1, &write, 0, nullptr);
    }
    vkUnmapMemory(device_, constants.memory);
    live_asset_bytes_ += bytes;
}

void OffscreenRenderer::Impl::append_riverbed_materials(std::span<MeshOffsets> meshes, uint32_t count) {
    const std::array sizes{VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 5 * count},
                           VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, count}};
    const VkDescriptorPoolCreateInfo pool{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = count,
        .poolSizeCount = static_cast<uint32_t>(sizes.size()), .pPoolSizes = sizes.data()};
    auto& descriptor_pool = asset_descriptor_pools_.emplace_back();
    check(vkCreateDescriptorPool(device_, &pool, nullptr, &descriptor_pool), "vkCreateDescriptorPool (riverbed)");
    const std::vector layouts(count, riverbed_layout_);
    std::vector<VkDescriptorSet> sets(count);
    const VkDescriptorSetAllocateInfo allocation{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .descriptorPool = descriptor_pool, .descriptorSetCount = count, .pSetLayouts = layouts.data()};
    check(vkAllocateDescriptorSets(device_, &allocation, sets.data()), "vkAllocateDescriptorSets (riverbed)");

    struct RiverbedConstants {
        std::array<std::array<float, 4>, 2> gray_uv, bed_uv;
        std::array<float, 4> tint_roughness;
    };
    static_assert(sizeof(RiverbedConstants) == 80);
    const auto alignment = std::max<VkDeviceSize>(1, properties_.limits.minUniformBufferOffsetAlignment);
    const auto stride = (sizeof(RiverbedConstants) + alignment - 1) / alignment * alignment;
    const auto bytes = count * stride;
    auto& constants = riverbed_buffers_.emplace_back();
    create_buffer(constants, bytes, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
    void* mapped = nullptr;
    check(vkMapMemory(device_, constants.memory, 0, bytes, 0, &mapped), "vkMapMemory (riverbed)");
    const auto repeat = repeat_anisotropic_sampler_ ? repeat_anisotropic_sampler_ : texture_sampler_;
    uint32_t index = 0;
    for (auto& mesh : meshes) {
        if (!mesh.riverbed) continue;
        const auto& bed = *mesh.riverbed;
        const RiverbedConstants material{bed.gray_uv, bed.bed_uv, {bed.tint[0], bed.tint[1], bed.tint[2], bed.roughness}};
        const auto offset = index * stride;
        std::memcpy(static_cast<std::byte*>(mapped) + offset, &material, sizeof(material));
        const auto set = sets[index++];
        mesh.riverbed_maps = set;
        const std::array maps{*mesh.texture, bed.normal, bed.mix, bed.bed, bed.gray};
        for (uint32_t binding = 0; binding < maps.size(); ++binding)
            write_texture_descriptor(set, binding, maps[binding], binding < 3 ? riverbed_mirror_v_sampler_ : repeat);
        const VkDescriptorBufferInfo info{constants.handle, offset, sizeof(material)};
        const VkWriteDescriptorSet write{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            .dstSet = set, .dstBinding = 5, .descriptorCount = 1,
            .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, .pBufferInfo = &info};
        vkUpdateDescriptorSets(device_, 1, &write, 0, nullptr);
    }
    vkUnmapMemory(device_, constants.memory);
    live_asset_bytes_ += bytes;
}

void OffscreenRenderer::Impl::register_room_projection_texture(const Texture& texture) {
    if (room_projection_.imageView) return;
    if (!texture.bc4 || texture.width != 2048 || texture.height != 2048 || texture.lower_mips.size() != 11)
        throw std::invalid_argument("invalid authored room projection texture");
    const VkSamplerCreateInfo sampler{.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
        .magFilter = VK_FILTER_LINEAR, .minFilter = VK_FILTER_LINEAR, .mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST,
        .addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT, .addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT,
        .addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT, .maxLod = 15.f};
    const auto slot = register_texture(texture, true);
    check(vkCreateSampler(device_, &sampler, nullptr, &room_projection_.sampler), "create room shade sampler");
    room_projection_.imageView = texture_images_[slot].view;
    room_projection_.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
}

void OffscreenRenderer::Impl::register_river_surface(const InlandRiverSurface& surface) {
    if (river_wave_.handle) return;
    const auto& normals = surface.normals;
    if (!std::ranges::all_of(normals, [&](const auto& image) {
            return image.bc5_signed && !image.clamp && !image.clamp_v && !image.repeat_v &&
                   supports_streamed_block_texture(image) && valid_texture_mips(image);
        }))
        throw std::invalid_argument("invalid inland river normals");
    const auto unit = [](float value) { return value >= 0.f && value <= 1.f; };
    if (!std::ranges::all_of(surface.transmission, unit) || !std::ranges::all_of(surface.day_fog, unit) ||
        !std::ranges::all_of(surface.night_fog, unit) || !unit(surface.fog_alpha) ||
        !std::isfinite(surface.fog_end) || !(surface.fog_start >= 0.f && surface.fog_start < surface.fog_end))
        throw std::invalid_argument("invalid inland river transmission");
    std::ranges::copy(surface.transmission, river_wave_view_.transmission.begin());
    std::ranges::copy(surface.day_fog, river_wave_view_.day_fog.begin());
    std::ranges::copy(surface.night_fog, river_wave_view_.night_fog.begin());
    river_wave_view_.fog_limits = {surface.fog_start, surface.fog_end, surface.fog_alpha, 0.f};
    river_stock_water_ = surface.stock_water;
    if (river_stock_water_) river_stock_water_->rows[8][2] = 1.f;  // inland river model
    if (river_stock_water_) river_wave_view_.stock_water = *river_stock_water_;
    if (!furnishing_layout_) create_furnishing_water_resources();
    const std::array slots{register_texture(normals[0], true), register_texture(normals[1], true)};
    const std::array bindings{
        VkDescriptorSetLayoutBinding{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        VkDescriptorSetLayoutBinding{1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        VkDescriptorSetLayoutBinding{2, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
    };
    create_descriptor(bindings, river_wave_layout_, river_wave_pool_, river_wave_set_);
    for (uint32_t layer = 0; layer < slots.size(); ++layer)
        write_texture_descriptor(river_wave_set_, layer, slots[layer], sampler_for(normals[layer]));
    create_buffer(river_wave_uniform_, sizeof(RiverWaveView), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
    check(vkMapMemory(device_, river_wave_uniform_.memory, 0, VK_WHOLE_SIZE, 0, &river_wave_mapping_),
          "vkMapMemory (river wave controls)");
    const VkDescriptorBufferInfo info{river_wave_uniform_.handle, 0, sizeof(RiverWaveView)};
    const VkWriteDescriptorSet write{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
        .dstSet = river_wave_set_, .dstBinding = 2, .descriptorCount = 1,
        .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, .pBufferInfo = &info};
    vkUpdateDescriptorSets(device_, 1, &write, 0, nullptr);
    create_pipeline(river_wave_, MaterialPass::river_wave);
    if (fish_layout_) create_pipeline(river_wave_fish_, MaterialPass::river_wave_fish);
}

uint32_t OffscreenRenderer::Impl::register_texture(const Texture& texture, bool allow_block_texture) {
    if (!texture_layout_ || !texture.width || !texture.height || texture.width > 8192 || texture.height > 8192 ||
        (texture_block_bytes(texture) && (!allow_block_texture || !supports_streamed_block_texture(texture))) ||
        (texture.clamp && !clamp_sampler_) || (texture.repeat_v && !clamp_u_sampler_) ||
        (texture.clamp_v && (texture.clamp || !clamp_v_sampler_)) ||
        texture.rgba.size() != texture_payload_bytes(texture) || !valid_texture_mips(texture))
        throw std::invalid_argument("invalid streamed overlay texture");
    const auto bytes = texture_storage_bytes(texture);
    if (live_asset_bytes_ + bytes + staged_texture_bytes() > max_streamed_cache_bytes)
        throw std::length_error("streamed overlay exceeds the graphics cache budget");
    const auto slot = static_cast<uint32_t>(texture_sets_.size());
    const auto input = std::span(&texture, 1);
    wait_for_submission();
    check(vkResetCommandPool(device_, command_pool_, 0), "vkResetCommandPool (streamed overlay)");
    upload_textures(input, bytes);
    append_texture_descriptors(input);
    live_asset_bytes_ += bytes;
    return slot;
}

std::optional<uint32_t> OffscreenRenderer::Impl::register_staged_texture(
    const Texture& texture, const StreamedTextureDigest& digest) {
    const auto key = streamed_texture_key(texture, digest);
    const auto cached = streamed_texture_images_.find(key);
    if (cached == streamed_texture_images_.end() && submitted_texture_slice_ == key && !poll_texture_upload())
        return std::nullopt;
    const auto staged = staged_texture_images_.find(key);
    if (cached == streamed_texture_images_.end() && staged == staged_texture_images_.end()) return std::nullopt;

    validate_streamed_asset_texture(texture);
    const auto slot = static_cast<uint32_t>(texture_sets_.size());
    const bool reused = cached != streamed_texture_images_.end();
    const auto source = reused ? cached->second : slot;
    const auto bytes = reused ? 0 : staged->second.bytes;
    const auto input = std::span(&texture, 1);
    upload_textures(input, 0, std::span(&source, 1), std::span(&digest, 1));
    append_texture_descriptors(input);
    if (reused) {
        ++reused_live_textures_;
    } else {
        streamed_texture_images_.emplace(key, slot);
        live_asset_bytes_ += bytes;
    }
    return slot;
}

uint32_t OffscreenRenderer::Impl::register_shadow_suppressed_view(uint32_t original) {
    auto view = offsets_.at(original);
    if (!view.directional_shadow_fallback || !casts_shadow(view))
        throw std::invalid_argument("mesh does not use a provisional directional caster");
    if (offsets_.size() == UINT32_MAX) throw std::length_error("too many native scene meshes");
    const auto bounds = bounds_.at(original);
    auto skin = options_.frustum_culling ? skin_bounds_.at(original) : std::vector<JointRestBounds>{};
    const auto id = static_cast<uint32_t>(offsets_.size());
    offsets_.reserve(offsets_.size() + 1);
    bounds_.reserve(bounds_.size() + 1);
    if (options_.frustum_culling) skin_bounds_.reserve(skin_bounds_.size() + 1);
    view.casts_directional_shadow = false;
    view.directional_shadow_fallback = false;
    offsets_.push_back(std::move(view));
    bounds_.push_back(bounds);
    if (options_.frustum_culling) skin_bounds_.push_back(std::move(skin));
    return id;
}

uint32_t OffscreenRenderer::Impl::register_animated_texture_view(uint32_t original, uint32_t shape,
                                                                AnimatedTextureTarget target, const Texture& texture) {
    const bool emission = target == AnimatedTextureTarget::emission;
    if (original >= offsets_.size() || original >= bounds_.size() || shape == UINT32_MAX ||
        !texture.srgb || texture.clamp == emission || texture.bc5_signed)
        throw std::invalid_argument("invalid animated texture view");
    auto view = offsets_[original];
    if (view.animated_texture_shape != shape || view.alpha_cutoff || view.alpha_blend ||
        view.park_surface || view.foliage || view.grass || view.water != WaterSurface::none ||
        view.resident_face || view.soft_depth || view.furnishing_water || view.museum_water ||
        (emission && (!view.surface_emission || view.surface_emission->maps)))
        throw std::invalid_argument("animated texture is not supported by this shape's material");
    const auto bounds = bounds_[original];
    auto skin = options_.frustum_culling ? skin_bounds_.at(original) : std::vector<JointRestBounds>{};
    const auto id = static_cast<uint32_t>(offsets_.size());
    offsets_.reserve(offsets_.size() + 1);
    bounds_.reserve(bounds_.size() + 1);
    if (options_.frustum_culling) skin_bounds_.reserve(skin_bounds_.size() + 1);
    const auto slot = register_texture(texture, true);
    if (emission) view.surface_emission->texture = slot;
    else view.texture = slot;
    view.animated_texture_shape = UINT32_MAX;
    offsets_.push_back(view);
    bounds_.push_back(bounds);
    if (options_.frustum_culling) skin_bounds_.push_back(std::move(skin));
    return id;
}

RenderedFrame OffscreenRenderer::Impl::render(const std::array<float, 16>& camera,
                                              std::span<const Instance> instances,
                                              const std::optional<DrumParameters>& drum,
                                              std::span<const BoneMatrix> palette,
                                              const std::optional<GrassParameters>& grass,
                                              std::span<const Sprite> sprites,
                                              const std::optional<GrassEdgeParameters>& grass_edge,
                                              const std::optional<OutdoorLighting>& lighting, uint64_t source_frame,
                                              std::span<const SurfaceEmissionMotion> surface_emission_motion,
                                              std::optional<HouseEntranceEnvironment> entrance,
                                              std::optional<ParkSkyAtmosphere> park_sky,
                                              const std::optional<ParkCloudState>& park_clouds,
                                              std::optional<SceneTone> scene_tone,
                                              const std::optional<VrMoonState>& moon,
                                              const std::optional<ParkProbeSkyState>& probe,
                                              const std::optional<ParkProbeSurfaceState>& probe_surface,
                                              const std::optional<ParkFacadeControls>& park_facade,
                                              std::span<const ParticleMaterialMotion> particle_material_motion,
                                              const std::optional<RoomProbeFrame>& room_probe,
                                              const std::optional<IndoorLighting>& indoor_lighting,
                                              const std::optional<IndoorSurfaceEnvironment>& indoor_surface,
                                              const HomeRoomProbeScene* home_room_probe,
                                              const std::optional<ParkGroundLight>& ground_light,
                                              const std::optional<RoomShadeProjection>& room_shade, const RoomProbeScene* greenhouse_probe,
                                              const std::array<float, 4>& waterfall_flow,
                                              const IndoorLocalLights* indoor_local_lights,
                                              const std::optional<OceanWaves>& ocean_waves,
                                              const PlantWindFrame* plant_wind,
                                              const std::optional<FieldGrassWind>& field_grass_wind,
                                              std::optional<CameraFilter> camera_filter, const MenuPreviewDraw* menu_preview) {
    if (!finite(waterfall_flow)) throw std::invalid_argument("invalid waterfall flow");
    if (indoor_local_lights && (!indoor_surface || !valid_indoor_local_lights(*indoor_local_lights)))
        throw std::invalid_argument("invalid native indoor local lights");
    if (ocean_waves && (indoor_lighting || !valid_ocean_waves(*ocean_waves)))
        throw std::invalid_argument("invalid native ocean waves");
    if (field_grass_wind && (indoor_lighting || !valid_field_grass_wind(*field_grass_wind)))
        throw std::invalid_argument("invalid native field grass wind");
    if (ground_light && (!lighting || !probe_surface || !valid_park_ground_light(*ground_light)))
        throw std::invalid_argument("invalid native outdoor ground light");
    if (scene_tone && (!park_sky || !valid_scene_tone(*scene_tone)))
        throw std::invalid_argument("invalid native outdoor scene tone");
    if (home_room_probe && (room_probe || !valid_home_room_probe_scene(*home_room_probe)))
        throw std::invalid_argument("invalid native home room probe scene");
    if (room_probe && !valid_room_probe_frame(*room_probe))
        throw std::invalid_argument("invalid native room probe frame");
    if (greenhouse_probe && (room_probe || home_room_probe || !indoor_surface ||
        greenhouse_probe->revision > source_frame || !valid_room_probe_scene(*greenhouse_probe)))
        throw std::invalid_argument("invalid native greenhouse probe scene");
    if (greenhouse_probe && (lighting || !indoor_lighting || !room_probe_matches_receiver_eye(*greenhouse_probe,
                                                                                  indoor_surface->probe_eye_gain)))
        greenhouse_probe = nullptr;
    if (submission_unfinished_) {
        if (!options_.queue_ordered) throw std::runtime_error("previous native Vulkan submission did not complete");
        wait_for_submission();
    }
    if (probe_ambient_pending_ && !submission_unfinished_) {
        if (const auto ambient = decode_probe_ambient(probe_ambient_mapping_)) probe_ambient_ = ambient;
        probe_ambient_pending_ = false;
    }
    std::optional<StockSceneLight> stock_light;
    if (lighting && probe_ambient_ && options_.park_surfaces)
        stock_light = StockSceneLight{*probe_ambient_, probe ? probe->material_probe_gain : 1.f,
                                      scene_tone ? scene_tone->log_exposure : 0.f};
    stock_scene_light_active_ = stock_light.has_value();
    const auto light = light_constants(lighting, stock_light);
    field_grass_wind_active_ = field_grass_mapping_ && field_grass_wind.has_value();
    if (field_grass_mapping_) {
        FieldGrassUniform wind{};
        if (field_grass_wind) {
            wind.wind = field_grass_wind->wind;
            wind.height = {field_grass_wind->height_limits[0], field_grass_wind->height_limits[1], 1.f, 0.f};
        }
        std::memcpy(field_grass_mapping_, &wind, sizeof(wind));
    }
    if (texture_slice_discard_) poll_texture_upload();
    if (room_probe_scene_seed_.imageView && room_probe_opaque_.textures)
        room_probe_opaque_.textures->release_staging();
    if (!finite(camera))
        throw std::invalid_argument("invalid native scene view projection");
    std::optional<IndoorSurfaceScene> indoor_scene;
    if (indoor_surface_layout_ && !lighting && indoor_lighting && indoor_surface &&
        valid_indoor_lighting(*indoor_lighting) && valid_indoor_surface_environment(*indoor_surface)) {
        if (const auto eye = surface_view(camera)) {
            const auto& room = indoor_lighting->lights;
            const auto rgb = [](const auto& color, float power) {
                return std::array{color[0] * power, color[1] * power, color[2] * power, 0.f};
            };
            const auto& travel = room.direction;
            const auto& controls = indoor_surface->normal_and_bounce_controls;
            indoor_scene = IndoorSurfaceScene{*eye, rgb(room.sky_color, room.hemisphere_intensity),
                rgb(room.ground_color, room.hemisphere_intensity), rgb(room.direct_color, room.direct_intensity),
                {travel[0], travel[1], travel[2], 0.f}, {controls[2], 1.f, controls[1], 0.f},
                indoor_surface->probe_eye_gain, {0.f, indoor_surface->probe_saturation, 0.f, 0.f}};
        }
    }
    if (indoor_scene) {
        const auto& room = *indoor_surface;
        indoor_scene->grass_projection = {room.grass_u, room.grass_v};
        indoor_scene->grass_controls = {room.season, room.grass_edge_ratio, room.probe_saturation,
                                        room.normal_and_bounce_controls[0]};
        indoor_scene->feature_targets = room.diffuse_controls;
        indoor_scene->grass_reflection_controls = {room.normal_and_bounce_controls[1],
            room.normal_and_bounce_controls[2], room.normal_and_bounce_controls[3], 0.f};
    }
    if (indoor_scene && room_projection_.imageView && room_shade && valid_room_shade_projection(*room_shade)) {
        indoor_scene->shade_rows = room_shade->rows;
        indoor_scene->shade_falloff = indoor_surface->shadow_falloff;
        indoor_scene->shade_controls = {room_shade->strength, indoor_surface->shadow_weight, 0.f, 0.f};
    }
    const VertexConstants constants{camera, drum.value_or(DrumParameters{})};
    const auto& [wave, bend] = constants.deformation;
    if (!finite(wave) || !finite(bend) || (bend[2] != 0.0f && bend[0] == 0.0f))
        throw std::invalid_argument("invalid native scene Drum parameters");
    const bool deformed = deformation_affects_bounds(wave, bend);
    if (instances.size() > UINT32_MAX ||
        instances.size() > std::numeric_limits<std::size_t>::max() / sizeof(Instance))
        throw std::invalid_argument("too many native scene instances");
    if (!valid_particle_material_motion(particle_material_motion, instances.size()))
        throw std::invalid_argument("invalid native particle material motion");
    if ((!palette.empty() && !palette_layout_) || palette.size() > max_bone_matrices ||
        palette.size_bytes() > properties_.limits.maxStorageBufferRange || !std::ranges::all_of(palette, finite<12>))
        throw std::invalid_argument("invalid native scene bone palette");
    if (grass && (!has_grass_ || !finite(grass->project_u) || !finite(grass->project_v) || !finite(grass->uv0) ||
                  !finite(grass->uv1) || !(grass->season >= 0 && grass->season <= 1)))
        throw std::invalid_argument("invalid native scene grass parameters");
    if (grass_edge && (!grass || !has_grass_normal_ || !finite(grass_edge->eye) ||
                       !(grass_edge->ratio >= 0 && grass_edge->ratio <= 1) ||
                       grass_edge->texture >= edge_atlases_.size() || !edge_atlases_[grass_edge->texture]))
        throw std::invalid_argument("invalid native scene grass edge parameters or atlas");
    if (sprites.size() > max_sprites || !std::ranges::all_of(sprites, [&](const Sprite& sprite) {
            return valid_sprite(sprite, texture_sets_.size());
        })) throw std::invalid_argument("invalid native scene sprites");
    const HouseEntranceMaterial* entrance_material = nullptr;
    bool conflicting_entrance_materials = false;
    for (const Instance& instance : instances) {
        if (instance.mesh >= offsets_.size() || !finite(instance.rgba) || !finite(instance.model))
            throw std::invalid_argument("invalid native scene instance");
        if (!valid_palette_offset(instance.palette_offset, offsets_[instance.mesh].joint_count, palette.size()))
            throw std::invalid_argument("invalid native scene instance palette offset");
        if (offsets_[instance.mesh].grass && !grass)
            throw std::invalid_argument("native scene grass instance lacks frame parameters");
        if (!valid_foliage_ordinate(instance.foliage_v, offsets_[instance.mesh].foliage.has_value()))
            throw std::invalid_argument("invalid native foliage ordinate for instance");
        const auto& depth = offsets_[instance.mesh].soft_depth;
        if (depth && depth->house_entrance) {
            // The original residential entrances share their palette and use mesh-specific depth fades.
            conflicting_entrance_materials |= entrance_material && *entrance_material != *depth->house_entrance;
            entrance_material = &*depth->house_entrance;
        }
    }
    if (surface_emission_motion.size() > max_surface_emission_motion)
        throw std::invalid_argument("too many native scene surface emission overrides");
    uint32_t previous_motion_instance = UINT32_MAX;
    for (const auto& motion : surface_emission_motion) {
        if (!valid_surface_emission_motion(motion) || motion.instance >= instances.size() ||
            (previous_motion_instance != UINT32_MAX && motion.instance <= previous_motion_instance))
            throw std::invalid_argument("invalid native scene surface emission override");
        if (offsets_[instances[motion.instance].mesh].surface_emission_shape != motion.shape)
            throw std::invalid_argument("native scene surface emission override does not match the mesh shape");
        previous_motion_instance = motion.instance;
    }
    riverbed_projection_active_ = grass.has_value();
    if (grass) {
        GrassUniform uniform{*grass};
        if (grass_edge) {
            uniform.eye_and_edge = {grass_edge->eye[0], grass_edge->eye[1], grass_edge->eye[2], grass_edge->ratio};
            ensure_pipeline(grass_edge_, MaterialPass::grass_edge);
            // The previous submission is complete before modifying the frame set.
            if (bound_grass_edge_ != grass_edge->texture) {
                write_texture_descriptor(grass_set_, 1, grass_edge->texture, clamp_sampler_);
                bound_grass_edge_ = grass_edge->texture;
            }
        }
        std::memcpy(grass_mapping_, &uniform, sizeof(uniform));
    }
    upload_sprites(sprites);
    if (camera_filter) {
        if (camera_filter->texture >= texture_sets_.size() || camera_filter->preset == 0 ||
            camera_filter->preset > camera_filter_atlas::recipes.size())
            throw std::invalid_argument("invalid Camera filter");
        if (!furnishing_layout_) create_furnishing_water_resources();
        ensure_pipeline(camera_filter_, MaterialPass::camera_filter);
    }

    RenderedFrame frame;
    frame.width = extent_.width;
    frame.height = extent_.height;
    if (plant_wind && (indoor_lighting || !valid_plant_wind(*plant_wind)))
        throw std::invalid_argument("invalid field plant wind poses");
    if (plant_wind) {
        plant_instances_.assign(instances.begin(), instances.end());
        const auto& environment = plant_wind->environment;
        const float strength = std::fma(environment.weight, environment.weather, environment.weight);
        for (auto& instance : plant_instances_) {
            const auto& material = offsets_[instance.mesh].plant_wind;
            if (!material) continue;
            const float amplitude = material->distance * strength * plant_wind->weight_for(instance.model);
            if (amplitude == 0.f) continue;
            const float phase = std::fma(environment.time, material->speed,
                std::fma(instance.model[3], environment.phase_xz[0], instance.model[11] * environment.phase_xz[1]));
            const std::array values{phase, material->speed, amplitude * material->rotate_x, amplitude * material->rotate_z};
            if (finite(values)) {
                instance.plant_wind = values;
                ++frame.report.plant_wind_instances;
            }
        }
        instances = plant_instances_;
    }
    const auto source_instances = instances;
    river_waves_active_ = river_wave_.handle && ocean_waves.has_value();
    const auto refracts = [&](const MeshOffsets& mesh) {
        return mesh.furnishing_water.has_value() || mesh.museum_water.has_value() || ocean_surface(mesh.water) ||
               (mesh.water == WaterSurface::river && river_waves_active_);
    };
    const auto draws_furnishing_ring = [](const MeshOffsets& mesh) {
        return mesh.soft_depth && water_impact_height(mesh.soft_depth->furnishing_impact);
    };
    const bool separate_translucency = has_alpha_blend_ || furnishing_layout_ || !particle_material_motion.empty();
    const auto receives_shadow = [&](const MeshOffsets& mesh) {
        // Only the first color pass can write the depth used by the shadow composite.
        return !mesh.water_mask && !mesh.alpha_blend &&
            (!separate_translucency || (!refracts(mesh) && !draws_furnishing_ring(mesh)));
    };
    particle_material_instances_.clear();
    underwater_particles_.clear();
    std::vector<ParticleMaterialMotion> visible_particle_motion;
    if (!particle_material_motion.empty() && options_.frustum_culling)
        visible_particle_motion.reserve(particle_material_motion.size());
    constexpr double infinity = std::numeric_limits<double>::infinity();
    WorldBounds receivers{{infinity, infinity, infinity}, {-infinity, -infinity, -infinity}, {},
                          options_.frustum_culling && options_.shadows && lighting.has_value()};
    if (options_.frustum_culling) {
        const auto start = Clock::now();
        const auto planes = clip_planes(camera);
        const auto deformation_bounds = prepare_deformation_bounds(constants.deformation.wave, constants.deformation.drum);
        visible_.clear();
        visible_.reserve(instances.size());
        world_bounds_.resize(instances.size());
        const bool camera_changed = bounded_camera_ != camera;
        bounded_camera_ = camera;
        const bool deformation_changed = std::memcmp(&bounded_drum_, &constants.deformation, sizeof(DrumParameters)) != 0;
        bounded_drum_ = constants.deformation;
        const auto include_receiver = [&](const WorldBounds& world) {
            if (!world.bounded) {
                receivers.bounded = false;
                return;
            }
            for (size_t axis = 0; axis < world.lo.size(); ++axis) {
                const double padding = world.magnitude[axis] * shadow_roundoff + 1e-6;
                receivers.lo[axis] = std::min(receivers.lo[axis], world.lo[axis] - padding);
                receivers.hi[axis] = std::max(receivers.hi[axis], world.hi[axis] + padding);
                receivers.magnitude[axis] = std::max(receivers.magnitude[axis], world.magnitude[axis] + padding);
            }
        };
        for (std::size_t index = 0; index < instances.size(); ++index) {
            const Instance& instance = instances[index];
            const auto* particle = !particle_material_motion.empty() && particle_material_motion.front().instance == index
                ? &particle_material_motion.front() : nullptr;
            if (particle) particle_material_motion = particle_material_motion.subspan(1);
            auto& cached = world_bounds_[index];
            const auto& mesh = offsets_[instance.mesh];
            if (mesh.joint_count) {
                cached.mesh = UINT32_MAX;
                auto world = skin_world_bounds(skin_bounds_[instance.mesh],
                                               palette.subspan(instance.palette_offset, mesh.joint_count), instance);
                if (deformed && world.bounded)
                    world.bounded = bound_deformation(world.lo, world.hi, world.magnitude, deformation_bounds);
                cached.visible = !mesh.directional_shadow_only && intersects_frustum(world, planes);
                if (cached.visible) {
                    visible_.push_back(instance);
                    if (receivers.bounded && receives_shadow(mesh)) include_receiver(world);
                }
                continue;
            }
            const bool moved = cached.mesh != instance.mesh ||
                               std::memcmp(cached.model.data(), instance.model.data(), sizeof(instance.model)) != 0;
            if (moved) {
                cached.mesh = instance.mesh;
                cached.model = instance.model;
                cached.affine = affine_bounds(bounds_[instance.mesh], instance.model);
                if (mesh.field_grass_height) extend_field_grass_bounds(cached.affine, instance, *mesh.field_grass_height);
            }
            if (deformed && (moved || deformation_changed)) {
                cached.world = cached.affine;
                cached.world.bounded = bound_deformation(cached.world.lo, cached.world.hi, cached.world.magnitude,
                                                         deformation_bounds);
            }
            if (moved || deformation_changed || camera_changed)
                cached.visible = !mesh.directional_shadow_only &&
                                 intersects_frustum(deformed ? cached.world : cached.affine, planes);
            // A stationary camera can reuse the visibility decision while the instance color changes.
            if (cached.visible) {
                if (particle) {
                    visible_particle_motion.push_back({static_cast<uint32_t>(visible_.size()),
                                                       particle->shading});
                }
                visible_.push_back(instance);
                if (receivers.bounded && receives_shadow(mesh)) include_receiver(deformed ? cached.world : cached.affine);
            }
        }
        frame.report.culled_instances = static_cast<std::uint32_t>(instances.size() - visible_.size());
        frame.report.culling_ms = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
        instances = visible_;
        particle_material_motion = visible_particle_motion;
    }
    std::optional<VertexConstants> shadow;
    if (options_.shadows && lighting) {
        const auto start = Clock::now();
        shadow = prepare_shadows(constants, source_instances, palette, *lighting, receivers,
                                 surface_emission_motion, frame.report);
        frame.report.shadow_prepare_ms = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
    }
    if (!shadow) shadow_light_region_ = {};
    if (options_.shadows) prepare_overhead(constants, source_instances, palette);
    auto opaque_count = static_cast<uint32_t>(instances.size());
    uint32_t ring_count = 0, refraction_count = 0, translucent_ocean_count = 0;
    bool swimming_wake = false;
    if (separate_translucency) {
        const auto rigid = constants.without_wave();
        ordered_instances_.clear();
        ordered_instances_.reserve(instances.size());
        blended_placements_.clear();
        refractive_placements_.clear();
        translucent_ocean_placements_.clear();
        furnishing_rings_.clear();
        for (const Instance& instance : instances) {
            const auto& mesh = offsets_[instance.mesh];
            if (mesh.water == WaterSurface::ocean_translucent) {
                translucent_ocean_placements_.push_back(instance);
                continue;
            }
            if (refracts(mesh)) {
                refractive_placements_.push_back(instance);
                continue;
            }
            if (draws_furnishing_ring(mesh)) {
                furnishing_rings_.push_back(instance);
                swimming_wake |= mesh.soft_depth->furnishing_impact != FurnishingImpact::ring;
                continue;
            }
            if (!mesh.alpha_blend) {
                if ((mesh.underwater_particle_ceiling || mesh.underwater_ring) && !particle_material_motion.empty()) {
                    const auto visible_index = static_cast<uint32_t>(&instance - instances.data());
                    const auto material = std::ranges::lower_bound(particle_material_motion, visible_index, {},
                                                                   &ParticleMaterialMotion::instance);
                    if (material != particle_material_motion.end() && material->instance == visible_index) {
                        uint32_t tint = 0;
                        for (uint32_t channel = 0; channel < 3; ++channel) {
                            const auto component = std::clamp(material->shading.texture_mix[channel], 0.f, 4.f);
                            tint |= uint32_t(std::lround(component * (255.f / 4.f))) << (8 * channel);
                        }
                        UnderwaterParticleState state{static_cast<uint32_t>(ordered_instances_.size()), tint};
                        if (mesh.underwater_ring) {
                            const auto& shading = material->shading;
                            state.opacity = shading.opacity[2] * shading.opacity[3];
                            const std::array offsets{shading.primary_uv[2], shading.primary_uv[3],
                                                     shading.secondary_uv[2], shading.secondary_uv[3]};
                            for (uint32_t component = 0; component < offsets.size(); ++component) {
                                const auto offset = std::clamp(offsets[component], -1.f, 1.f);
                                state.texture_offsets |= uint32_t(uint8_t(std::lround(offset * 127.f))) << (8 * component);
                            }
                        }
                        underwater_particles_.push_back(state);
                    }
                }
                ordered_instances_.push_back(instance);
                continue;
            }
            Bounds local = bounds_[instance.mesh];
            if (mesh.joint_count)
                local = posed_bounds(local, palette.subspan(instance.palette_offset, mesh.joint_count));
            const auto& projection = mesh.rigid_wave ? rigid : constants;
            blended_placements_.push_back({&instance, instance_depth(affine_bounds(local, instance.model), projection)});
        }
        opaque_count = static_cast<uint32_t>(ordered_instances_.size());
        ring_count = static_cast<uint32_t>(furnishing_rings_.size());
        translucent_ocean_count = static_cast<uint32_t>(translucent_ocean_placements_.size());
        refraction_count = static_cast<uint32_t>(refractive_placements_.size()) + translucent_ocean_count;
        ordered_instances_.insert(ordered_instances_.end(), furnishing_rings_.begin(), furnishing_rings_.end());
        ordered_instances_.insert(ordered_instances_.end(), refractive_placements_.begin(), refractive_placements_.end());
        ordered_instances_.insert(ordered_instances_.end(), translucent_ocean_placements_.begin(),
                                  translucent_ocean_placements_.end());
        std::ranges::stable_sort(blended_placements_, std::greater{}, &BlendedPlacement::depth);
        auto* particle_buffer = static_cast<std::byte*>(particle_material_mapping_);
        for (const auto& placement : blended_placements_) {
            const auto& mesh = offsets_[placement.instance->mesh];
            if (mesh.particle_maps && !particle_material_motion.empty()) {
                const auto visible_index = static_cast<uint32_t>(placement.instance - instances.data());
                const auto material = std::ranges::lower_bound(particle_material_motion, visible_index, {},
                                                               &ParticleMaterialMotion::instance);
                if (material != particle_material_motion.end() && material->instance == visible_index) {
                    const size_t offset = particle_material_instances_.size() * sizeof(material->shading);
                    std::memcpy(particle_buffer + offset, &material->shading, sizeof(material->shading));
                    particle_material_instances_.push_back(static_cast<uint32_t>(ordered_instances_.size()));
                }
            }
            ordered_instances_.push_back(*placement.instance);
        }
        instances = ordered_instances_;
    }
    std::vector<SurfaceEmissionDraw> animated_draws;
    if (!surface_emission_motion.empty()) {
        std::vector<SurfaceEmissionConstants> animated_materials;
        std::vector<HouseWindowMaterial> animated_windows;
        animated_materials.reserve(surface_emission_motion.size());
        animated_draws.reserve(surface_emission_motion.size());
        const bool culled = frame.report.culled_instances != 0;
        const auto draws_opaque = [&](uint32_t index) {
            const auto& mesh = offsets_[source_instances[index].mesh];
            return !mesh.alpha_blend && !refracts(mesh) &&
                   (!culled || world_bounds_[index].visible);
        };
        const bool reordered = culled || opaque_count != instances.size();
        uint32_t source = 0, visible_opaque = 0;
        for (const auto& motion : surface_emission_motion) {
            uint32_t instance = motion.instance;
            if (reordered) {
                // Count the same visible opaque instances kept by the stable draw partition.
                for (; source < motion.instance; ++source) visible_opaque += draws_opaque(source);
                if (!draws_opaque(source)) continue;
                instance = visible_opaque;
            }
            const auto& mesh = offsets_[source_instances[motion.instance].mesh];
            if (mesh.house_window) {
                const auto material = house_window_materials_.size() + animated_windows.size();
                animated_draws.push_back({instance, static_cast<uint32_t>(material)});
                auto animated = house_window_materials_[*mesh.house_window];
                // The window clips animate gain. Keep the authored parallax texture transform.
                animated.controls[0] = motion.intensity;
                animated.controls[3] = 1.f;
                animated_windows.push_back(animated);
            } else {
                const auto material = surface_emission_materials_.size() + animated_materials.size();
                animated_draws.push_back({instance, static_cast<uint32_t>(material)});
                auto animated = surface_emission_materials_[mesh.surface_emission->material];
                animated.uv_transform = motion.uv_transform;
                animated.intensity = motion.intensity;
                animated_materials.push_back(animated);
            }
        }
        // A completed submission owns no reads of the frame tail. The authored entries keep their indices.
        if (!animated_materials.empty()) upload_surface_emission(animated_materials);
        if (!animated_windows.empty()) upload_house_windows(animated_windows);
    }
    if (surface_emission_mapping_ || resident_face_mapping_ || house_window_mapping_ || furnishing_gradient_mapping_) {
        const auto view = surface_view(camera);
        if (furnishing_gradient_mapping_) {
            const auto eye = view.value_or(std::array{0.f, 0.f, -1.f, 0.f});
            std::memcpy(furnishing_gradient_mapping_, eye.data(), sizeof(eye));
        }
        if (surface_emission_mapping_) {
            const auto eye = view.value_or(std::array{0.f, 0.f, -1.f, 0.f});
            std::memcpy(surface_emission_mapping_, eye.data(), sizeof(eye));
        }
        if (resident_face_mapping_) {
            const auto eye = view.value_or(std::array<float, 4>{});
            std::memcpy(resident_face_mapping_, eye.data(), sizeof(eye));
        }
        if (house_window_mapping_) {
            const auto eye = view.value_or(std::array{0.f, 0.f, 1.f, 0.f});
            const bool environment = entrance && valid_house_entrance_environment(*entrance);
            const float night = environment ? entrance->fog_controls[1] : 0.f;
            const float emission = environment && entrance->has_window_emission ? entrance->window_emission : -1.f;
            const std::array frame{eye, std::array{night, emission, 0.f, 0.f}};
            std::memcpy(house_window_mapping_, frame.data(), sizeof(frame));
        }
    }
    house_entrance_ready_ = false;
    if (soft_depth_mapping_) {
        SoftDepthView view{.inverse_extent = {1.f / extent_.width, 1.f / extent_.height}};
        view.eye = surface_view(camera).value_or(std::array{0.f, 0.f, -1.f, 0.f});
        view.drum = constants.deformation.drum;
        if (const auto clip_to_world = inverse(camera)) {
            const auto& inverse = *clip_to_world;
            std::copy_n(inverse.begin(), 12, view.clip_to_world_rows.begin());
            std::copy_n(inverse.begin() + 12, 4, view.clip_to_world_w.begin());
            if (camera[12] == 0.f && camera[13] == 0.f && camera[14] == 0.f)
                view.orthographic_scale = std::hypot(inverse[2], inverse[6], inverse[10]);
            view.valid = finite(view.clip_to_world_w) && std::isfinite(view.orthographic_scale);
            if (view.valid && options_.soft_depth && inverse[14] != 0.f && entrance_material && !conflicting_entrance_materials &&
                entrance && valid_house_entrance_environment(*entrance)) {
                view.eye = {inverse[2] / inverse[14], inverse[6] / inverse[14], inverse[10] / inverse[14], 1.f};
                if (finite(view.eye)) {
                    view.entrance_environment = *entrance;
                    view.entrance_material = *entrance_material;
                    house_entrance_ready_ = true;
                }
            }
        }
        std::memcpy(soft_depth_mapping_, &view, sizeof(view));
    }
    const auto upload_start = Clock::now();
    ocean_waves_active_ = refraction_count && ocean_normal_maps_ready_ && ocean_waves.has_value();
    if (river_waves_active_) {
        river_wave_view_.waves = *ocean_waves;
        river_wave_view_.stock_water_scene = stock_water_scene(probe);
        river_wave_view_.fog_limits[3] = park_sky ? park_sky->transition[0] : 0.f;
        std::memcpy(river_wave_mapping_, &river_wave_view_, sizeof(RiverWaveView));
    }
    if (refraction_count) {
        FurnishingWaterView view{.inverse_extent = {1.f / extent_.width, 1.f / extent_.height},
            .eye = surface_view(camera).value_or(std::array{0.f, 0.f, -1.f, 0.f}),
            .impact = {1.f / furnishing_ring_extent_.width, 1.f / furnishing_ring_extent_.height,
                       float(ring_count != 0), float(swimming_wake)}};
        if (const auto clip_to_world = inverse(camera)) {
            std::copy_n(clip_to_world->begin() + 12, 4, view.clip_to_world_w.begin());
            if (camera[12] == 0.f && camera[13] == 0.f && camera[14] == 0.f)
                view.orthographic_scale = std::hypot((*clip_to_world)[2], (*clip_to_world)[6], (*clip_to_world)[10]);
            view.valid = finite(view.clip_to_world_w) && std::isfinite(view.orthographic_scale) ? 1.f : 0.f;
        }
        const double elapsed = static_cast<double>(source_frame) - 1650.0;
        const auto phase = [](double x, double z, double c, double s, double u, double v) {
            return std::array{float(std::remainder((-c * x + s * z) / u, 1.0)),
                              float(std::remainder((-s * x - c * z) / v, 1.0))};
        };
        // Both stock materials use the Park room water scroll rates, evaluated at source-frame cadence.
        const auto a = phase(55.092331 - 0.034729 * elapsed, 53.696609 + 0.196962 * elapsed,
                             -0.3746066, -0.9271839, 60.0, 65.0);
        const auto b = phase(55.96751 + 0.008682 * elapsed, 59.076843 - 0.049241 * elapsed,
                             -0.2588190, -0.9659258, 50.0, 70.0);
        view.layer_origin = {a[0], a[1], b[0], b[1]};
        if (ocean_waves_active_) {
            view.ocean_waves = *ocean_waves;
            if (const auto& base = ocean_base_wave_) {
                const float frame = static_cast<float>(std::fmod(static_cast<double>(source_frame), base->clip->frame_count));
                view.ocean_base_uv = base->normal_uv;
                view.ocean_base_uv[3] += base->normal_uv[1] *
                    (base->clip->translate_v[2]->sample(frame) - base->translation_v);
                view.ocean_base_controls = {base->indirect_scale[0], base->indirect_scale[1], 1.f, 0.f};
            }
        }
        if (museum_water_.handle) {
            const auto screen_axis = [&](size_t row) -> std::array<float, 4> {
                const auto x = camera[row], y = camera[row + 1], z = camera[row + 2];
                const auto length = std::hypot(x, y, z);
                return length > 0.f ? std::array{x / length, y / length, z / length, 0.f} : std::array<float, 4>{};
            };
            view.screen_right = screen_axis(0);
            view.screen_down = screen_axis(4);
        }
        if (ocean_stock_water_) view.stock_water = *ocean_stock_water_;
        view.stock_water_scene = stock_water_scene(probe);
        std::memcpy(furnishing_mapping_, &view, sizeof(view));
    }
    std::optional<MenuPreviewDraw> ordered_preview;
    std::vector<Instance> preview_instances;
    std::span<const BoneMatrix> preview_palette;
    uint32_t preview_opaque_count = 0;
    if (menu_preview && !menu_preview->instances.empty()) {
        preview_palette = menu_preview->palette;
        if (!finite(menu_preview->camera) || (!preview_palette.empty() && !palette_layout_) ||
            preview_palette.size() > max_bone_matrices - palette.size() ||
            !std::ranges::all_of(preview_palette, finite<12>) ||
            std::ranges::any_of(menu_preview->instances, [&](const Instance& instance) {
                if (instance.mesh >= offsets_.size() || !finite(instance.rgba) || !finite(instance.model)) return true;
                const auto& mesh = offsets_[instance.mesh];
                return mesh.grass || mesh.foliage || mesh.soft_depth || mesh.water != WaterSurface::none ||
                       !valid_palette_offset(instance.palette_offset, mesh.joint_count, preview_palette.size());
            })) throw std::invalid_argument("invalid native menu model preview");
        preview_instances.assign(menu_preview->instances.begin(), menu_preview->instances.end());
        for (auto& instance : preview_instances)
            if (instance.palette_offset != UINT32_MAX) instance.palette_offset += static_cast<uint32_t>(palette.size());
        const auto translucent = std::stable_partition(preview_instances.begin(), preview_instances.end(),
            [&](const Instance& instance) { return !offsets_[instance.mesh].alpha_blend; });
        preview_opaque_count = static_cast<uint32_t>(translucent - preview_instances.begin());
        ordered_preview = MenuPreviewDraw{menu_preview->camera, preview_instances, preview_palette};
    }
    upload_instances(instances, preview_instances);
    frame.report.instance_upload_ms = std::chrono::duration<double, std::milli>(Clock::now() - upload_start).count();
    if (!palette.empty() || !preview_palette.empty()) {
        const auto palette_start = Clock::now();
        upload_palette(palette, preview_palette);
        frame.report.palette_matrices = static_cast<std::uint32_t>(palette.size() + preview_palette.size());
        frame.report.palette_upload_ms = std::chrono::duration<double, std::milli>(Clock::now() - palette_start).count();
    }
    frame.report.meshes = static_cast<std::uint32_t>(offsets_.size());
    frame.report.instances = static_cast<std::uint32_t>(instances.size());
    frame.report.instance_capacity = instance_capacity_;
    image_ready_ = false;
    const auto edge_texture = grass_edge ? std::optional{grass_edge->texture} : std::nullopt;
    // Integer harmonics in the shader wrap at one full turn.
    const float water_phase = float(source_frame % 3600) * (2.0f * std::numbers::pi_v<float> / 3600.0f);
    timed_shadows_ = shadow.has_value();
    std::optional<SkyAtmosphereDraw> sky;
    std::optional<ParkCloudModel> clouds;
    std::optional<size_t> moon_phase;
    if (moon && (!park_sky || !valid_vr_moon(*moon)))
        throw std::invalid_argument("invalid native VRMoon");
    if (park_clouds && (!park_sky || !valid_park_clouds(*park_clouds)))
        throw std::invalid_argument("invalid native ParkVR clouds");
    if (park_sky) {
        if (!valid_park_sky_atmosphere(*park_sky))
            throw std::invalid_argument("invalid native ParkVR atmosphere");
        if (const auto clip_to_world = inverse(camera); clip_to_world && (*clip_to_world)[14] != 0.f) {
            const auto cloud_seed = ready_park_cloud_seed(park_clouds);
            if (cloud_seed) select_park_cloud_seed(*cloud_seed);
            if (!sky_graphics_.handle) create_sky_resources();
            sky = SkyAtmosphereDraw{*clip_to_world, *park_sky};
            std::memcpy(sky_mapping_, &*sky, sizeof(*sky));
            if (moon && vr_moon_.pipeline.handle) {
                const auto& keys = vr_moon_.texture_keys;
                const auto phases = std::span(keys).subspan(vr_moon_fixed.size());
                const auto phase = std::ranges::find(phases, moon->texture_keys.back());
                const auto model = vr_moon_billboard(moon->transform, camera);
                const auto& view = *clip_to_world;
                const VrMoonState::Row eye{view[2] / view[14], view[6] / view[14], view[10] / view[14], 1.f};
                if (phase != phases.end() && model && finite(eye) &&
                    std::ranges::equal(std::span(moon->texture_keys).first(vr_moon_fixed.size()),
                                       std::span(keys).first(vr_moon_fixed.size()))) {
                    const VrMoonDraw draw{camera, *model, eye, moon->uv,
                        {moon->emission, moon->force_alpha, moon->prepass_alpha, moon->fill_ratio},
                        moon->fill_color, park_sky->light, park_sky->light_direction, park_sky->lobes,
                        {park_sky->exposure[0], park_sky->exposure[1], moon->scatter_start, moon->scatter_range}};
                    std::memcpy(vr_moon_.mapping, &draw, sizeof draw);
                    moon_phase = static_cast<size_t>(phase - phases.begin());
                }
            }
            if (cloud_seed) {
                const auto& view = *clip_to_world;
                const ParkCloudState::Row eye{view[2] / view[14], view[6] / view[14], view[10] / view[14], 1.f};
                if (finite(eye)) {
                    const auto& state = *park_clouds;
                    const ParkCloudDraw draw{camera, park_cloud_camera_model(state.transform, eye), eye, state.uv, state.material,
                        park_sky->scatter.sun_direction, state.edge_tint, state.edge_direction, state.edge_controls,
                        park_sky->light, park_sky->light_direction, park_sky->lobes, park_sky->exposure};
                    std::memcpy(park_cloud_.mapping, &draw, sizeof draw);
                    clouds = state.model;
                }
            }
        }
    }
    const ParkProbeTerrainInputs probe_inputs{park_sky, probe, probe_surface, lighting, grass, drum, entrance, ground_light};
    frame.report.cpu_submission_ms = submit(constants, instances, sprites, edge_texture, light, water_phase,
                                            opaque_count, ring_count, refraction_count, translucent_ocean_count,
                                            shadow, animated_draws, sky, clouds,
                                            scene_tone, moon_phase, probe_inputs, park_clouds, park_facade,
                                            room_probe, home_room_probe, greenhouse_probe, indoor_scene, indoor_local_lights,
                                            source_frame, frame.report, waterfall_flow, camera_filter,
                                            ordered_preview ? &*ordered_preview : nullptr, preview_opaque_count);
    if (sky) sky_atlas_parameters_ = sky->parameters.scatter;
    if (!options_.queue_ordered)
        if (const auto timing = gpu_timing()) frame.report.gpu_render_ms = timing->frame_ms;
    if (options_.read_pixels) {
        const auto* pixels = static_cast<const std::uint8_t*>(readback_mapping_);
        frame.rgba.assign(pixels, pixels + static_cast<std::size_t>(extent_.width) * extent_.height * 4);
    }
    image_ready_ = true;
    return frame;
}

VulkanSceneImage OffscreenRenderer::Impl::gpu_image() const {
    if (!borrowed_ || !image_ready_)
        throw std::logic_error("native scene image is not available on a supplied device");
    return {color_.handle, extent_, color_format, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL};
}

std::optional<GpuRenderTiming> OffscreenRenderer::Impl::completed_gpu_timing() const {
    if (!image_ready_ || !timestamps_) return std::nullopt;
    if (submission_unfinished_) {
        const auto status = vkWaitForFences(device_, 1, &finished_, VK_TRUE, 0);
        if (status == VK_TIMEOUT) return std::nullopt;
        check(status, "vkWaitForFences (GPU timestamp readiness)");
    }
    return gpu_timing();
}

OffscreenRenderer::OffscreenRenderer(std::uint32_t width, std::uint32_t height, std::span<const Mesh> meshes,
                                     std::span<const Texture> textures, RenderOptions options)
    : impl_(std::make_unique<Impl>(width, height, options)) {
    impl_->initialize(meshes, textures);
}

OffscreenRenderer::OffscreenRenderer(const VulkanDeviceContext& context, std::uint32_t width, std::uint32_t height,
                                     std::span<const Mesh> meshes, std::span<const Texture> textures,
                                     RenderOptions options)
    : impl_(std::make_unique<Impl>(width, height, options, context)) {
    impl_->initialize(meshes, textures);
}

OffscreenRenderer::~OffscreenRenderer() = default;

std::uint32_t OffscreenRenderer::register_asset(const Scene& asset, std::span<const StreamedTextureDigest> digests,
                                               uint64_t geometry_ticket) {
    return impl_->register_asset(asset, false, digests, AssetRegistrationMode::immediate, geometry_ticket).value();
}

StreamedGeometryStage OffscreenRenderer::stage_asset_geometry(std::span<const Mesh> meshes, uint64_t ticket,
                                                              size_t byte_budget) {
    return impl_->stage_asset_geometry(meshes, ticket, byte_budget);
}

void OffscreenRenderer::discard_staged_asset_geometry(uint64_t ticket) {
    impl_->discard_staged_asset_geometry(ticket);
}

StreamedTextureStage OffscreenRenderer::stage_asset_textures(std::span<const Texture> textures,
    std::span<const StreamedTextureDigest> digests, size_t byte_budget) {
    return impl_->stage_asset_textures(textures, digests, byte_budget);
}

void OffscreenRenderer::discard_staged_asset_textures() { impl_->discard_texture_uploads(); }

void OffscreenRenderer::discard_staged_asset_textures(std::span<const StreamedTextureDigest> digests) {
    impl_->discard_texture_uploads(digests);
}

std::optional<uint32_t> OffscreenRenderer::register_ready_asset(
    const Scene& asset, std::span<const StreamedTextureDigest> digests) {
    return impl_->register_asset(asset, false, digests, AssetRegistrationMode::ready_only);
}

std::uint64_t OffscreenRenderer::asset_material_generation() const noexcept {
    return impl_->asset_material_generation();
}

void OffscreenRenderer::prepare_asset_pipelines(const Scene& asset, std::span<const StreamedTextureDigest> digests) {
    impl_->register_asset(asset, false, digests, AssetRegistrationMode::prepare_pipelines);
}

std::uint32_t OffscreenRenderer::register_shadow_suppressed_view(std::uint32_t mesh) {
    return impl_->register_shadow_suppressed_view(mesh);
}

StreamedAssetCacheUsage OffscreenRenderer::streamed_asset_usage() const noexcept {
    return impl_->streamed_asset_usage();
}

std::uint32_t OffscreenRenderer::register_terrain(std::span<Mesh> geometry,
                                                   std::span<const uint32_t> placeholders) {
    return impl_->register_terrain(geometry, placeholders);
}

void OffscreenRenderer::register_room_projection_texture(const Texture& texture) {
    impl_->register_room_projection_texture(texture);
}

std::uint32_t OffscreenRenderer::register_texture(const Texture& texture) {
    return impl_->register_texture(texture);
}

std::optional<uint32_t> OffscreenRenderer::register_staged_texture(
    const Texture& texture, const StreamedTextureDigest& digest) {
    return impl_->register_staged_texture(texture, digest);
}

std::uint32_t OffscreenRenderer::register_animated_texture_view(uint32_t mesh, uint32_t shape, AnimatedTextureTarget target,
                                                               const Texture& texture) {
    return impl_->register_animated_texture_view(mesh, shape, target, texture);
}

void OffscreenRenderer::register_park_clouds(const ParkCloudAsset& asset) {
    impl_->register_park_clouds(asset);
}

void OffscreenRenderer::register_river_surface(const InlandRiverSurface& surface) {
    impl_->register_river_surface(surface);
}

void OffscreenRenderer::register_park_probe_terrain(ProbeTerrainAsset asset) {
    impl_->register_park_probe_terrain(std::move(asset));
}

uint32_t OffscreenRenderer::register_home_room_probe_surface(const HomeRoomProbeSurfaceKey& key,
                                                              const HomeRoomProbeSurface& source) {
    return impl_->register_home_room_probe_surface(key, source);
}

void OffscreenRenderer::register_home_room_probe_black(const RoomProbeProxySource& source) {
    impl_->register_home_room_probe_black(source);
}

uint32_t OffscreenRenderer::register_home_room_probe_shell(const HomeRoomProbeShellKey& key,
                                                            const HomeRoomProbeShellSource& source) {
    return impl_->register_home_room_probe_shell(key, source);
}

uint32_t OffscreenRenderer::register_home_room_probe_environment(uint32_t binding, const HomeRoomProbeEnvironmentSource& source) {
    return impl_->register_home_room_probe_environment(binding, source);
}

void OffscreenRenderer::register_room_probe_proxy(RoomProbeProxyId id, const RoomProbeProxySource& source) {
    impl_->register_room_probe_proxy(id, source);
}

void OffscreenRenderer::register_vr_moon(const VrMoonAsset& asset) {
    impl_->register_vr_moon(asset);
}

void OffscreenRenderer::register_room_probe_scene_material(RoomProbeOpaqueAssetKey key,
                                                           const RoomProbeOpaqueSource& source,
                                                           RoomProbeSubmeshes submeshes) {
    impl_->register_room_probe_scene_material(key, source, std::move(submeshes));
}

void OffscreenRenderer::register_room_probe_scene_windows(
    const RoomProbeWindowAsset& source, std::array<RoomProbeSubmeshes, room_probe_window_shapes.size()> submeshes) {
    impl_->register_room_probe_scene_windows(source, std::move(submeshes));
}

void OffscreenRenderer::register_room_probe_scene_grass(RoomProbeOpaqueAssetKey key,
                                                        const RoomProbeGrassSource& source) {
    impl_->register_room_probe_scene_grass(key, source);
}

void OffscreenRenderer::register_room_probe_scene_soil_road(RoomProbeOpaqueAssetKey key,
                                                            const RoomProbeSoilRoadSource& source) {
    impl_->register_room_probe_scene_soil_road(key, source);
}

void OffscreenRenderer::register_room_probe_scene_cliff_fringe(RoomProbeOpaqueAssetKey key,
                                                                const RoomProbeCliffFringeSource& source) {
    impl_->register_room_probe_scene_cliff_fringe(key, source);
}

void OffscreenRenderer::register_room_probe_scene_proc_grass(RoomProbeOpaqueAssetKey key,
                                                             const RoomProbeProcGrassSource& source) {
    impl_->register_room_probe_scene_proc_grass(key, source);
}

void OffscreenRenderer::register_room_probe_scene_grass_xlu(RoomProbeOpaqueAssetKey key,
                                                            const RoomProbeGrassXluSource& source) {
    impl_->register_room_probe_scene_grass_xlu(key, source);
}

void OffscreenRenderer::prewarm_room_probe_scene() {
    impl_->prewarm_room_probe_scene();
}

OutdoorPrewarmResult OffscreenRenderer::prewarm_outdoor_scene(const std::array<float, 16>& camera,
    const ParkProbeTerrainInputs& inputs, const std::optional<ParkCloudState>& clouds,
    const std::optional<ParkFacadeControls>& facade) {
    return impl_->prewarm_outdoor_scene(camera, inputs, clouds, facade);
}

std::optional<RenderReport> OffscreenRenderer::advance_outdoor_probe(const ParkProbeTerrainInputs& inputs,
    const std::optional<ParkCloudState>& clouds, uint64_t source_frame) {
    return impl_->advance_outdoor_probe(inputs, clouds, source_frame);
}

std::string_view OffscreenRenderer::device_name() const noexcept {
    return impl_->device_name();
}

bool OffscreenRenderer::supports_streamed_block_texture(const Texture& texture) const {
    return impl_->supports_streamed_block_texture(texture);
}

VulkanSceneImage OffscreenRenderer::gpu_image() const { return impl_->gpu_image(); }
std::optional<GpuRenderTiming> OffscreenRenderer::completed_gpu_timing() const { return impl_->completed_gpu_timing(); }
std::optional<double> OffscreenRenderer::completed_gpu_render_ms() const {
    if (const auto timing = completed_gpu_timing()) return timing->frame_ms;
    return std::nullopt;
}

RenderedFrame OffscreenRenderer::render(const std::array<float, 16>& view_projection,
                                        std::span<const Instance> instances,
                                        const std::optional<DrumParameters>& drum, std::span<const BoneMatrix> palette,
                                        const std::optional<GrassParameters>& grass, std::span<const Sprite> sprites,
                                        const std::optional<GrassEdgeParameters>& grass_edge,
                                        const std::optional<OutdoorLighting>& lighting, uint64_t source_frame,
                                        std::span<const SurfaceEmissionMotion> surface_emission_motion,
                                        std::optional<HouseEntranceEnvironment> entrance,
                                        std::optional<ParkSkyAtmosphere> park_sky,
                                        const std::optional<ParkCloudState>& park_clouds,
                                        std::optional<SceneTone> scene_tone,
                                        const std::optional<VrMoonState>& moon,
                                        const std::optional<ParkProbeSkyState>& probe,
                                        const std::optional<ParkProbeSurfaceState>& probe_surface,
                                        const std::optional<ParkFacadeControls>& park_facade,
                                        std::span<const ParticleMaterialMotion> particle_material_motion,
                                        const std::optional<RoomProbeFrame>& room_probe,
                                        const std::optional<IndoorLighting>& indoor_lighting,
                                        const std::optional<IndoorSurfaceEnvironment>& indoor_surface,
                                        const HomeRoomProbeScene* home_room_probe,
                                        const std::optional<ParkGroundLight>& ground_light,
                                        const std::optional<RoomShadeProjection>& room_shade, const RoomProbeScene* greenhouse_probe,
                                        const std::array<float, 4>& waterfall_flow,
                                        const IndoorLocalLights* indoor_local_lights,
                                        const std::optional<OceanWaves>& ocean_waves,
                                        const PlantWindFrame* plant_wind,
                                        const std::optional<FieldGrassWind>& field_grass_wind,
                                        std::optional<CameraFilter> camera_filter, const MenuPreviewDraw* menu_preview) {
    return impl_->render(view_projection, instances, drum, palette, grass, sprites, grass_edge, lighting, source_frame,
                         surface_emission_motion, entrance, park_sky, park_clouds, scene_tone, moon, probe, probe_surface,
                         park_facade, particle_material_motion, room_probe, indoor_lighting, indoor_surface,
                         home_room_probe, ground_light, room_shade, greenhouse_probe, waterfall_flow, indoor_local_lights,
                         ocean_waves, plant_wind, field_grass_wind, camera_filter, menu_preview);
}

RenderReport OffscreenRenderer::render_opaque_hud(std::span<const Sprite> sprites) {
    return impl_->render_opaque_hud(sprites);
}

}  // namespace native_scene
