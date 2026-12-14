#pragma once

#include "native_home_storage.h"
#include "wardrobe_atlas.h"

namespace native_wardrobe {

using namespace native_road_picker;
using native_home_storage::Caption;
using native_home_storage::draw_text;
using native_home_storage::picture_name;
using native_home_storage::tint;
namespace art = native_scene::wardrobe_atlas;

struct Picture {
    Bounds bounds{}, uv{}, rgba{};
    uint32_t texture{};
};

struct Slot {
    U part{};
    Picture icon, empty, check, pocket;
};

struct Wardrobe {
    U frame{}, root{};
    Picture background, background_fill, paper, tabs, player_back, scroll_track, scroll_thumb, cursor, name_anchor;
    std::array<Picture, art::category_names.size()> categories{};
    std::array<Picture, 9> finishing_icons{};
    std::array<Slot, 54> slots{};
    size_t slot_count{};
    Caption name, category;
};

inline std::mutex mutex;
inline std::array<Wardrobe, 4> frames;

inline Slot* slot(Wardrobe& screen, U part) {
    const auto end = screen.slots.begin() + screen.slot_count;
    const auto found = std::find_if(screen.slots.begin(), end, [&](const Slot& item) { return item.part == part; });
    if (found != end) return &*found;
    if (screen.slot_count == screen.slots.size()) return nullptr;
    auto& added = screen.slots[screen.slot_count++];
    added.part = part;
    return &added;
}

inline void observe(U pane) {
    const U frame = native_capture::frame();
    if (!pane || !observing(frame)) return;
    const auto description = pane_name(pane);
    const auto name = description.name();
    const bool picture = name == "P_Bg_00" || name == "P_Bg_01" || name == "P_Icon_00" || name == "P_Equip_00" ||
        name == "P_Pocket_00" || name == "P_BaseInv_00" || name == "P_Cap_00" || name == "P_Cursor_00";
    const bool text = name == "T_Name_00" || name == "T_Category_00";
    const bool window = name == "W_CategoryBase_01" || name == "W_ScrollBar_00" || name == "W_SlideButton_01";
    if (!picture && !text && !window) return;
    const auto opacity = read<uint8_t>(pane + 0x5a);
    if (!opacity && name != "P_Bg_00") return;

    U root = pane, part = 0;
    std::optional<unsigned> finishing;
    bool scissor = false, list = false, categories = false, nameplate = false,
         backdrop = false, player = false, cursor = false, scroll = false;
    for (unsigned depth = 0; root && depth < 20; ++depth, root = parent(root)) {
        if (!(read<uint8_t>(root + 0x58) & 1)) return;
        const auto field = pane_name(root);
        const auto tag = field.name();
        if (tag.size() == 8 && tag.starts_with("L_Btn_")) part = root;
        if (tag.size() == 12 && tag.starts_with("L_Clothes_0") && tag.back() >= '0' && tag.back() <= '8')
            finishing = unsigned(tag.back() - '0');
        scissor |= tag == "N_Scissor_00";
        list |= tag == "L_BtnList_00";
        categories |= tag == "N_Category_02";
        nameplate |= tag == "L_ItemBalloon_00";
        backdrop |= tag == "N_InOutBG_00";
        player |= tag == "N_Closet_00";
        cursor |= tag == "N_Select_00";
        scroll |= tag == "L_ScrollBar_00";
        if (tag == "RootPane" && !parent(root)) break;
    }
    if (!root || (!categories && !nameplate && !backdrop && !player && !cursor && !scroll && !finishing && !(part && scissor && list))) return;
    const auto bounds = solved_bounds(pane);
    if (!bounds) return;
    const auto material = picture ? read<U>(pane + 0xd8) : 0;
    const auto rgb = material ? read<uint32_t>(material + 0xc) & 0xffffff : 0xffffff;
    const auto maps = material ? read<uint32_t>(material + 0x14) & 3 : 0;
    const auto info = maps ? native_menu_art::picture_texture(pane, maps) : 0;
    std::array<char, 72> buffer{};
    const auto asset = picture_name(info, buffer);
    const auto label = text ? read_text(pane, *bounds) : Text{};
    const auto tile = [&](art::Cell cell, uint32_t color) {
        return Picture{*bounds, art::uv(cell), tint(color, opacity), art::texture};
    };
    const bool app_background = backdrop && name == "P_Bg_00" && asset == "ClosetPattern03^_A";
    if (!opacity && !app_background) return;
    const bool app_grid = part && list && scissor;
    const bool app_tabs = name == "W_CategoryBase_01" && categories;
    const bool app_backdrop = player && name == "P_Bg_01" && asset == "ClosetPlayerBgMask^s";
    if (!app_background && !app_grid && !app_tabs && !app_backdrop && !categories && !nameplate && !cursor && !scroll && !finishing) return;

    const uint32_t key = (app_grid || finishing) && name == "P_Icon_00" ? native_menu_art::dynamic_icon(info) : 0;
    std::lock_guard lock(mutex);
    auto& screen = frames[frame % frames.size()];
    if (screen.frame > frame) return;
    if (screen.frame != frame) screen = Wardrobe{frame};
    if (app_background) {
        screen.background = tile(art::pattern, rgb);
        screen.background_fill = tile(art::paper, read<uint32_t>(material + 8) & 0xffffff);
        return;
    }
    if (app_backdrop) {
        screen.player_back = tile(art::player_back, rgb);
        screen.paper = tile(art::paper, read<uint32_t>(material + 8) & 0xffffff);
        return;
    }
    if (cursor && name == "P_Cursor_00") { screen.cursor = tile(art::cursor, 0xffffff); return; }
    if (app_tabs || app_grid) {
        if (screen.root && screen.root != root) return;
        screen.root = root;
    }
    if (screen.root && screen.root != root) return;
    if (finishing && key) {
        screen.finishing_icons[*finishing] = {*bounds, {0, 0, 1, 1}, tint(0xffffff, opacity), key};
    } else if (app_grid) {
        if (auto* item = slot(screen, part)) {
            if (key) item->icon = {*bounds, {0, 0, 1, 1}, tint(0xffffff, opacity), key};
            else if (name == "P_BaseInv_00") item->empty = tile(art::empty, rgb);
            else if (name == "P_Equip_00") item->check = tile(art::check, rgb);
            else if (name == "P_Pocket_00") item->pocket = tile(art::pocket, rgb);
        }
    } else if (app_tabs) screen.tabs = tile(art::tab_back, 0xd8ebe6);
    else if (categories && name == "P_Icon_00") {
        const auto found = std::ranges::find(art::category_names, asset);
        if (found != art::category_names.end()) {
            const auto index = unsigned(found - art::category_names.begin());
            screen.categories[index] = tile(art::category(index), rgb);
        }
    } else if (categories && name == "T_Category_00" && label.size) screen.category = {label, opacity};
    else if (nameplate && name == "P_Cap_00") screen.name_anchor = tile(art::caption, 0x248e84);
    else if (nameplate && name == "T_Name_00" && label.size) screen.name = {label, opacity};
    else if (scroll && name == "W_ScrollBar_00") screen.scroll_track = tile(art::scroll_track, 0xb3a591);
    else if (scroll && name == "W_SlideButton_01") screen.scroll_thumb = tile(art::scroll_thumb, 0xc4a355);
}

inline void draw(std::vector<NativeSceneLiveSprite>& sprites, Picture picture, bool keep_transparent = false) {
    if (!picture.texture || (!keep_transparent && picture.rgba[3] <= 0.f)) return;
    for (unsigned axis = 0; axis < 2; ++axis) {
        const auto first = picture.bounds[axis], last = picture.bounds[axis + 2];
        if (first >= last || last <= 0.f || first >= 1.f) return;
        const auto u = picture.uv[axis], v = picture.uv[axis + 2];
        picture.bounds[axis] = std::max(first, 0.f);
        picture.bounds[axis + 2] = std::min(last, 1.f);
        picture.uv[axis] = std::lerp(u, v, (picture.bounds[axis] - first) / (last - first));
        picture.uv[axis + 2] = std::lerp(u, v, (picture.bounds[axis + 2] - first) / (last - first));
    }
    NativeSceneLiveSprite sprite{picture.texture};
    std::ranges::copy(picture.bounds, sprite.rect);
    std::ranges::copy(picture.uv, sprite.uv);
    std::ranges::copy(picture.rgba, sprite.rgba);
    sprites.push_back(sprite);
}

inline uint64_t key(const Caption& label) {
    if (!label.text.size) return 0;
    uint64_t hash = 14695981039346656037ull;
    for (auto c : label.text.view()) hash = (hash ^ c) * 1099511628211ull;
    return hash;
}

inline bool active(U frame) {
    std::lock_guard lock(mutex);
    const auto& sample = frames[frame % frames.size()];
    return sample.frame == frame && sample.background.texture;
}

inline bool preview_panel(U frame) {
    std::lock_guard lock(mutex);
    const auto& sample = frames[frame % frames.size()];
    return sample.frame == frame && sample.background.rgba[3] > 0.f && sample.player_back.texture;
}

inline void append_cleared_background(U frame, std::vector<NativeSceneLiveSprite>& sprites) {
    std::lock_guard lock(mutex);
    const auto& sample = frames[frame % frames.size()];
    // The title can finish the fade before it restores the room camera.
    if (sample.frame == frame && sample.background.rgba[3] == 0.f)
        draw(sprites, sample.background, true);
}

inline void append(U frame, std::vector<NativeSceneLiveSprite>& sprites) {
    if (!observing(frame)) return;
    Wardrobe current;
    {
        std::lock_guard lock(mutex);
        const auto& sample = frames[frame % frames.size()];
        if (sample.frame != frame || !sample.background.texture || sample.background.rgba[3] <= 0.f) return;
        current = sample;
    }
    const auto backdrop = current.background;
    if (!current.paper.texture)
        current.paper = {backdrop.bounds, art::uv(art::paper), tint(0xe8e8fd, 255), art::texture};
    current.paper.rgba[3] = backdrop.rgba[3];
    draw(sprites, current.paper);
    if (current.player_back.texture) {
        current.player_back.bounds = {.368f, .201f, .638f, .855f};
        draw(sprites, current.player_back);
        constexpr Bounds mat{.376f, .197f, .620f, .832f};
        auto fill = current.background_fill;
        fill.bounds = mat;
        draw(sprites, fill);
        constexpr float width = 280.f / 1920.f, height = 220.f / 1080.f;
        for (float y = mat[1]; y < mat[3]; y += height) {
            for (float x = mat[0]; x < mat[2]; x += width) {
                auto section = backdrop;
                section.bounds = {x, y, std::min(x + width, mat[2]), std::min(y + height, mat[3])};
                section.uv[2] = std::lerp(section.uv[0], section.uv[2], (section.bounds[2] - x) / width);
                section.uv[3] = std::lerp(section.uv[1], section.uv[3], (section.bounds[3] - y) / height);
                draw(sprites, section);
            }
        }
    }
    draw(sprites, current.tabs);
    for (const auto& icon : current.categories) draw(sprites, icon);
    draw(sprites, current.scroll_track);
    draw(sprites, current.scroll_thumb);
    constexpr Bounds cream{1, 1, .88f, 1};
    draw_text(sprites, current.category, cream);
    unsigned icons = 0, equipped = 0;
    uint32_t first = 0, first_checked = 0;
    for (size_t i = 0; i < current.slot_count; ++i) {
        const auto& item = current.slots[i];
        if (!item.icon.texture) draw(sprites, item.empty);
        else {
            draw(sprites, item.icon);
            if (!first) first = item.icon.texture;
            ++icons;
        }
        draw(sprites, item.pocket);
        draw(sprites, item.check);
        if (item.check.texture) {
            if (!first_checked) first_checked = item.icon.texture;
            ++equipped;
        }
    }
    for (const auto& item : current.finishing_icons) draw(sprites, item);
    draw(sprites, current.cursor);
    if (current.name.text.size && current.name_anchor.texture) {
        const auto& box = current.name_anchor.bounds;
        const float x = (box[0] + box[2]) * .5f, y = (box[1] + box[3]) * .5f;
        float advance = 0.f;
        for (const auto c : current.name.text.view()) advance += native_dialogue::find_glyph(c).box[4];
        const auto width = std::min((advance + 40.f) / 1280.f, box[2] - box[0]);
        const Bounds label{x - width * .5f, y - .035f, x + width * .5f, y + .035f};
        current.name_anchor.bounds = label;
        current.name.text.bounds = label;
        draw(sprites, current.name_anchor);
        draw_text(sprites, current.name, cream);
    }
    append_labels(frame, 0, -1, sprites, [&](const Bounds& rect, const Bounds& uv, const Bounds& rgba) {
        draw(sprites, {rect, uv, rgba, atlas_texture});
    });
    Labels guides;
    {
        std::lock_guard lock(picker_mutex);
        guides = label_frames[frame % label_frames.size()];
    }
    if (guides.frame == frame) {
        for (const auto& guide : guides.guides) {
            if (guide.code != u'' || !guide.background || !guide.icon || !guide.alpha || !guide.text.size)
                continue;
            draw(sprites, {*guide.background, art::uv(art::caption), tint(0xa1a000, guide.alpha), art::texture});
            Text symbol{*guide.icon};
            symbol.units[0] = u'+';
            symbol.size = 1;
            draw_text(sprites, {symbol, guide.alpha}, cream);
            draw_text(sprites, {guide.text, guide.alpha}, cream);
        }
    }
    std::fprintf(stderr,
        "native scene wardrobe frame=%llu icons=%u first=%08x equipped=%u checked=%08x category=%llx name=%llx\n",
        static_cast<unsigned long long>(frame), icons, first, equipped, first_checked,
        static_cast<unsigned long long>(key(current.category)), static_cast<unsigned long long>(key(current.name)));
}

}  // namespace native_wardrobe
