#pragma once

#include "home_storage_atlas.h"
#include "native_menu_art.h"
#include "native_road_picker.h"

namespace native_home_storage {

using namespace native_road_picker;
namespace art = native_scene::home_storage_atlas;

struct Tile {
    Bounds bounds{};
    Bounds rgba{};
    uint32_t texture{};
    art::Cell cell{};
};

struct Caption {
    Text text;
    uint8_t opacity{};
};

struct Grid {
    U frame{};
    std::vector<Tile> items;
    std::vector<Caption> quantities;
    Tile cursor, name_anchor, action_panel;
    Caption item_name, action;
};

struct Chrome {
    Tile base, header, category_back, counter, scroll_track, scroll_thumb;
    std::array<Tile, art::category_names.size()> categories;
    Caption category, count, capacity;
};

struct Screen {
    U root{}, base_frame{};
    Chrome chrome;
    std::array<Grid, 4> grids;
};

inline std::mutex mutex;
inline Screen screen;

inline std::string_view picture_name(U texture, std::array<char, 72>& name) {
    const auto record = texture ? read<U>(texture + 0x10) : 0;
    if (read<uint32_t>(record) != 0x49545242) return {};
    const auto address = read<U>(record + 0x60);
    const auto count = read<uint16_t>(address);
    if (!count || count >= name.size() || !read_metadata(name.data(), address + 2, count)) return {};
    return {name.data(), count};
}

inline Bounds tint(uint32_t rgb, uint8_t opacity) {
    Bounds color{0, 0, 0, opacity / 255.f};
    for (unsigned i = 0; i < 3; ++i) {
        const float value = float(rgb >> (8 * i) & 255) / 255.f;
        color[i] = value <= .0031308f ? value * 12.92f : 1.055f * std::pow(value, 1.f / 2.4f) - .055f;
    }
    return color;
}

inline void observe(U pane) {
    const U frame = native_capture::frame();
    if (!pane || !observing(frame)) return;
    const auto field = pane_name(pane);
    const auto name = field.name();
    const bool picture = name == "P_Base_00" || name == "P_Header_00" || name == "P_Icon_00" ||
        name == "P_Line_00" || name == "P_BaseInv_00" || name == "P_Base_01" ||
        name == "P_Cap_00" || name == "P_Cursor_00" || name == "P_Side_00";
    const bool window = name == "W_CategoryBase_00" || name == "W_ScrollBar_00" ||
        name == "W_SlideButton_01" || name == "W_Base_00";
    const bool text = name == "T_Num_00" || name == "T_TotalNum_00" || name == "T_Category_00" ||
        name == "T_Name_00" || name == "T_Text_01";
    if (!picture && !window && !text) return;

    const auto opacity = read<uint8_t>(pane + 0x5a);
    if (!opacity || !(read<uint8_t>(pane + 0x58) & 1)) return;
    bool list = false, category = false, counter = false, balloon = false, cursor = false, action = false;
    U root = pane;
    for (unsigned depth = 0; root && depth < 19; ++depth, root = parent(root)) {
        if (!(read<uint8_t>(root + 0x58) & 1)) return;
        const auto description = pane_name(root);
        const auto tag = description.name();
        list |= tag == "L_BtnList_00";
        category |= tag == "N_Category_02";
        counter |= tag == "N_Num_00";
        balloon |= tag == "L_ItemBalloon_00";
        cursor |= tag == "N_Select_00" || tag == "L_Cursor_00";
        action |= tag == "N_TypeH_00";
        if (tag == "RootPane" && !parent(root)) break;
    }
    if (!root) return;
    const auto bounds = solved_bounds(pane);
    if (!bounds) return;
    const auto material = picture ? read<U>(pane + 0xd8) : 0;
    const auto rgb = material ? read<uint32_t>(material + 0xc) & 0xffffff : 0xffffff;
    if (!list && !category && !counter && !balloon && !cursor && !action && name != "P_Header_00" &&
        name != "W_ScrollBar_00" && name != "W_SlideButton_01" &&
        !(name == "P_Base_00" && rgb == 0xb7e5e8 && (*bounds)[2] - (*bounds)[0] > .99f)) return;
    const auto maps = material ? read<uint32_t>(material + 0x14) & 3 : 0;
    const auto info = maps ? native_menu_art::picture_texture(pane, maps) : 0;
    std::array<char, 72> artwork{};
    const auto asset = picture_name(info, artwork);
    const auto bound_icon = name == "P_Icon_00" && list ? native_menu_art::dynamic_icon(info) : 0;
    const auto label = text ? read_text(pane, *bounds) : Text{};
    const auto tile = [&](art::Cell cell) {
        return Tile{*bounds, tint(rgb, opacity), art::texture, cell};
    };
    const bool base = name == "P_Base_00" && asset == "White_00^r" && rgb == 0xb7e5e8 &&
        (*bounds)[2] - (*bounds)[0] > .99f && (*bounds)[3] - (*bounds)[1] > .99f;

    std::lock_guard lock(mutex);
    if (base) {
        if (screen.root != root || frame > screen.base_frame + screen.grids.size()) {
            screen = Screen{};
            screen.root = root;
        }
        screen.chrome.base = tile(art::paper);
        screen.base_frame = frame;
        return;
    }
    if (!screen.root || frame < screen.base_frame || frame > screen.base_frame + screen.grids.size()) return;
    const bool shared_cursor = cursor && (name == "P_Cursor_00" || name == "P_Side_00");
    const bool action_label = action && name == "T_Text_01" && label.size;
    const bool action_panel = action && name == "W_Base_00";
    if (screen.root != root && !shared_cursor && !action_label && !action_panel) return;

    auto& grid = screen.grids[frame % screen.grids.size()];
    if (grid.frame != frame) {
        grid.frame = frame;
        grid.items.clear();
        grid.quantities.clear();
        grid.cursor = grid.name_anchor = grid.action_panel = {};
        grid.item_name = grid.action = {};
    }
    if (list) {
        if (name == "P_Icon_00" && (bound_icon || maps == 2)) {
            const auto key = bound_icon ? bound_icon : native_menu_art::pocket_icon(pane);
            if (key && grid.items.size() < 144) grid.items.push_back({*bounds, tint(0xffffff, opacity), key, {}});
        } else if ((name == "P_BaseInv_00" || name == "P_Line_00") && grid.items.size() < 144) {
            grid.items.push_back(tile(name == "P_BaseInv_00" ? art::empty : art::separator));
        } else if (name == "T_Num_00" && label.size && grid.quantities.size() < 72) {
            grid.quantities.push_back({label, opacity});
        }
    } else if (name == "P_Header_00" && asset == "StorageHeader^w") screen.chrome.header = tile(art::header);
    else if (name == "W_CategoryBase_00" && category) screen.chrome.category_back = tile(art::category_center);
    else if (name == "P_Icon_00" && category) {
        const auto found = std::ranges::find(art::category_names, asset);
        if (found != art::category_names.end()) {
            const auto index = unsigned(found - art::category_names.begin());
            screen.chrome.categories[index] = tile(art::category(index));
        }
    } else if (name == "T_Category_00" && category && label.size) screen.chrome.category = {label, opacity};
    else if (name == "P_Base_01" && counter) screen.chrome.counter = tile(art::counter);
    else if (name == "T_Num_00" && counter && label.size) screen.chrome.count = {label, opacity};
    else if (name == "T_TotalNum_00" && counter && label.size) screen.chrome.capacity = {label, opacity};
    else if (name == "W_ScrollBar_00") screen.chrome.scroll_track = tile(art::scroll_track);
    else if (name == "W_SlideButton_01") screen.chrome.scroll_thumb = tile(art::scroll_thumb);
    else if (name == "P_Cap_00" && balloon) grid.name_anchor = tile(art::label);
    else if (name == "T_Name_00" && balloon && label.size) grid.item_name = {label, opacity};
    else if (shared_cursor) grid.cursor = tile(art::cursor);
    else if (action_label) grid.action = {label, opacity};
    else if (action_panel) grid.action_panel = tile(art::category_center);
}

inline void draw(std::vector<NativeSceneLiveSprite>& sprites, Tile tile) {
    if (!tile.texture || tile.rgba[3] <= 0.f) return;
    Bounds uv = tile.texture == art::texture ? art::uv(tile.cell) : Bounds{0, 0, 1, 1};
    for (unsigned axis = 0; axis < 2; ++axis) {
        const auto first = tile.bounds[axis], last = tile.bounds[axis + 2];
        if (first >= last || last <= 0.f || first >= 1.f) return;
        const auto u = uv[axis], v = uv[axis + 2];
        tile.bounds[axis] = std::max(first, 0.f);
        tile.bounds[axis + 2] = std::min(last, 1.f);
        uv[axis] = std::lerp(u, v, (tile.bounds[axis] - first) / (last - first));
        uv[axis + 2] = std::lerp(u, v, (tile.bounds[axis + 2] - first) / (last - first));
    }
    NativeSceneLiveSprite sprite{tile.texture};
    std::ranges::copy(tile.bounds, sprite.rect);
    std::ranges::copy(uv, sprite.uv);
    std::ranges::copy(tile.rgba, sprite.rgba);
    sprites.push_back(sprite);
}

inline void draw_text(std::vector<NativeSceneLiveSprite>& sprites, const Caption& caption, Bounds ink, float limit = .9f) {
    if (!caption.text.size || !caption.opacity) return;
    const auto& box = caption.text.bounds;
    float width = 0.f;
    for (auto c : caption.text.view()) width += native_dialogue::find_glyph(c).box[4];
    if (width <= 0.f) return;
    const float middle = (box[0] + box[2]) * 640.f;
    const float baseline = (box[1] + box[3]) * 360.f + 9.f;
    const float scale = std::clamp((box[2] - box[0]) * 1280.f / (width + 1.f), 0.f, limit);
    const float left = middle - width * scale * .5f;
    if (scale <= 0.f || left < 0.f || baseline < 20.f || baseline > 715.f || middle * 2.f - left >= 1280.f) return;
    ink[3] *= caption.opacity / 255.f;
    native_dialogue::label_sprites(sprites, caption.text.view(), left, middle * 2.f - left + 1.f, baseline, ink, scale);
}

inline void append(U frame, std::vector<NativeSceneLiveSprite>& sprites) {
    if (!observing(frame)) return;
    Chrome current;
    Grid grid;
    {
        std::lock_guard lock(mutex);
        if (!screen.root || frame < screen.base_frame || frame - screen.base_frame >= screen.grids.size()) return;
        current = screen.chrome;
        const auto& observed = screen.grids[frame % screen.grids.size()];
        if (observed.frame == frame) grid = observed;
    }
    draw(sprites, current.base);
    if (current.header.texture) {
        auto strip = current.header;
        const float tile_width = 316.f / 1920.f;
        for (float x = strip.bounds[0]; x < current.header.bounds[2]; x += tile_width) {
            strip.bounds[0] = x;
            strip.bounds[2] = x + tile_width;
            draw(sprites, strip);
        }
    }
    draw(sprites, current.category_back);
    for (const auto& category : current.categories) draw(sprites, category);
    constexpr Bounds ink{.30f, .22f, .14f, 1.f}, cream{1.f, .98f, .82f, 1.f};
    draw_text(sprites, current.category, cream);
    draw(sprites, current.counter);
    draw_text(sprites, current.count, cream);
    draw_text(sprites, current.capacity, cream, .7f);
    draw(sprites, current.scroll_track);
    draw(sprites, current.scroll_thumb);
    uint32_t first = 0;
    unsigned items = 0;
    if (grid.frame == frame) {
        for (const auto& item : grid.items) {
            draw(sprites, item);
            if (native_scene::menu_icon::is_icon(item.texture)) {
                if (!first) first = item.texture;
                ++items;
            }
        }
        for (const auto& qty : grid.quantities) draw_text(sprites, qty, ink, .65f);
        draw(sprites, grid.cursor);
        if (grid.item_name.text.size && grid.name_anchor.texture) {
            const auto rect = grid.name_anchor.bounds;
            const float x = (rect[0] + rect[2]) * .5f;
            const float y = (rect[1] + rect[3]) * .5f;
            float advance = 0.f;
            for (const auto code : grid.item_name.text.view()) advance += native_dialogue::find_glyph(code).box[4];
            const float width = std::min((advance + 32.f) / 1280.f, rect[2] - rect[0]);
            const Bounds pill{x - width * .5f, y - .035f, x + width * .5f, y + .035f};
            grid.name_anchor.bounds = pill;
            grid.name_anchor.rgba = {.23f, .68f, .60f, grid.item_name.opacity / 255.f};
            grid.item_name.text.bounds = pill;
            draw(sprites, grid.name_anchor);
            draw_text(sprites, grid.item_name, cream);
        }
        if (grid.action.text.size) {
            grid.action_panel.rgba = {.97f, .88f, .65f, grid.action.opacity / 255.f};
            draw(sprites, grid.action_panel);
            draw_text(sprites, grid.action, ink);
        }
    }
    append_labels(frame, 0, -1, sprites, [&](const Bounds& rect, const Bounds& uv, const Bounds& rgba) {
        NativeSceneLiveSprite sprite{atlas_texture};
        std::ranges::copy(rect, sprite.rect);
        std::ranges::copy(uv, sprite.uv);
        std::ranges::copy(rgba, sprite.rgba);
        sprites.push_back(sprite);
    });
    unsigned count = 0;
    for (auto c : current.count.text.view())
        if (c >= u'0' && c <= u'9') count = (10 * count) + unsigned(c - u'0');
    std::fprintf(stderr, "native scene home storage frame=%llu items=%u first=%08x count=%u action=%u\n",
                 static_cast<unsigned long long>(frame), items, first, count, unsigned(grid.action.text.size > 0));
}

}  // namespace native_home_storage
