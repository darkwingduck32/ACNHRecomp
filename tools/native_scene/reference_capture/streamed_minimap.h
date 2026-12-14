#pragma once

#include "../island_layout_channel.h"
#include <atomic>
#ifdef NX_COMPILED_NATIVE_LIVE_MINIMAP
#include "native_full_map.h"
#endif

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

inline std::atomic<uint32_t> last_island_layout_revision{};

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
        const auto revision = publisher.publish(layout);
        if (revision) last_island_layout_revision.store(revision, std::memory_order_relaxed);
        return revision;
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

inline void append_full_island_map(uint32_t revision, const native_full_map::Sample& map,
                                   std::vector<NativeSceneLiveSprite>& sprites) {
    using namespace native_scene::minimap;
    using native_full_map::Bounds;
    using native_full_map::Picture;
    constexpr Bounds white{1, 1, 1, 1};
    const auto put = [&](uint32_t slot, const Bounds& rectangle, float alpha, Bounds uv,
                         const Bounds& tint = Bounds{1, 1, 1, 1}) {
        const Bounds visible{std::max(rectangle[0], 0.f), std::max(rectangle[1], 0.f),
                             std::min(rectangle[2], 1.f), std::min(rectangle[3], 1.f)};
        if (visible[0] >= visible[2] || visible[1] >= visible[3]) return;
        NativeSceneLiveSprite draw{slot, {}, {}, {tint[0], tint[1], tint[2], tint[3] * alpha}};
        for (size_t i = 0; i < visible.size(); ++i) {
            const auto axis = i % 2;
            draw.rect[i] = visible[i];
            draw.uv[i] = std::lerp(uv[axis], uv[axis + 2],
                (visible[i] - rectangle[axis]) / (rectangle[axis + 2] - rectangle[axis]));
        }
        sprites.push_back(draw);
    };
    constexpr Bounds uv{0, 0, 1, 1};
    const auto icon_tag = native_scene::island_layout::minimap_icon_tag;
    const auto art = [&](FullMapArt texture, Picture picture) {
        if (picture) put(icon_tag | uint32_t(texture), picture.rectangle, picture.alpha / 255.f, uv);
    };
    art(FullMapArt::background, map.background);
    for (const auto& motif : map.motifs) {
        if (!motif) continue;
        const auto& rect = motif.rectangle;
        const auto count = std::clamp(static_cast<unsigned>(std::lround((rect[2] - rect[0]) * 60.f)), 1u, 8u);
        for (unsigned i = 0; i < count; ++i) {
            auto tile = motif;
            tile.rectangle[0] = std::lerp(rect[0], rect[2], float(i) / count);
            tile.rectangle[2] = std::lerp(rect[0], rect[2], float(i + 1) / count);
            art(FullMapArt::sea_pattern, tile);
        }
    }
    put(native_scene::asset_channel::dynamic_bit | revision, map.map.rectangle, map.map.alpha / 255.f, full_map_window);
    for (size_t i = 0; i < map.marker_count; ++i) {
        const auto& marker = map.markers[i];
        put(icon_tag | (full_marker_offset + marker_texture(marker.icon, marker.type)),
            marker.rectangle, marker.alpha, uv);
    }
    art(FullMapArt::resident_panel, map.residents);
    namespace facility_atlas = native_scene::map_facility_atlas;
    uint32_t facility_art = 0, focused_facilities = 0;
    for (size_t i = 0; i < map.facilities.size(); ++i) {
        const auto& layers = map.facilities[i];
        for (const auto& layer : layers) {
            if (!layer.picture) continue;
            put(facility_atlas::texture, layer.picture.rectangle, layer.picture.alpha / 255.f,
                facility_atlas::uv(layer.art), layer.tint);
            if (layer.art < facility_atlas::illustrations) facility_art |= 1u << layer.art;
        }
        if (layers[native_full_map::facility_focus_outline].picture.alpha > 127) focused_facilities |= 1u << i;
    }
    if (facility_art)
        std::fprintf(stderr, "native scene full map facilities: frame %llu artwork %x focus %x\n",
                     static_cast<unsigned long long>(map.frame), facility_art, focused_facilities);
    art(FullMapArt::selected_place, map.selection);
#ifdef NX_NATIVE_FULL_MAP_TEXT
    const auto label = [&](const std::optional<native_full_map::Label>& value, float scale, Bounds ink) {
        if (!value) return;
        const auto& rect = value->pane.rectangle;
        const std::u16string_view text(value->text.data(), value->size);
        float width = 0;
        for (const char16_t code : text) width += native_dialogue::find_glyph(code).box[4] * scale;
        const auto x = (rect[0] + rect[2]) * 640.f - width / 2;
        const auto y = (rect[1] + rect[3]) * 360.f + 9.f * scale;
        ink[3] *= value->pane.alpha / 255.f;
        const auto begin = sprites.size();
        native_dialogue::label_sprites(sprites, text, x, x + width + 1.f, y, ink, scale);
        sprites.erase(std::remove_if(sprites.begin() + begin, sprites.end(), [](const NativeSceneLiveSprite& glyph) {
            return !std::ranges::all_of(glyph.rect, [](float c) { return c >= 0 && c <= 1; });
        }), sprites.end());
    };
    label(map.title, 1.05f, white);
    label(map.selected_place, .85f, {.22f, .18f, .14f, 1});
    for (const auto& line : map.grid) label(line, .65f, {.22f, .18f, .14f, 1});
#endif
    art(map.side_cursor ? FullMapArt::side_cursor : FullMapArt::cursor, map.cursor);
    std::fprintf(stderr, "native scene full island map: frame %llu revision %u markers %zu cursor %u\n",
                 static_cast<unsigned long long>(map.frame), revision, map.marker_count, unsigned(bool(map.cursor)));
}
#endif

}  // namespace native_capture::live
