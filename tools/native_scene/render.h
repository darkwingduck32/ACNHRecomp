#pragma once

#include "animated_texture_binding.h"
#include "house_capture/entrance_environment.h"

#include "snapshot.h"
#include "outdoor_lighting.h"
#include "scene_tone.h"
#include "sky_capture/park_sky_atmosphere.h"
#include "sky_capture/park_probe_sky.h"
#include "sky_capture/park_probe_surface.h"
#include "sky_capture/probe_terrain_asset.h"
#include "sky_capture/park_cloud_asset.h"
#include "sky_capture/vr_moon_asset.h"
#include "surface_emission_motion.h"
#include "particle_material_motion.h"
#include "room_shade_projection.h"
#include "indoor_local_lights.h"
#include "ocean_waves.h"
#include "terrain_material/field_grass_wind.h"
#include "room_probe.h"
#include "room_probe_scene.h"
#include "sky_capture/room_probe_opaque_asset.h"
#include "sky_capture/room_probe_opaque_ranges.h"
#include "sky_capture/room_probe_window_asset.h"
#include "sky_capture/room_probe_grass_asset.h"
#include "sky_capture/room_probe_soil_road.h"
#include "sky_capture/room_probe_cliff_fringe.h"
#include "sky_capture/room_probe_proc_grass_asset.h"
#include "sky_capture/room_probe_grass_xlu.h"
#include "home_room_probe_scene.h"
#include "indoor_lighting.h"
#include "indoor_surface_environment.h"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace native_scene {

struct VulkanDeviceContext;
struct VulkanSceneImage;
struct HomeRoomProbeSurfaceKey;
struct HomeRoomProbeSurface;
struct HomeRoomProbeShellKey;
struct HomeRoomProbeShellSource;
struct HomeRoomProbeEnvironmentSource;

struct RenderOptions {
    bool frustum_culling{};
    bool read_pixels{true};
    bool queue_ordered{};  // Borrowed device only. Return after enqueueing the image on the caller's queue.
    bool shadows{};
    bool soft_depth{};     // Read the opaque depth attachment while drawing blended materials.
    bool sky_tone{true};   // Resolve sky radiance when the frame supplies a supported tone.
    bool reflection_probe{};  // Generate the native daylight probe for verification.
    bool park_surfaces{};      // Use the live probe for eligible Park materials.
    bool material_shadows{};  // Let supported terrain and Park materials shade their directional light.
    bool defer_outdoor_probe{};  // The live viewer advances warm reflection cycles after presentation.
    bool prepare_streamed_effects{};  // Prepare shared live water and particle passes before playback.
};

struct RenderReport {
    uint32_t menu_preview_draws{};
    std::uint32_t meshes{};
    std::uint32_t instances{};
    std::uint32_t draws{};
    std::uint64_t triangles{};
    std::uint32_t instance_capacity{};
    std::uint32_t culled_instances{};
    std::optional<double> culling_ms;
    double instance_upload_ms{};
    std::uint32_t palette_matrices{};
    std::optional<double> palette_upload_ms;
    double cpu_submission_ms{};
    std::optional<double> gpu_render_ms;
    std::uint32_t sprite_draws{};
    std::uint32_t shadow_draws{};
    std::uint32_t shadow_only_draws{};
    std::uint64_t shadow_triangles{};
    std::uint32_t culled_shadow_casters{};
    bool shadow_projection_refitted{};
    double shadow_prepare_ms{};
    uint32_t material_shadow_terrain_draws{};
    uint32_t material_shadow_park_draws{};
    bool sky_drawn{};
    bool clouds_drawn{};
    bool moon_drawn{};
    bool sky_tone_applied{};
    bool camera_filter_applied{};
    std::optional<uint32_t> reflection_cube_face;
    bool reflection_terrain_drawn{};
    bool reflection_clouds_drawn{};
    bool reflection_atlas_updated{};
    uint32_t park_surface_draws{};
    std::array<uint32_t, 2> park_wearable_draws{};
    uint32_t park_masked_wearable_draws{};
    uint32_t park_tool_draws{};
    uint32_t indoor_surface_draws{};
    uint32_t indoor_local_light_draws{};
    std::optional<uint32_t> home_room_probe_face;
    bool home_room_probe_atlas_updated{};
    uint32_t home_room_probe_writer_draws{};
    bool home_room_probe_atlas_sampled{};
    uint32_t museum_water_draws{};
    uint32_t waterfall_draws{};
    uint32_t ocean_wave_draws{};
    uint32_t plant_wind_instances{}, plant_wind_draws{}, plant_wind_shadow_draws{};
    uint32_t field_grass_instances{}, field_grass_draws{}, field_grass_shadow_draws{};
    uint32_t ocean_base_wave_draws{};
    uint32_t stock_water_draws{};
    uint32_t river_wave_draws{};
    uint32_t riverbed_draws{};
    uint32_t greenhouse_grass_draws{};
    uint32_t indoor_projected_shade_draws{};
    uint32_t mapped_particle_draws{};
    uint32_t watering_damp_draws{};
    uint32_t rain_streak_instances{};
    uint32_t surface_splash_instances{};
    uint32_t surface_ring_instances{};
    uint32_t underwater_particle_draws{};
    uint32_t underwater_ring_draws{};
    uint32_t shore_contact_draws{};
    std::optional<uint32_t> room_probe_face;
    bool room_probe_atlas_updated{};
    bool room_probe_atlas_ready{};
    bool room_probe_atlas_complete{};
    bool greenhouse_probe_atlas_sampled{};
    uint32_t room_probe_authored_draws{};
    uint32_t room_probe_blended_draws{};
    uint32_t room_probe_animated_draws{};
};

struct RenderedFrame {
    std::uint32_t width{};
    std::uint32_t height{};
    // Tightly packed RGBA8 from the top row down. Empty when read_pixels is disabled.
    std::vector<std::uint8_t> rgba;
    RenderReport report;
};

struct MenuPreviewDraw {
    std::array<float, 16> camera{};
    std::span<const Instance> instances;
    std::span<const BoneMatrix> palette;
};

struct GpuRenderTiming {
    double frame_ms;
    std::optional<double> shadow_casters_ms;
};

using StreamedTextureDigest = std::array<uint8_t, 32>;

struct StreamedAssetCacheUsage {
    uint64_t bytes{};
    uint64_t reused_textures{};
};

struct StreamedTextureStage {
    size_t submitted_bytes{};
    bool ready{};
};

struct StreamedGeometryStage {
    uint64_t ticket{};
    size_t copied_bytes{};
    bool ready{};
};

struct ParkProbeTerrainInputs;

struct OutdoorPrewarmResult {
    bool sky{}, probe_targets{}, probe_terrain{}, probe_clouds{}, park_materials{}, probe_atlas{};

    explicit operator bool() const {
        return sky || probe_targets || probe_terrain || probe_clouds || park_materials || probe_atlas;
    }
};

// Owns the render targets and immutable uploaded assets at a fixed extent.
// Call render serially. The default waits for completion and can return independently owned pixels.
class OffscreenRenderer {
public:
    OffscreenRenderer(std::uint32_t width, std::uint32_t height, std::span<const Mesh> meshes,
                      std::span<const Texture> textures = {}, RenderOptions options = {});
    // The supplied device and graphics queue must outlive this renderer. The caller
    // serializes other uses of the queue with construction and render.
    OffscreenRenderer(const VulkanDeviceContext& context, std::uint32_t width, std::uint32_t height,
                      std::span<const Mesh> meshes, std::span<const Texture> textures = {},
                      RenderOptions options = {.read_pixels = false});
    ~OffscreenRenderer();
    OffscreenRenderer(const OffscreenRenderer&) = delete;
    OffscreenRenderer& operator=(const OffscreenRenderer&) = delete;

    std::string_view device_name() const noexcept;
    bool supports_streamed_block_texture(const Texture& texture) const;
    // Append decoded meshes and textures without changing prior mesh or texture IDs.
    // Optional digests cover each texture's base and mip payloads in order.
    // Call on the render thread after the bootstrap's texture layout exists.
    std::uint32_t register_asset(const Scene& asset, std::span<const StreamedTextureDigest> digests = {},
                                 uint64_t geometry_ticket = 0);
    // Use the returned ticket with the same immutable vertex and index storage on each call.
    // A completed buffer stays private until its ticket is consumed by registration.
    StreamedGeometryStage stage_asset_geometry(std::span<const Mesh> meshes, uint64_t ticket, size_t byte_budget);
    void discard_staged_asset_geometry(uint64_t ticket);
    // Stage one candidate on the render thread. Each call submits at most the byte allowance.
    // Images become visible to draws only when register_asset consumes them.
    // Discard outstanding staging before switching to a different candidate.
    StreamedTextureStage stage_asset_textures(std::span<const Texture> textures,
                                              std::span<const StreamedTextureDigest> digests, size_t byte_budget);
    void discard_staged_asset_textures();
    void discard_staged_asset_textures(std::span<const StreamedTextureDigest> digests);
    // Returns no ID while a registration layout or pipeline is cold. A successful call still uploads asset data.
    std::optional<uint32_t> register_ready_asset(const Scene& asset, std::span<const StreamedTextureDigest> digests = {});
    // A layout or pipeline created since a declined registration may make it ready.
    std::uint64_t asset_material_generation() const noexcept;
    // Prepare registration layouts and pipelines on the render thread without registering geometry or textures.
    void prepare_asset_pipelines(const Scene& asset, std::span<const StreamedTextureDigest> digests = {});
    // Keep the visible mesh and its material while replacing a provisional caster.
    std::uint32_t register_shadow_suppressed_view(std::uint32_t mesh);
    StreamedAssetCacheUsage streamed_asset_usage() const noexcept;
    std::uint32_t register_texture(const Texture& texture);
    std::optional<uint32_t> register_staged_texture(const Texture& texture, const StreamedTextureDigest& digest);
    // Add a texture view of an existing original shape without uploading its geometry again.
    std::uint32_t register_animated_texture_view(uint32_t mesh, uint32_t shape, AnimatedTextureTarget target,
                                                const Texture& texture);
    void register_park_clouds(const ParkCloudAsset& asset);
    void register_river_surface(const InlandRiverSurface& surface);
    void register_vr_moon(const VrMoonAsset& asset);
    void register_park_probe_terrain(ProbeTerrainAsset asset);
    void register_room_projection_texture(const Texture& texture);
    void register_room_probe_proxy(RoomProbeProxyId id, const RoomProbeProxySource& source);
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
    // Advance at most one warm probe step for the last rendered source frame.
    // The caller waits for presentation transfer and reserves the time for this GPU work.
    std::optional<RenderReport> advance_outdoor_probe(const ParkProbeTerrainInputs& inputs,
        const std::optional<ParkCloudState>& clouds, uint64_t source_frame);
    void register_home_room_probe_black(const RoomProbeProxySource& source);
    uint32_t register_home_room_probe_surface(const HomeRoomProbeSurfaceKey& key, const HomeRoomProbeSurface& source);
    uint32_t register_home_room_probe_shell(const HomeRoomProbeShellKey& key, const HomeRoomProbeShellSource& source);
    uint32_t register_home_room_probe_environment(uint32_t binding, const HomeRoomProbeEnvironmentSource& source);
    std::uint32_t register_terrain(std::span<Mesh> geometry, std::span<const uint32_t> placeholders);
    // The matrix is row-major and produces Vulkan clip coordinates. Drum deforms world positions first.
    // Meshes with joints take a slice of the supplied palette before the model transform.
    // Surface emission overrides are ordered by index into the supplied instances.
    // Empty instances clear the frame.
    RenderedFrame render(const std::array<float, 16>& view_projection, std::span<const Instance> instances,
                         const std::optional<DrumParameters>& drum = std::nullopt,
                         std::span<const BoneMatrix> palette = {}, const std::optional<GrassParameters>& grass = std::nullopt,
                         std::span<const Sprite> sprites = {},
                         const std::optional<GrassEdgeParameters>& grass_edge = std::nullopt,
                         const std::optional<OutdoorLighting>& lighting = std::nullopt, uint64_t source_frame = 0,
                         std::span<const SurfaceEmissionMotion> surface_emission_motion = {},
                         std::optional<HouseEntranceEnvironment> entrance = std::nullopt,
                         std::optional<ParkSkyAtmosphere> park_sky = std::nullopt,
                         const std::optional<ParkCloudState>& park_clouds = std::nullopt,
                         std::optional<SceneTone> scene_tone = std::nullopt,
                         const std::optional<VrMoonState>& moon = std::nullopt,
                         const std::optional<ParkProbeSkyState>& probe = std::nullopt,
                         const std::optional<ParkProbeSurfaceState>& probe_surface = std::nullopt,
                         const std::optional<ParkFacadeControls>& park_facade = std::nullopt,
                         std::span<const ParticleMaterialMotion> particle_material_motion = {},
                         const std::optional<RoomProbeFrame>& room_probe = std::nullopt,
                         const std::optional<IndoorLighting>& indoor_lighting = std::nullopt,
                         const std::optional<IndoorSurfaceEnvironment>& indoor_surface = std::nullopt,
                         const HomeRoomProbeScene* home_room_probe = nullptr,
                         const std::optional<ParkGroundLight>& ground_light = std::nullopt,
                         const std::optional<RoomShadeProjection>& room_shade = std::nullopt,
                         const RoomProbeScene* greenhouse_probe = nullptr,
                         const std::array<float, 4>& waterfall_flow = {},
                         const IndoorLocalLights* indoor_local_lights = nullptr,
                         const std::optional<OceanWaves>& ocean_waves = std::nullopt,
                         const PlantWindFrame* plant_wind = nullptr,
                         const std::optional<FieldGrassWind>& field_grass_wind = std::nullopt,
                         std::optional<CameraFilter> camera_filter = std::nullopt,
                         const MenuPreviewDraw* menu_preview = nullptr);
    // Render a viewport-covering HUD to the supplied viewer device without advancing the world passes.
    RenderReport render_opaque_hud(std::span<const Sprite> sprites);
    // After a successful frame on a supplied device, provides the renderer-owned
    // transfer source. In queue-ordered mode enqueue the copy on that same queue.
    // Finish reading the image before rendering another frame or destroying the renderer.
    VulkanSceneImage gpu_image() const;
    // Available once the most recent render submission has finished on a timestamp-capable queue.
    std::optional<double> completed_gpu_render_ms() const;
    std::optional<GpuRenderTiming> completed_gpu_timing() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace native_scene
