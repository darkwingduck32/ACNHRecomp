#pragma once

#include "../island_layout_channel.h"

namespace native_capture::live {

inline bool stream_minimap() {
    static const bool enabled = [] {
        const auto* value = std::getenv("NX_NATIVE_SCENE_STREAM_MINIMAP");
        const auto* channel = _wgetenv(L"NX_NATIVE_SCENE_CHANNEL");
        return value && std::string_view(value) == "1" && channel && *channel;
    }();
    return enabled;
}

inline bool stream_shoreline() {
    static const bool enabled = [] {
        const auto* value = std::getenv("NX_NATIVE_SCENE_STREAM_SHORELINE");
        const auto* channel = _wgetenv(L"NX_NATIVE_SCENE_CHANNEL");
        return value && std::string_view(value) == "1" && channel && *channel;
    }();
    return enabled;
}

inline uint32_t publish_island_layout(U frame_id) {
    const auto grid = native_field_grid::current_grid(frame_id);
    native_field_grid::Acres acres{};
    native_field_grid::Tiles tiles{};
    if (!grid || !native_field_grid::copy_layout(*grid, acres, tiles)) return 0;
    native_scene::island_layout::Layout layout;
    static_assert(sizeof(layout.tiles) == sizeof(tiles) && sizeof(layout.acres) == sizeof(acres));
    std::memcpy(layout.tiles.data(), tiles.data(), sizeof(tiles));
    layout.acres = acres;
#ifdef NX_COMPILED_NATIVE_LIVE_MINIMAP
    if (stream_minimap()) layout.infrastructure = native_minimap_live::infrastructure(frame_id);
#endif
    try {
        static native_scene::island_layout::Mailbox publisher(_wgetenv(L"NX_NATIVE_SCENE_CHANNEL"), true);
        return publisher.publish(layout);
    } catch (const std::exception& error) {
        static const auto reported = std::fprintf(stderr, "live island layout: %s\n", error.what());
        (void)reported;
        return 0;
    }
}

inline void append_streamed_minimap(uint32_t revision, uint32_t map_pos, const std::array<float, 4>& rectangle,
                                   std::vector<NativeSceneLiveSprite>& sprites) {
    NativeSceneLiveSprite sprite{native_scene::asset_channel::dynamic_bit | revision, {}, {0, 0, 1, 1},
                                 {1, 1, 1, 1}};
    std::ranges::copy(rectangle, sprite.rect);
    if (map_pos) std::ranges::copy(native_scene::minimap::window_uv(map_pos), sprite.uv);
    sprites.push_back(sprite);
}

#ifdef NX_COMPILED_NATIVE_LIVE_MINIMAP
inline void append_minimap_markers(const native_minimap_live::VisibleWindow& map,
                                   std::vector<NativeSceneLiveSprite>& sprites) {
    for (const auto& marker : map.markers) {
        NativeSceneLiveSprite sprite{native_scene::island_layout::minimap_icon_tag |
                                     native_scene::minimap::marker_texture(marker.icon, marker.type),
                                     {}, {0, 0, 1, 1}, {}};
        std::ranges::copy(marker.rectangle, sprite.rect);
        std::ranges::copy(marker.color, sprite.rgba);
        const float step = (marker.rectangle[2] - marker.rectangle[0]) / marker.repeats;
        for (uint32_t i = 0; i < marker.repeats; ++i) {
            sprite.rect[0] = marker.rectangle[0] + i * step;
            sprite.rect[2] = i + 1 == marker.repeats ? marker.rectangle[2] : marker.rectangle[0] + (i + 1) * step;
            sprites.push_back(sprite);
        }
    }
}
#endif

}  // namespace native_capture::live
