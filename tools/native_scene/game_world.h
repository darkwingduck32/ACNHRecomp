#pragma once

#include "game_asset.h"

#include <future>
#include <list>
#include <map>
#include <mutex>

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

// A live viewer shares immutable ROMFS archives across its asset workers.
class GameArchiveCache {
public:
    struct Stats {
        size_t opens{}, hits{}, retained_bytes{};
    };

    explicit GameArchiveCache(std::filesystem::path romfs, size_t capacity = 64ull << 20)
        : romfs_(std::move(romfs)), capacity_(capacity) {}
    GameAssetArchive open(std::string_view name, uint32_t* preloaded_from = nullptr);
    size_t preload(std::string_view name, uint32_t source);
    Stats stats() const;

private:
    struct ReadyArchive {
        std::string name;
        GameAssetArchive archive;
        uint32_t preloaded_from{};
    };
    struct PendingArchive {
        std::shared_future<GameAssetArchive> ready;
        uint32_t preload_source{};
    };
    struct Lookup {
        GameAssetArchive archive;
        uint32_t preloaded_from{};
        bool retained{};
    };

    Lookup lookup(std::string_view name, uint32_t preload_source);

    const std::filesystem::path romfs_;
    const size_t capacity_;
    mutable std::mutex mutex_;
    Stats stats_;
    std::list<ReadyArchive> ready_;
    std::map<std::string, PendingArchive, std::less<>> pending_;
};

// A decode batch shares decompressed archives and material textures across sections.
class GameWorldAssets {
public:
    explicit GameWorldAssets(const std::filesystem::path& romfs, bool park_surfaces = false, bool block_albedo = false)
        : romfs_(romfs), park_surfaces_(park_surfaces), block_albedo_(block_albedo) {}
    explicit GameWorldAssets(GameArchiveCache& cache, bool park_surfaces = false, bool block_albedo = false)
        : cache_(&cache), park_surfaces_(park_surfaces), block_albedo_(block_albedo) {}
    std::optional<rigid_bounds::Bounds> bounds(const WorldMeshRecipe& recipe);
    Scene decode(const WorldMeshRecipe& recipe);
    std::optional<Scene> waterfall(const GameAssetArchive& falls, std::string_view model, std::string_view shape);
    std::optional<Scene> riverbed(const GameAssetArchive& rivers, std::string_view model, std::string_view shape);
    Scene decode_shadow_companions(const WorldMeshRecipe& recipe);

private:
    const GameAssetArchive& archive(const std::string& name);
    std::vector<Texture> textures(const WorldMaterial& material);

    std::filesystem::path romfs_;
    GameArchiveCache* cache_{};
    bool park_surfaces_, block_albedo_;
    std::map<std::string, GameAssetArchive> archives_;
    std::map<std::pair<WorldMaterial, bool>, std::vector<Texture>> materials_;
};

}  // namespace native_scene
