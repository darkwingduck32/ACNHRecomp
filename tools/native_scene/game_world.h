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
    explicit GameWorldAssets(const std::filesystem::path& romfs) : romfs_(romfs) {}
    Scene decode(const WorldMeshRecipe& recipe);

private:
    const GameAssetArchive& archive(const std::string& name);
    std::vector<Texture> textures(const WorldMaterial& material);

    std::filesystem::path romfs_;
    std::map<std::string, GameAssetArchive> archives_;
    std::map<WorldMaterial, std::vector<Texture>> materials_;
};

}  // namespace native_scene
