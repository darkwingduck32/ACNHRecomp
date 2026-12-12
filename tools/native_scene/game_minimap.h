#pragma once

#include "game_asset.h"
#include "minimap_infrastructure.h"

namespace native_scene {

using MinimapTiles = std::array<uint16_t, 112 * 96 * 7>;

struct MinimapMarkers {
    Texture texture;
    std::vector<std::array<float, 4>> uv;
};

class GameMinimap {
public:
    explicit GameMinimap(const std::filesystem::path& romfs);
    ~GameMinimap();

    Texture compose(const MinimapTiles& tiles, const ShorelineAcres& acres, const minimap::Infrastructure& structures,
                    std::stop_token stop = {});
    const MinimapMarkers& markers();

private:
    struct Resources;
    std::unique_ptr<Resources> resources_;
};

}  // namespace native_scene
