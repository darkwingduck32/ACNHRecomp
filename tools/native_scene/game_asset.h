#pragma once

#include "animated_texture_binding.h"
#include "home_room_probe_scene.h"
#include "rigid_bounds.h"
#include "snapshot.h"
#include "room_probe_visibility.h"
#include "sky_capture/room_probe_window_asset.h"
#include "sky_capture/room_probe_soil_road.h"
#include "sky_capture/room_probe_cliff_fringe.h"
#include "sky_capture/room_probe_grass_asset.h"
#include "sky_capture/room_probe_grass_xlu.h"
#include "sky_capture/room_probe_proc_grass_asset.h"
#include "sky_capture/room_probe_opaque_asset.h"
#include "room_probe.h"
#include "texture_srt.h"
#include "sky_capture/park_cloud_asset.h"
#include "sky_capture/probe_terrain_asset.h"
#include "sky_capture/vr_moon_asset.h"

#include <compare>
#include <filesystem>
#include <functional>
#include <memory>
#include <set>
#include <stop_token>
#include <string>
#include <string_view>
#include <unordered_map>

namespace native_scene {

struct GameSkinBinding {
    uint32_t bone;
    BoneMatrix inverse;
};

struct GameMaterialVariant {
    std::string_view archive;
    uint64_t fingerprint{};
};

struct GameSkinnedPoint {
    std::array<float, 3> position;
    SkinInfluence skin;
};

struct DecodedGameModel {
    Scene scene;
    std::vector<GameSkinBinding> bindings;
    std::array<std::string, 2> variants;
    int32_t attachment{};
    int32_t fishing_float_bone{-1};
    std::optional<GameSkinnedPoint> fishing_rod_tip;
};

struct ParkSurfaceInputs {
    Mesh basis;
    Texture normal, mix;
    uint32_t roughness_channel;
    bool flip_backface_normal;
};

struct HomeRoomProbeSurfaceKey {
    std::string model, finish;
    uint32_t shape{};
    std::array<uint16_t, 2> room_size{};
    // The selected map for floor and ceiling surfaces is independent of the layout dimensions.
    HomeRoomProbeFloorAo floor_ao{};

    auto operator<=>(const HomeRoomProbeSurfaceKey&) const = default;
};

struct HomeRoomProbeBlockMap {
    uint32_t width, height;
    // Untiled BC4 UNORM blocks, including the base level. The original view broadcasts red.
    std::vector<std::vector<uint8_t>> mips;
    bool clamp_v;  // U repeats and filtering uses the authored 4x anisotropy.
};

struct HomeRoomProbeMaterial {
    float inside_ao_multiply_intensity;
    float ibl_const_albedo_brightness;
    float material_indirect_scale;
    float const_float0, const_float1;
    std::array<float, 2> indirect_scale;
    std::array<float, 4> const_color0, const_color1;
    TextureSrt tex_srt2;
};

struct HomeRoomProbeSurface {
    Mesh mesh;
    std::array<Texture, 3> maps;  // Albedo, signed normal, RGB mix.
    HomeRoomProbeMaterial material;
    // Raw UV0 is shared by the base and occlusion lanes. Each needs evaluated Mat rows from the room pass.
    HomeRoomProbeBlockMap occlusion;
    std::optional<HomeRoomProbeBlockMap> floor_gradation, wall_height;
};

enum class HomeRoomProbeShellProfile : uint8_t {
    ceiling, entrance_ceiling, landing, window_frame, window_glass, curtain, stairs, environment
};

struct HomeRoomProbeShellKey {
    HomeRoomProbeSurfaceKey section;
    std::string ceiling_finish;

    auto operator<=>(const HomeRoomProbeShellKey&) const = default;
};

struct HomeRoomProbeShellSource {
    HomeRoomProbeShellProfile profile;
    Mesh mesh;
    std::array<Texture, 3> maps;
    std::optional<HomeRoomProbeBlockMap> occlusion, opacity;
    std::vector<std::array<float, 2>> secondary_texcoords;
    std::vector<std::array<float, 4>> vertex_colors;
    std::vector<GameSkinBinding> bindings;
    HomeRoomProbeMaterial material;
    std::array<TextureSrt, 2> tex_srt0_and_1;
    float dielectric_f0, roughness;
};

struct HomeRoomProbeEnvironmentSource {
    Mesh mesh;
    std::vector<std::pair<uint8_t, Texture>> images;  // Original RoomMdlEnv table indices.
};

class GameItemResources {
public:
    explicit GameItemResources(const std::filesystem::path& romfs);
    std::string_view name(uint32_t item) const;

private:
    std::unordered_map<uint16_t, std::string> names_;
};

class GameMuseumExhibits {
public:
    explicit GameMuseumExhibits(const std::filesystem::path& romfs);
    bool contains(std::string_view model) const { return models_.contains(model); }

private:
    std::set<std::string, std::less<>> models_;
};

struct GameRoadModel {
    std::string name;
    std::string_view family;
};

class GameRoadResources {
public:
    explicit GameRoadResources(const std::filesystem::path& romfs);
    std::string_view name(uint16_t selector) const;
    std::optional<GameRoadModel> find_model(uint32_t key) const;
    GameRoadModel model(uint32_t key) const;

private:
    std::unordered_map<uint16_t, std::string> names_;
};

struct GameLayoutPane {
    std::array<float, 2> position, extent;
    uint8_t origin;
};

struct RoadPickerArtwork {
    Texture panel, tile_mask, permit_base, locked_dot, cursor, label_cap, label_beak, guide_cap;
    std::array<Texture, 12> icons;
    std::array<Texture, 2> gradients, occlusion;
};

RoadPickerArtwork read_road_picker_artwork(const std::filesystem::path& romfs);

struct NookPhoneArtwork {
    Texture shell, app_base, cursor, badge, signal, battery, dot;
    std::vector<Texture> icons;
};

NookPhoneArtwork read_nook_phone_artwork(const std::filesystem::path& romfs, std::span<const std::string_view> icons);
void paint_nook_phone_wipe_artwork(const std::filesystem::path& romfs, Texture& atlas);

struct PocketArtwork {
    std::array<Texture, 3> panels;
    Texture slot, equipped, cursor, action_panel;
    Texture wallet_base, wallet_icon;
    Texture clothing_base, clothing_icon, item_balloon;
};

PocketArtwork read_pocket_artwork(const std::filesystem::path& romfs);

Texture read_indoor_projection_texture(const std::filesystem::path& romfs);
Texture read_reaction_wheel_atlas(const std::filesystem::path& romfs);
Texture read_reaction_list_atlas(const std::filesystem::path& romfs);
Texture read_diy_recipe_atlas(const std::filesystem::path& romfs);
Texture read_critterpedia_atlas(const std::filesystem::path& romfs);
Texture read_passport_atlas(const std::filesystem::path& romfs);
Texture read_software_keyboard_atlas(const std::filesystem::path& romfs);
Texture read_nook_miles_atlas(const std::filesystem::path& romfs);
Texture read_map_facility_atlas(const std::filesystem::path& romfs);
Texture read_camera_guide_atlas(const std::filesystem::path& romfs);
Texture read_camera_filter_atlas(const std::filesystem::path& romfs);
Texture read_tool_ring_atlas(const std::filesystem::path& romfs);
Texture read_home_storage_atlas(const std::filesystem::path& romfs);
Texture read_wardrobe_atlas(const std::filesystem::path& romfs);
Texture read_diy_recipe_thumbnail(const std::filesystem::path& romfs, std::string_view archive);

enum class GameLayoutArt {
    picture, frame, bridge_cap, bell, sea_pattern, minimap_marker, clock_mask, dialogue_mask,
    full_map_picture, full_map_marker
};

std::vector<uint8_t> read_bell_number_font(const std::filesystem::path& romfs);
std::vector<uint8_t> read_dialogue_font(const std::filesystem::path& romfs);
std::vector<uint8_t> read_button_guide_font(const std::filesystem::path& romfs);

class GameLayout {
public:
    GameLayout(const std::filesystem::path& romfs, std::string_view name);
    GameLayoutPane pane(std::string_view name) const;
    Texture art(std::string_view pane, GameLayoutArt kind = GameLayoutArt::picture, uint32_t type = 0) const;
    void paint_camera_filter_plates(Texture& atlas) const;

private:
    struct Archive;
    std::shared_ptr<const Archive> archive_;
};

struct ResidentExpression {
    Scene scene;
    std::string texture_archive;
};

struct ResidentExpressionBinding {
    std::string expression;
    uint64_t albedo, mix, normal;
};

class GameReactionArchive {
public:
    explicit GameReactionArchive(const std::filesystem::path& romfs);
    Scene decode(std::string_view model, uint32_t item, uint64_t texture);
    Scene flame(std::string_view name);

private:
    struct Archive;
    std::shared_ptr<Archive> archive_;
};

struct ClothingDisplay {
    Scene scene;
    std::string texture_archive;
};

enum class ActorAssetKind { body, outfit, attachment };

struct ActorAssetRequest {
    ActorAssetKind kind;
    uint32_t bones, shape;
    uint64_t color_binding{}, opacity_binding{};
    std::span<const std::string> opened_outfits;
    bool block_albedo{};
    bool park_surfaces{};
};

struct DecodedActorSection {
    DecodedGameModel model;
    std::string material, albedo, texture_archive;
};

// Reads original game archives. Each immutable archive can serve multiple
// concurrent requests for sections of the same model.
class GameAssetArchive {
public:
    GameAssetArchive(const std::filesystem::path& romfs, std::string_view archive);

    size_t storage_bytes() const;
    Mesh mesh(std::string_view model, std::string_view shape, bool texcoords) const;
    std::optional<Mesh> field_grass(std::string_view model, std::string_view shape) const;
    std::optional<Scene> waterfall(std::string_view model, std::string_view shape,
                                   const GameAssetArchive& field) const;
    std::optional<Scene> riverbed(std::string_view model, std::string_view shape,
                                 const GameAssetArchive& field) const;
    // Local positions for a root-attached unskinned shape, without material or index decoding.
    std::optional<rigid_bounds::Bounds> mesh_bounds(std::string_view model, std::string_view shape) const;
    std::optional<RoomProbeProxySource> room_probe_proxy(RoomProbeProxyId id) const;
    // BlackVR is an opaque depth-read-only writer outside the Fish2 proxy roster.
    std::optional<RoomProbeProxySource> room_probe_black_vr() const;
    std::optional<HomeRoomProbeSurface> home_room_probe_surface(const HomeRoomProbeSurfaceKey& key,
                                                               const GameAssetArchive& finish,
                                                               const GameAssetArchive& shared_textures) const;
    std::optional<RoomProbeWindowAsset> room_probe_windows(const GameAssetArchive& shared) const;
    std::optional<RoomProbeSubmeshes> room_probe_submeshes(std::string_view model, uint32_t ordinal,
                                                         uint32_t lod) const;
    using ArchiveLookup = std::function<GameAssetArchive(std::string_view)>;
    using RoomProbeArchiveLookup = ArchiveLookup;
    std::optional<RoomProbeGrassSource> room_probe_grass(std::string_view model, uint32_t ordinal,
        const RoomProbeArchiveLookup& lookup = {}) const;
    std::optional<RoomProbeProcGrassSource> room_probe_proc_grass(std::string_view model, uint32_t ordinal,
                                                               const RoomProbeArchiveLookup& lookup = {}) const;
    std::optional<RoomProbeSoilRoadSource> room_probe_soil_road(std::string_view model, uint32_t ordinal,
        const RoomProbeArchiveLookup& lookup = {}) const;
    std::optional<RoomProbeCliffFringeSource> room_probe_cliff_fringe(std::string_view model, uint32_t ordinal,
        const RoomProbeArchiveLookup& lookup = {}) const;
    std::optional<RoomProbeGrassXluSource> room_probe_grass_xlu(std::string_view model, uint32_t ordinal,
        const RoomProbeArchiveLookup& lookup = {}) const;
    std::optional<RoomProbeOpaqueSource> room_probe_opaque(std::string_view model, uint32_t ordinal,
        std::optional<RoomProbeOpaqueProfile> requested = {}, const RoomProbeArchiveLookup& lookup = {}) const;
    std::optional<HomeRoomProbeShellSource> home_room_probe_shell(const HomeRoomProbeShellKey& key,
                                                                const GameAssetArchive* shared_textures = nullptr,
                                                                const GameAssetArchive* finish = nullptr,
                                                                const GameAssetArchive* ceiling_finish = nullptr) const;
    ParkCloudAsset park_clouds() const;
    InlandRiverSurface inland_river_surface() const;
    VrMoonAsset vr_moon() const;
    ProbeTerrainAsset probe_terrain(const GameAssetArchive& field) const;
    std::optional<ParkSurfaceInputs> park_surface_inputs(std::string_view model, std::string_view shape) const;
    Scene house_exterior(std::string_view model, uint32_t bones, uint32_t attachment,
                         bool park_surfaces = false) const;
    Scene house_snow(std::string_view model) const;
    Scene winter_plant(std::string_view model) const;
    Scene rooted_crop(std::string_view model) const;
    Scene fence_snow(std::string_view model) const;
    std::optional<DecodedGameModel> house_curtain(std::string_view model, uint32_t bones) const;
    Scene road_surface(const GameRoadModel& road, const GameAssetArchive& field) const;
    Scene ground_design(std::span<const uint8_t> pixels) const;
    Scene countdown_section(uint32_t shape, std::string_view locale) const;
    Scene environment_backdrop(const GameAssetArchive& images, uint32_t binding) const;
    std::optional<HomeRoomProbeEnvironmentSource> home_room_probe_environment(uint32_t binding) const;
    uint64_t television_program_signature(uint32_t frames) const;
    std::vector<AnimatedTextureBinding> animated_texture_bindings(std::string_view model, uint32_t shape) const;
    std::optional<Texture> animated_texture(std::string_view model, const AnimatedTextureBinding& binding) const;
    std::optional<DecodedGameModel> television(const GameAssetArchive& program, uint32_t frames,
                                                uint32_t bones, GameMaterialVariant body) const;
    DecodedGameModel island_flag(uint32_t bones, std::span<const uint8_t> pixels) const;
    Scene design_easel(uint32_t shapes, std::span<const uint8_t> pixels) const;
    std::optional<DecodedGameModel> room_surface(std::string_view model, uint32_t bones, uint32_t shape,
                                                 std::string_view finish, bool park_surfaces = false,
                                                 const ArchiveLookup& lookup = {}) const;
    std::optional<DecodedGameModel> furniture(std::string_view model, uint32_t bones, GameMaterialVariant body,
                                              GameMaterialVariant fabric, bool park_surfaces = false,
                                              const ArchiveLookup& lookup = {}) const;
    std::optional<DecodedGameModel> field_model(std::string_view model, uint32_t bones, GameMaterialVariant body,
                                                GameMaterialVariant fabric, uint32_t shape_mask = 0,
                                                bool park_surfaces = false, bool greenhouse_grass = false,
                                                bool block_albedo = false) const;
    std::optional<DecodedGameModel> museum_exhibit(const GameMuseumExhibits& exhibits, std::string_view model,
                                                  uint32_t bones, uint32_t shape_mask) const;
    std::optional<DecodedGameModel> localized_sign(std::string_view model, uint32_t bones, uint32_t shape,
                                                  GameMaterialVariant locale) const;
    std::optional<DecodedGameModel> held_tool(std::string_view model, uint32_t bones, uint16_t shape_mask,
                                             uint64_t body, uint64_t fabric, bool park_surfaces = false,
                                             const ArchiveLookup& lookup = {}) const;
    std::optional<DecodedGameModel> wearable(std::string_view model, uint32_t bones,
                                             std::string_view hair_color, bool park_surfaces = false) const;
    DecodedGameModel resident_hair(uint32_t bones, uint32_t coverage, std::string_view hair_color,
                                   std::string_view scalp_colors) const;
    std::optional<DecodedGameModel> garment(std::string_view model, uint32_t bones, std::string_view material,
                                            std::string_view texture_archive, std::span<const uint8_t> design = {},
                                            bool park_surfaces = false, const ArchiveLookup& lookup = {}) const;
    std::optional<ResidentExpression> resident_expression(std::string_view expression, uint32_t selectors,
                                                          std::string_view observed_archive, uint64_t albedo_binding,
                                                          uint64_t mix_binding, uint64_t normal_binding = 0,
                                                          const ArchiveLookup& lookup = {}) const;
    std::vector<ResidentExpressionBinding> resident_expression_bindings(bool eye, bool signed_normals = false) const;
    std::optional<Scene> resident_expression_from(const GameAssetArchive& textures, std::string_view expression,
                                                   uint32_t selectors, uint64_t albedo, uint64_t mix,
                                                   uint64_t normal = 0) const;
    Scene resident_skin(uint32_t selector) const;
    Scene resident_socks(uint32_t skin, std::string_view texture_archive, const ArchiveLookup& lookup = {}) const;
    Scene resident_face_paint(std::span<const uint8_t> pixels) const;
    Scene resident_detail(std::string_view shape, uint32_t selector, std::string_view skin_color,
                          std::string_view cheek_color) const;
    std::optional<ClothingDisplay> clothing_display(std::string_view material, uint32_t shape_mask,
                                                     uint64_t color_binding, uint64_t opacity_binding,
                                                     std::span<const std::string> opened_outfits) const;
    std::optional<DecodedActorSection> actor_section(const ActorAssetRequest& request) const;
    std::vector<std::array<uint64_t, 2>> actor_expression_bindings(uint32_t bones, uint32_t shape) const;

private:
    std::array<Texture, 4> park_grass_textures(const RoomProbeArchiveLookup& lookup, bool include_mix = true) const;
    friend class GameShoreline;
    friend class GameWorldAssets;
    enum class ModelUse { furniture, tool, wearable };
    struct Assembly {
        ModelUse use;
        uint16_t mask{};
        GameMaterialVariant body{}, fabric{};
        std::string_view hair_color{};
        bool park_surfaces{};
    };
    struct FieldSign {
        uint32_t shape;
        std::string_view albedo;
        const GameAssetArchive& resource;
    };
    std::optional<DecodedGameModel> assemble_field(std::string_view model, uint32_t bones,
                                                   GameMaterialVariant body, GameMaterialVariant fabric,
                                                   const FieldSign* sign, uint32_t shape_mask = 0,
                                                   bool park_surfaces = false, bool greenhouse_grass = false,
                                                   bool block_albedo = false) const;
    std::optional<DecodedGameModel> assemble_model(std::string_view model, uint32_t bones,
                                                  const Assembly& assembly, const ArchiveLookup& lookup = {}) const;
    std::optional<GameAssetArchive> select_variant(GameMaterialVariant request, std::string_view tag,
                                                  bool first_match, const ArchiveLookup& lookup = {}) const;
    bool matches_outfit(std::string_view color, std::string_view opacity,
                        uint64_t color_binding, uint64_t opacity_binding) const;
    std::optional<GameAssetArchive> find_outfit_archive(std::span<const std::string> opened, std::string_view prefix,
                                                       std::string_view color, std::string_view opacity,
                                                       uint64_t color_binding, uint64_t opacity_binding,
                                                       std::string_view species = {}) const;
    void attach_park_surface(Scene& scene, Mesh& mesh, std::string_view model, std::string_view shape,
                             std::string_view albedo, const GameAssetArchive* body_remake = nullptr,
                             const GameAssetArchive* fabric_remake = nullptr) const;
    std::optional<Texture> texture(std::string_view name, bool mask = false) const;
    bool matches_texture(std::string_view name, uint64_t fingerprint) const;
    struct Archive;
    std::shared_ptr<const Archive> archive_;
};

using ShorelineAcres = std::array<uint16_t, 9 * 8>;

struct MinimapCoast {
    Scene scene;
    std::vector<std::array<uint8_t, 4>> materials;  // RGB and coplanar priority, indexed by mesh
    std::array<bool, std::tuple_size_v<ShorelineAcres>> sea{};
};

class GameShoreline {
public:
    explicit GameShoreline(const std::filesystem::path& romfs);
    Scene compose(const ShorelineAcres& acres, std::stop_token stop = {}) const;
    MinimapCoast minimap(const ShorelineAcres& acres, std::stop_token stop = {}) const;

private:
    Scene compose(const ShorelineAcres& acres, std::stop_token stop, MinimapCoast* map) const;
    GameAssetArchive field_;
    std::unordered_map<uint16_t, std::string> parts_;
};

}  // namespace native_scene
