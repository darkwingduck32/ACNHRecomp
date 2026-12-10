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

inline bool append_streamed_minimap(U frame_id, const std::array<float, 4>& rectangle,
                                    std::vector<NativeSceneLiveSprite>& sprites) {
    const auto grid = native_field_grid::current_grid(frame_id);
    native_field_grid::Acres acres{};
    native_field_grid::Tiles tiles{};
    if (!grid || !native_field_grid::copy_layout(*grid, acres, tiles)) return false;
    native_scene::island_layout::Layout layout;
    static_assert(sizeof(layout.tiles) == sizeof(tiles) && sizeof(layout.acres) == sizeof(acres));
    std::memcpy(layout.tiles.data(), tiles.data(), sizeof(tiles));
    layout.acres = acres;
    try {
        static native_scene::island_layout::Mailbox publisher(_wgetenv(L"NX_NATIVE_SCENE_CHANNEL"), true);
        const auto revision = publisher.publish(layout);
        if (!revision) return false;
        NativeSceneLiveSprite sprite{native_scene::asset_channel::dynamic_bit | revision, {}, {0, 0, 1, 1},
                                     {1, 1, 1, 1}};
        std::ranges::copy(rectangle, sprite.rect);
        sprites.push_back(sprite);
        return true;
    } catch (const std::exception& error) {
        static const auto reported = std::fprintf(stderr, "live island layout: %s\n", error.what());
        (void)reported;
        return false;
    }
}

}  // namespace native_capture::live
