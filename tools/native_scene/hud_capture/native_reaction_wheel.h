#pragma once

#include "native_road_picker.h"
#include "reaction_atlas_layout.h"

namespace native_reaction_wheel {
using namespace native_road_picker;
namespace art = native_scene::reaction_atlas;
namespace picker = native_scene::road_picker_atlas;
#include "live_reaction_wheel_catalog.h"

struct Tile {
    Bounds bounds{};
    std::array<uint8_t, 3> pigment{};
    uint8_t alpha{};
};

struct ButtonArt {
    Tile cloud, icon, unused_cloud, unused_icon, small_dot, large_dot;
};

struct Wheel {
    U frame{}, root{};
    std::array<ButtonArt, 8> buttons;
    Text title;
    Tile title_capture;
    float title_width{};
};

inline std::mutex wheel_mutex;
inline std::array<Wheel, 4> wheels;
inline std::array<uint32_t, 8> reactions;

inline void observe_assignments(U actor) {
    if (!actor || !observing(native_capture::frame())) return;
    // RingMenuSigns uses separate indices for saved slots and the eight layout parts.
    constexpr U layout_order_offset = 0x1c1f0;
    constexpr U assignments_offset = 0x1c218;
    struct Assignment { uint32_t reaction, flags; };
    std::array<uint32_t, 8> parts{};
    std::array<Assignment, 8> assigned{};
    if (!read_metadata(&parts, actor + layout_order_offset, sizeof parts) ||
        !read_metadata(&assigned, actor + assignments_offset, sizeof assigned)) return;
    std::array<uint32_t, 8> ordered{};
    uint32_t seen = 0;
    for (size_t slot = 0; slot < assigned.size(); ++slot) {
        const auto part = parts[slot];
        if (part >= ordered.size() || (seen & (1u << part))) return;
        seen |= 1u << part;
        ordered[part] = assigned[slot].reaction;
    }
    std::lock_guard lock(wheel_mutex);
    reactions = ordered;
}

inline U ring_root(U part) {
    return ancestor(part, {"N_All_00", "L_RingMenu_00", "RootPane"});
}

inline void observe(U pane) {
    const U frame = native_capture::frame();
    if (!pane || !observing(frame)) return;
    const auto label = pane_name(pane);
    const auto name = label.name();
    U part = 0, root = 0;
    Tile ButtonArt::* target = nullptr;
    if (name == "P_Base_00") {
        part = ancestor(pane, {"N_Valid_00", "N_ComfirmAnm_00", "N_Select_00"});
        target = &ButtonArt::cloud;
    } else if (name == "P_Icon_00") {
        part = ancestor(pane, {"N_IconOff_00", "N_Valid_00", "N_ComfirmAnm_00", "N_Select_00"});
        target = &ButtonArt::icon;
    } else if (name == "P_IconInv_00" || name == "P_CaptureInv_00") {
        part = ancestor(pane, {"N_Invalid_00", "N_Select_00"});
        target = name == "P_IconInv_00" ? &ButtonArt::unused_icon : &ButtonArt::unused_cloud;
    } else if (name == "P_Balloon_01" || name == "P_Balloon_02") {
        part = ancestor(pane, {"N_Select_01", "N_Balloon_00", "N_BalloonPos_00", "N_Valid_00",
                               "N_ComfirmAnm_00", "N_Select_00"});
        target = name == "P_Balloon_01" ? &ButtonArt::small_dot : &ButtonArt::large_dot;
    } else if (name == "T_Name_00" || name == "P_Cap_00" || name == "W_Base_00") {
        const auto title = ancestor(pane, {name == "W_Base_00" ? "N_Capture_00" : "N_Rotate_00",
                                           "N_Invalid_00", "N_Pos_00", "N_InOut_00", "L_Name_00"});
        root = ring_root(title);
    } else return;

    unsigned index = 0;
    if (part) {
        part = parent(part);
        const auto part_label = pane_name(part);
        const auto tag = part_label.name();
        if (tag.size() != 8 || !tag.starts_with("L_Btn_0") || tag.back() < '0' || tag.back() > '7') return;
        index = unsigned(tag.back() - '0');
        const auto rotate = parent(part);
        const auto group = parent(rotate);
        const auto rotate_label = pane_name(rotate);
        const auto group_label = pane_name(group);
        if (!rotate_label.name().starts_with("N_Rotate_0") || !group_label.name().starts_with("N_Btn_0") ||
            rotate_label.name().back() != tag.back() || group_label.name().back() != tag.back()) return;
        root = ring_root(group);
    }
    if (!root || !(read<uint8_t>(pane + 0x58) & 1)) return;
    const auto alpha = read<uint8_t>(pane + 0x5a);
    if (!alpha) return;
    // The title text's original pane is moved out of view and copied into the name balloon.
    const auto bounds = name == "T_Name_00" ? std::optional{Bounds{}} : solved_bounds(pane);
    if (!bounds) return;
    const auto material = name.starts_with("P_") ? read<U>(pane + 0xd8) : 0;
    const auto rgb = material ? read<std::array<uint8_t, 3>>(material + 0xc) : std::array<uint8_t, 3>{255, 255, 255};
    const auto text = name == "T_Name_00" ? read_text(pane, *bounds) : Text{};
    std::lock_guard lock(wheel_mutex);
    auto& wheel = wheels[frame % wheels.size()];
    if (wheel.frame > frame) return;
    if (wheel.frame != frame) wheel = Wheel{frame, root};
    if (wheel.root != root) return;
    if (target) wheel.buttons[index].*target = Tile{*bounds, rgb, alpha};
    else if (name == "P_Cap_00") wheel.title_capture = {*bounds, rgb, alpha};
    else if (name == "W_Base_00") wheel.title_width = (*bounds)[2] - (*bounds)[0];
    else wheel.title = text;
}

inline void sprite(std::vector<NativeSceneLiveSprite>& sprites, uint32_t texture,
                   const Bounds& rect, const Bounds& uv, const Bounds& rgba) {
    if (!(0.f <= rect[0] && rect[0] < rect[2] && rect[2] <= 1.f &&
          0.f <= rect[1] && rect[1] < rect[3] && rect[3] <= 1.f)) return;
    NativeSceneLiveSprite instance{texture};
    std::ranges::copy(rect, instance.rect);
    std::ranges::copy(uv, instance.uv);
    std::ranges::copy(rgba, instance.rgba);
    sprites.push_back(instance);
}

inline Bounds tint(const Tile& tile) {
    Bounds rgba{};
    for (size_t i = 0; i < tile.pigment.size(); ++i) {
        const float source = tile.pigment[i] / 255.f;
        rgba[i] = source <= .0031308f ? 12.92f * source : 1.055f * std::pow(source, 1.f / 2.4f) - .055f;
    }
    rgba[3] = tile.alpha / 255.f;
    return rgba;
}

template<class Add>
inline void append_title(std::vector<NativeSceneLiveSprite>& sprites, const Tile& title, float title_width,
                         const Text& name, const Add& picker_sprite) {
    if (title.alpha && title_width > 0.f && name.size) {
        const float x = (title.bounds[0] + title.bounds[2]) * .5f;
        const float y = (title.bounds[1] + title.bounds[3]) * .5f;
        const float height = (title.bounds[3] - title.bounds[1]) * .75f;
        const float width = title_width * .75f;
        const float left = x - width * .5f, right = x + width * .5f;
        const float cap = std::min(width * .49f, height * (720.f / 1280.f) * .5f);
        const float top = y - height * .5f, bottom = y + height * .5f;
        const auto fill = tint(title);
        const picker::Cell center{uint16_t(picker::label_cap.x + picker::label_cap.width - 2),
                                  picker::label_cap.y, 1, picker::label_cap.height};
        picker_sprite({left, top, left + cap, bottom}, picker::uv(picker::label_cap), fill);
        picker_sprite({left + cap, top, right - cap, bottom}, picker::uv(center), fill);
        picker_sprite({right - cap, top, right, bottom}, picker::uv(picker::label_cap_right), fill);
        float advance = 0.f;
        for (const auto code : name.view()) advance += native_dialogue::find_glyph(code).box[4];
        const float font_scale = advance > 0.f ? std::clamp((width * 1280.f - 24.f) / advance, 0.f, .82f) : 0.f;
        const float px = x * 1280.f - .5f * advance * font_scale;
        if (font_scale > 0.f && px > 0.f && y > 0.f && y < .95f && px + advance * font_scale < 1280.f)
            native_dialogue::label_sprites(sprites, name.view(), px, px + advance * font_scale + 1.f,
                                           y * 720.f + 8.f, {1, 1, .89f, title.alpha / 255.f}, font_scale);
    }
}

template<class Add>
inline void append_controls(U frame, std::vector<NativeSceneLiveSprite>& sprites, const Add& picker_sprite) {
    Cursor cursor;
    {
        std::lock_guard lock(picker_mutex);
        cursor = cursors[frame % cursors.size()];
    }
    if (cursor.frame == frame && !cursor.conflict)
        picker_sprite(cursor.bounds, picker::uv(picker::cursor), {1, 1, 1, cursor.alpha / 255.f});
    append_labels(frame, 0, -1, sprites, picker_sprite);
}

inline void append(U frame, std::vector<NativeSceneLiveSprite>& sprites) {
    if (!observing(frame)) return;
    Wheel wheel;
    std::array<uint32_t, 8> icons;
    {
        std::lock_guard lock(wheel_mutex);
        wheel = wheels[frame % wheels.size()];
        icons = reactions;
    }
    if (wheel.frame != frame || !std::ranges::any_of(wheel.buttons, [](const ButtonArt& button) {
            return button.cloud.alpha || button.unused_cloud.alpha;
        })) return;

    const auto paint = [&](const Tile& tile, art::Cell cell) {
        if (tile.alpha) sprite(sprites, atlas_texture, tile.bounds, art::uv(cell), tint(tile));
    };
    for (size_t i = 0; i < wheel.buttons.size(); ++i) {
        const auto& button = wheel.buttons[i];
        paint(button.unused_cloud, art::cloud);
        paint(button.unused_icon, art::empty);
        paint(button.cloud, art::cloud);
        paint(button.small_dot, art::bubble_dot);
        paint(button.large_dot, art::bubble_dot);
        if (icons[i] < art::names.size() && !art::names[icons[i]].empty()) paint(button.icon, art::icon(icons[i]));
    }
    const auto picker_sprite = [&](const Bounds& rect, const Bounds& uv, const Bounds& rgba) {
        sprite(sprites, native_road_picker::atlas_texture, rect, uv, rgba);
    };
    append_title(sprites, wheel.title_capture, wheel.title_width, wheel.title, picker_sprite);
    append_controls(frame, sprites, picker_sprite);
}

}  // namespace native_reaction_wheel
