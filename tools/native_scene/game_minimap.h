#pragma once

#include "game_asset.h"
#include "minimap_infrastructure.h"

namespace native_scene {

using MinimapTiles = std::array<uint16_t, 112 * 96 * 7>;

struct MinimapMarkers {
    Texture texture;
    std::vector<std::array<float, 4>> uv;
    bool opaque_full_map_background{};
};

class GameMinimap {
public:
    explicit GameMinimap(const std::filesystem::path& romfs);
    ~GameMinimap();

    Texture compose(const MinimapTiles& tiles, const ShorelineAcres& acres, const minimap::Infrastructure& structures,
                    std::stop_token stop = {});
    Texture compose_atlas(const MinimapTiles& tiles, const ShorelineAcres& acres,
                          const minimap::Infrastructure& structures, std::stop_token stop = {});
    const MinimapMarkers& markers();

private:
    Texture compose(const MinimapTiles& tiles, const ShorelineAcres& acres, const minimap::Infrastructure& structures,
                    bool atlas, std::stop_token stop);
    struct Resources;
    std::unique_ptr<Resources> resources_;
};

}  // namespace native_scene
