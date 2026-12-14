#pragma once

#include "native_menu_art.h"
#include "native_road_picker.h"
#include "tool_ring_atlas.h"

namespace native_tool_ring {

using namespace native_road_picker;
namespace art = native_scene::tool_ring_atlas;

struct Tile {
    Bounds rect{};
    std::array<uint8_t, 3> pigment{};
    uint8_t alpha{};
};

struct Slot {
    Tile base, icon, halo, equipped, cursor, capture_panel, arrow;
    uint32_t item{};
    bool occupied{};
};

struct Wheel {
    U frame{}, root{};
    std::array<Slot, 8> slots;
    Tile label;
    Text title;
    float title_width{};
};

inline std::mutex mutex;
inline std::array<Wheel, 4> wheels;

inline int slot_index(std::string_view tag, std::string_view prefix) {
    return tag.size() == prefix.size() + 1 && tag.starts_with(prefix) && tag.back() >= '0' && tag.back() <= '7'
        ? tag.back() - '0' : -1;
}

inline U ring_part(U pane, int& index) {
    for (unsigned depth = 0; pane && depth < 18; ++depth, pane = parent(pane)) {
        if (!(read<uint8_t>(pane + 0x58) & 1)) return 0;
        const auto field = pane_name(pane);
        const auto label = field.name();
        if (const auto slot = slot_index(label, "L_Btn_0"); slot >= 0) index = slot;
        if (label == "L_RingTool_00") return pane;
    }
    return 0;
}

inline void observe(U pane) {
    const U frame = native_capture::frame();
    if (!pane || !observing(frame)) return;
    const auto field = pane_name(pane);
    const auto name = field.name();
    const bool occupied = name == "P_Capture_00";
    const bool empty = name == "P_CaptureInv_00";
    const bool icon = name == "P_Icon_00" || name == "P_IconActiveReg_00";
    const bool crossed = name == "P_IconInv_00";
    const bool label = name == "P_Cap_00" || name == "T_Name_00" || name == "W_Base_00";
    const bool equip = name == "P_Equip_00";
    const bool cursor = name == "P_Cursor_00";
    const bool panel = name == "P_Base_01";
    const bool arrow = name == "P_Kuchibashi_00";
    const int halo_slot = std::max(slot_index(name, "P_Ef_0"), slot_index(name, "P_InvEf_0"));
    if (!occupied && !empty && !icon && !crossed && !label && !equip && !cursor && !panel && !arrow && halo_slot < 0) return;

    const auto alpha = read<uint8_t>(pane + 0x5a);
    if (!alpha) return;
    int index = halo_slot;
    const auto root = ring_part(pane, index);
    if (!root || (index < 0 && !label) || (index >= 0 && label)) return;
    const auto bounds = name == "T_Name_00" ? std::optional{Bounds{}} : solved_bounds(pane);
    if (!bounds) return;
    const auto material = name.starts_with("P_") ? read<U>(pane + 0xd8) : 0;
    const Tile picture{*bounds, material ? read<std::array<uint8_t, 3>>(material + 0xc) :
                                               std::array<uint8_t, 3>{255, 255, 255}, alpha};
    uint32_t item{};
    if (icon) {
        const auto maps = material ? read<uint32_t>(material + 0x14) & 3 : 0;
        if (maps) item = native_menu_art::dynamic_icon(native_menu_art::picture_texture(pane, maps));
        if (!item && maps == 2) item = native_menu_art::pocket_icon(pane);
    }
    const auto text = name == "T_Name_00" ? read_text(pane, *bounds) : Text{};
    std::lock_guard lock(mutex);
    auto& wheel = wheels[frame % wheels.size()];
    if (wheel.frame > frame) return;
    if (wheel.frame != frame) wheel = Wheel{frame, root};
    if (wheel.root != root) return;
    if (label) {
        if (name == "P_Cap_00") wheel.label = picture;
        else if (name == "W_Base_00") wheel.title_width = (*bounds)[2] - (*bounds)[0];
        else wheel.title = text;
        return;
    }
    auto& slot = wheel.slots[size_t(index)];
    if (occupied || empty) {
        slot.base = picture;
        slot.occupied = occupied;
    } else if (icon || crossed) {
        if (crossed || item) {
            slot.icon = picture;
            slot.item = item;
        }
    } else if (equip) slot.equipped = picture;
    else if (cursor) slot.cursor = picture;
    else if (panel) slot.capture_panel = picture;
    else if (arrow) slot.arrow = picture;
    else slot.halo = picture;
}

inline void sprite(std::vector<NativeSceneLiveSprite>& sprites, uint32_t texture, const Bounds& rect,
                   const Bounds& uv, const Bounds& rgba) {
    if (!(rect[0] >= 0.f && rect[1] >= 0.f && rect[2] <= 1.f && rect[3] <= 1.f && rect[0] < rect[2] && rect[1] < rect[3])) return;
    NativeSceneLiveSprite item{texture};
    std::ranges::copy(rect, item.rect);
    std::ranges::copy(uv, item.uv);
    std::ranges::copy(rgba, item.rgba);
    sprites.push_back(item);
}

inline Bounds tint(const Tile& tile) {
    Bounds rgba{0, 0, 0, tile.alpha / 255.f};
    for (unsigned i = 0; i < 3; ++i) {
        const float value = tile.pigment[i] / 255.f;
        rgba[i] = value <= .0031308f ? value * 12.92f : 1.055f * std::pow(value, 1.f / 2.4f) - .055f;
    }
    return rgba;
}

inline void append(U frame, std::vector<NativeSceneLiveSprite>& sprites) {
    if (!observing(frame)) return;
    Wheel wheel;
    {
        std::lock_guard lock(mutex);
        wheel = wheels[frame % wheels.size()];
    }
    if (wheel.frame != frame || !std::ranges::any_of(wheel.slots, [](const Slot& slot) { return slot.base.alpha > 0; })) return;
    const auto paint = [&](const Tile& tile, art::Cell cell) {
        if (tile.alpha) sprite(sprites, art::texture, tile.rect, art::uv(cell), tint(tile));
    };
    unsigned present = 0, occupied = 0, icons = 0, equipped = 0;
    for (unsigned i = 0; i < wheel.slots.size(); ++i) {
        const auto& slot = wheel.slots[i];
        paint(slot.halo, art::halo);
        paint(slot.base, art::cloud);
        if (slot.base.alpha && slot.arrow.alpha && slot.capture_panel.alpha) {
            auto arrow = slot.arrow;
            const auto& from = slot.capture_panel.rect;
            const auto& to = slot.base.rect;
            for (unsigned j = 0; j < arrow.rect.size(); ++j) {
                const auto axis = j % 2;
                arrow.rect[j] = std::lerp(to[axis], to[axis + 2],
                    (arrow.rect[j] - from[axis]) / (from[axis + 2] - from[axis]));
            }
            paint(arrow, art::arrow);
        }
        if (slot.base.alpha) present |= 1u << i;
        if (slot.occupied) occupied |= 1u << i;
        if (slot.item && slot.icon.alpha) {
            constexpr Bounds full{0, 0, 1, 1};
            sprite(sprites, slot.item, slot.icon.rect, full, {1, 1, 1, slot.icon.alpha / 255.f});
            icons |= 1u << i;
        } else if (!slot.occupied) paint(slot.icon, art::empty);
        paint(slot.equipped, art::equipped);
        if (slot.cursor.alpha)
            sprite(sprites, art::texture, slot.cursor.rect, art::uv(art::cursor),
                   {1, 1, 1, slot.cursor.alpha / 255.f});
        if (slot.equipped.alpha) equipped |= 1u << i;
    }
    uint64_t title_key = 0;
    if (wheel.label.alpha && wheel.title.size && wheel.title_width > 0.f) {
        auto label = wheel.label;
        const auto& box = label.rect;
        const float x = (box[0] + box[2]) * .5f, y = (box[1] + box[3]) * .5f;
        const float width = wheel.title_width * .8f, height = (box[3] - box[1]) * .8f;
        label.rect = {x - width * .5f, y - height * .5f, x + width * .5f, y + height * .5f};
        paint(label, art::title);
        float advance = 0.f;
        for (auto c : wheel.title.view()) advance += native_dialogue::find_glyph(c).box[4];
        const float scale = advance > 0.f ? std::clamp((width * 1280.f - 16.f) / advance, 0.f, .9f) : 0.f;
        const float left = 1280.f * x - .5f * advance * scale;
        if (scale > 0.f && left > 0.f && y > 0.f && y < .95f)
            native_dialogue::label_sprites(sprites, wheel.title.view(), left, left + advance * scale + 1.f,
                                           720.f * y + 7.f, {1, 1, .89f, label.alpha / 255.f}, scale);
        title_key = 14695981039346656037ull;
        for (auto c : wheel.title.view()) title_key = (title_key ^ c) * 1099511628211ull;
    }
    append_labels(frame, 0, -1, sprites, [&](const Bounds& rect, const Bounds& uv, const Bounds& rgba) {
        sprite(sprites, atlas_texture, rect, uv, rgba);
    });
    std::fprintf(stderr, "native scene Tool Ring frame=%llu slots=%02x occupied=%02x icons=%02x equipped=%02x title=%llx\n",
                 static_cast<unsigned long long>(frame), present, occupied, icons, equipped,
                 static_cast<unsigned long long>(title_key));
}

}  // namespace native_tool_ring
