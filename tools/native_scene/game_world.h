#pragma once

#include "game_asset.h"

#include <map>

namespace native_scene {

struct WorldTextureSource {
    std::string archive, name;
    auto operator<=>(const WorldTextureSource&) const = default;
};

struct WorldMaterial {
    std::optional<WorldTextureSource> color, opacity, gradient;
    std::optional<std::array<uint8_t, 3>> tint;
    char channel{};
    auto operator<=>(const WorldMaterial&) const = default;
};

enum class WorldFaces { front, back, both };

struct WorldMeshRecipe {
    std::string archive, model, shape;
    WorldMaterial material;
    std::vector<GameSkinBinding> bindings;
    std::optional<float> cutoff;
    WorldFaces faces{WorldFaces::front};
    bool foreground{}, blend{}, front_faces_only{};
};

WorldMeshRecipe read_world_recipe(std::string_view json);

// A decode batch shares decompressed archives and material textures across sections.
class GameWorldAssets {
public:
    explicit GameWorldAssets(const std::filesystem::path& romfs, bool park_surfaces = false, bool block_albedo = false)
        : romfs_(romfs), park_surfaces_(park_surfaces), block_albedo_(block_albedo) {}
    std::optional<rigid_bounds::Bounds> bounds(const WorldMeshRecipe& recipe);
    Scene decode(const WorldMeshRecipe& recipe);
    std::optional<Scene> waterfall(const GameAssetArchive& falls, std::string_view model, std::string_view shape);
    Scene decode_shadow_companions(const WorldMeshRecipe& recipe);

private:
    const GameAssetArchive& archive(const std::string& name);
    std::vector<Texture> textures(const WorldMaterial& material);

    std::filesystem::path romfs_;
    bool park_surfaces_, block_albedo_;
    std::map<std::string, GameAssetArchive> archives_;
    std::map<std::pair<WorldMaterial, bool>, std::vector<Texture>> materials_;
};

}  // namespace native_scene
