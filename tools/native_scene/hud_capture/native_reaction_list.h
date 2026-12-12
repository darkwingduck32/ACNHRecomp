#pragma once

#include "native_reaction_wheel.h"
#include "reaction_list_atlas_layout.h"

namespace native_reaction_list {
using namespace native_road_picker;
using native_reaction_wheel::Tile;
using native_reaction_wheel::sprite;
using native_reaction_wheel::tint;
namespace art = native_scene::reaction_list_atlas;
namespace icons = native_scene::reaction_atlas;
#include "live_reaction_list_catalog.h"

inline constexpr size_t page_size = 44;
inline constexpr uint32_t empty_slot = UINT32_MAX;
inline constexpr std::array<float, 2> panel_extent{1280.f, 580.f};

struct Page {
    U frame{};
    std::array<uint32_t, page_size> reactions;
};

struct Entry {
    Tile icon, empty, favorite, unread;
};

struct List {
    U frame{}, root{};
    Tile destination;
    std::array<Tile, 2> panels, arrows, arrow_labels;
    std::array<Tile, 4> clouds;
    std::array<Entry, page_size> entries;
    Text title;
    Tile title_capture;
    float title_width{};
};

inline std::mutex list_mutex;
inline std::array<List, 4> lists;
inline std::optional<Page> current_page, previous_page;

inline void observe_page(U actor) {
    const auto frame = native_capture::frame();
    if (!actor || !observing(frame)) return;
    const auto count = read<uint32_t>(actor + 0x230);
    const auto slots = read<U>(actor + 0x238);
    const auto index = read<int32_t>(actor + 0x1c1d8);
    if ((count && !slots) || count > 270 || index < -1 ||
        (index > 0 && size_t(index) > (count ? (count - 1) / page_size : 0)))
        return;
    const size_t first = count > page_size && index > 0 ? page_size * size_t(index) : 0;
    const auto visible = std::min(page_size, count - first);
    std::array<U, page_size> entries{};
    if (visible && !read_metadata(entries.data(), slots + first * sizeof(U), visible * sizeof(U))) return;
    Page page{frame};
    page.reactions.fill(empty_slot);
    for (size_t i = 0; i < visible; ++i) {
        uint32_t reaction{};
        if (entries[i] && read_metadata(&reaction, entries[i], sizeof reaction)) page.reactions[i] = reaction;
    }
    std::lock_guard lock(list_mutex);
    if (!current_page || current_page->frame <= frame) {
        if (current_page && current_page->frame != frame) previous_page = current_page;
        current_page = page;
    }
}

inline std::optional<size_t> entry_index(U part) {
    const auto field = pane_name(part);
    const auto name = field.name();
    if (name.size() != 8 || !name.starts_with("L_Btn_") || name[6] < '0' || name[6] > '4' ||
        name[7] < '0' || name[7] > '9') return {};
    const size_t index = 10 * (name[6] - '0') + (name[7] - '0');
    return index < page_size ? std::optional{index} : std::nullopt;
}

inline std::optional<Bounds> picture_bounds(U pane) {
    const auto size = read<std::array<float, 2>>(pane + 0x50);
    if (size[0] > 0.f && size[1] > 0.f) return solved_bounds(pane);
    const auto matrix = read<std::array<float, 12>>(pane + 0x70);
    const float width = std::abs(size[0]), height = std::abs(size[1]);
    if (!(width > 0.f && width <= 1920.f && height > 0.f && height <= 1080.f)) return {};
    const float x = .5f + matrix[3] / 1920.f;
    const float y = .5f - matrix[7] / 1080.f;
    const float dx = (std::abs(matrix[0]) * width + std::abs(matrix[1]) * height) / 3840.f;
    const float dy = (std::abs(matrix[4]) * width + std::abs(matrix[5]) * height) / 2160.f;
    if (!(dx > 0.f && dx <= .65f && dy > 0.f && dy <= .65f && x >= -1.f && x <= 2.f && y >= -1.f && y <= 2.f))
        return {};
    return Bounds{x - dx, y - dy, x + dx, y + dy};
}

inline void observe(U pane) {
    const auto frame = native_capture::frame();
    if (!pane || !observing(frame)) return;
    const auto field = pane_name(pane);
    const auto name = field.name();
    U root = 0, part = 0;
    Tile Entry::* entry = nullptr;
    bool panel = false;
    int arrow = -1, cloud = -1;
    if (name == "P_Capture_00") {
        if (read<std::array<float, 2>>(pane + 0x50) != panel_extent) return;
        root = ancestor(pane, {"N_InOutBG_00", "N_Size_01", "N_Main_00", "RootPane"});
    } else if (name == "P_Base44_00" || name == "P_Base40_00") {
        const bool full = name == "P_Base44_00";
        root = ancestor(pane, {full ? "N_BaseIn_02" : "N_BaseIn_00", full ? "N_44_00" : "N_40_00",
                               "N_ChgScale_00", "N_Capture_00", "N_Size_01", "N_Main_00", "RootPane"});
        panel = true;
    } else if (name == "P_Icon_00" || name == "P_BaseInv_00" || name == "P_Favorite_00" || name == "P_UnreadMark_00") {
        if (name == "P_Icon_00") {
            part = ancestor(pane, {"N_IconOff_00", "N_Valid_00"});
            entry = &Entry::icon;
        } else if (name == "P_BaseInv_00") {
            part = ancestor(pane, {"N_Invalid_00"});
            entry = &Entry::empty;
        } else if (name == "P_Favorite_00") {
            part = ancestor(pane, {"N_SelectFavo_00", "N_IconOff_00", "N_Valid_00"});
            entry = &Entry::favorite;
        } else {
            part = ancestor(pane, {"L_Mark_00", "N_SelectNew_00", "N_New_00", "N_IconOff_00", "N_Valid_00"});
            entry = &Entry::unread;
        }
        part = parent(part);
        root = ancestor(part, {"N_Btn_00", "N_InOut_00", "N_Size_00", "N_Main_00", "RootPane"});
    } else if (name == "P_R_00" || name == "P_L_00" || name == "T_R_00" || name == "T_L_00") {
        const bool left = name[2] == 'L';
        root = ancestor(pane, {left ? "N_Loop_01" : "N_Loop_02", left ? "N_ArrowL_00" : "N_ArrowR_00",
                               "N_InOut_00", left ? "L_ArrowL_00" : "L_ArrowR_00", "L_ArrowInOut_00", "RootPane"});
        arrow = left ? 0 : 1;
    } else if (name == "P_Cap_00" || name == "W_Base_00" || name == "T_Name_00") {
        root = ancestor(pane, {name == "W_Base_00" ? "N_Capture_00" : "N_Rotate_00", "N_Invalid_00", "N_Pos_00",
                               "N_InOut_00", "L_ItemBalloon_00", "N_InOut_01", "RootPane"});
    } else if (name.size() == 16 && name.starts_with("P_SmokeSphere_0") && name.back() >= '2' && name.back() <= '5') {
        constexpr std::array parents{"N_null_02", "N_null_03", "N_null_00", "N_null_01"};
        cloud = name.back() - '2';
        root = ancestor(pane, {parents[size_t(cloud)], cloud < 2 ? "N_StopRandom_02" : "N_StopRandom_01",
                               "N_Size_01", "N_Main_00", "RootPane"});
    } else return;
    if (!root || !(read<uint8_t>(pane + 0x58) & 1)) return;
    const auto alpha = read<uint8_t>(pane + 0x5a);
    if (!alpha) return;
    auto bounds = name == "T_Name_00" ? std::optional{Bounds{}} :
        name == "P_L_00" || (cloud >= 0 && cloud < 2) ? picture_bounds(pane) : solved_bounds(pane);
    if (!bounds) return;
    if (panel) {
        for (size_t i = 0; i < bounds->size(); ++i) {
            const auto axis = i % 2;
            (*bounds)[i] = .5f + ((*bounds)[i] - .5f) * (axis ? 1080.f : 1920.f) / panel_extent[axis];
        }
    }
    const auto index = entry ? entry_index(part) : std::nullopt;
    if (entry && !index) return;
    const auto material = name.starts_with("P_") ? read<U>(pane + 0xd8) : 0;
    const auto color = material ? read<std::array<uint8_t, 3>>(material + 0xc) : std::array<uint8_t, 3>{255, 255, 255};
    const auto title = name == "T_Name_00" ? read_text(pane, *bounds) : Text{};
    const Tile tile{*bounds, color, alpha};
    std::lock_guard lock(list_mutex);
    auto& list = lists[frame % lists.size()];
    if (list.frame > frame) return;
    if (list.frame != frame) list = List{frame, root};
    if (list.root != root) return;
    if (entry) list.entries[*index].*entry = tile;
    else if (panel) list.panels[name == "P_Base44_00"] = tile;
    else if (cloud >= 0) list.clouds[size_t(cloud)] = tile;
    else if (arrow >= 0) (name.front() == 'T' ? list.arrow_labels : list.arrows)[size_t(arrow)] = tile;
    else if (name == "P_Capture_00") list.destination = tile;
    else if (name == "P_Cap_00") list.title_capture = tile;
    else if (name == "W_Base_00") list.title_width = (*bounds)[2] - (*bounds)[0];
    else list.title = title;
}

inline bool append(U frame, std::vector<NativeSceneLiveSprite>& sprites) {
    if (!observing(frame)) return false;
    List list;
    Page page;
    {
        std::lock_guard lock(list_mutex);
        const auto& candidate = lists[frame % lists.size()];
        const auto& visible = current_page && current_page->frame <= frame ? current_page : previous_page;
        if (candidate.frame != frame || !candidate.destination.alpha || !visible || visible->frame > frame)
            return false;
        list = candidate;
        page = *visible;
    }
    const auto paint = [&](const Tile& tile, art::Cell cell) {
        if (tile.alpha) sprite(sprites, atlas_texture, tile.bounds, art::uv(cell), tint(tile));
    };
    for (const auto& panel : list.panels) {
        if (!panel.alpha) continue;
        auto rect = panel.bounds;
        const auto& destination = list.destination.bounds;
        for (size_t i = 0; i < rect.size(); ++i) {
            const auto axis = i % 2;
            rect[i] = std::lerp(destination[axis], destination[axis + 2], rect[i]);
        }
        auto color = tint(list.destination);
        color[3] *= panel.alpha / 255.f;
        sprite(sprites, atlas_texture, rect, art::uv(art::panel), color);
    }
    for (const auto& cloud : list.clouds) paint(cloud, art::cloud_dot);
    for (size_t i = 0; i < list.entries.size(); ++i) {
        const auto& entry = list.entries[i];
        const auto reaction = page.reactions[i];
        paint(entry.empty, art::empty);
        if (reaction >= icons::names.size() || icons::names[reaction].empty()) continue;
        if (entry.icon.alpha)
            sprite(sprites, native_reaction_wheel::atlas_texture, entry.icon.bounds, icons::uv(icons::icon(reaction)), tint(entry.icon));
        if (entry.favorite.alpha)
            sprite(sprites, atlas_texture, entry.favorite.bounds, art::uv(art::favorite), {1.f, 1.f, 1.f, entry.favorite.alpha / 255.f});
        if (entry.unread.alpha)
            sprite(sprites, atlas_texture, entry.unread.bounds, art::uv(art::unread), {1.f, 1.f, 1.f, entry.unread.alpha / 255.f});
    }
    for (size_t i = 0; i < list.arrows.size(); ++i) {
        const auto& arrow = list.arrows[i];
        const auto& label = list.arrow_labels[i];
        if (!arrow.alpha) continue;
        sprite(sprites, atlas_texture, arrow.bounds, art::uv(i ? art::arrow : art::left_arrow), tint(arrow));
        if (!label.alpha) continue;
        namespace picker = native_scene::road_picker_atlas;
        constexpr char16_t left_shoulder = u'\ue0e4';
        const float y = (label.bounds[1] + label.bounds[3]) * .5f;
        const float radius_y = (label.bounds[2] - label.bounds[0]) * (1280.f / 1440.f);
        const auto glyph = picker::guide_icons[left_shoulder - picker::first_guide_icon + i];
        sprite(sprites, native_road_picker::atlas_texture, {label.bounds[0], y - radius_y, label.bounds[2], y + radius_y},
               picker::uv(glyph), {0.f, .71f, .66f, label.alpha / 255.f});
    }
    const auto picker_sprite = [&](const Bounds& rect, const Bounds& uv, const Bounds& color) {
        sprite(sprites, native_road_picker::atlas_texture, rect, uv, color);
    };
    native_reaction_wheel::append_title(sprites, list.title_capture, list.title_width, list.title, picker_sprite);
    native_reaction_wheel::append_controls(frame, sprites, picker_sprite);
    return true;
}

}  // namespace native_reaction_list
