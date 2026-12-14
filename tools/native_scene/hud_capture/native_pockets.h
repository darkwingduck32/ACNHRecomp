#pragma once

#include "native_dialogue.h"
#include "native_menu_art.h"
#include "pocket_atlas_layout.h"

#include <bit>
#include <cmath>
#include <cstdlib>

namespace native_pockets {
using native_dialogue::Page;
using native_dialogue::Rect;
using native_dialogue::U;
using native_dialogue::dialogue_root;
using native_dialogue::pane_is;
using native_dialogue::read;
using namespace std::string_view_literals;

constexpr size_t columns = 10, base_capacity = 20, max_capacity = 40;
namespace art = native_scene::pocket_atlas;

inline bool pocket_art_enabled() {
#ifdef NX_RUNTIME_DIALOGUE_ATLAS
    // The producer and viewer must both use the runtime atlas with the pocket cells.
    static const bool enabled = [] {
        const char* setting = std::getenv("NX_NATIVE_SCENE_LIVE_POCKET_ART");
        return setting && std::string_view(setting) == "1";
    }();
    return enabled;
#else
    return false;
#endif
}

struct Point { float x, y; };

inline Point position(U pane) {
    const auto matrix = read<std::array<float, 8>>(pane + 0x70);
    return {matrix[3], matrix[7]};
}

inline std::optional<Rect> pane_pixels(U pane) {
    const auto matrix = read<std::array<float, 8>>(pane + 0x70);
    const auto size = read<std::array<float, 2>>(pane + 0x50);
    // The sprite stream can represent a positive axis-aligned pane in full-screen layout space.
    if (!(size[0] > 0 && size[1] > 0 && matrix[0] > 0 && matrix[5] > 0 &&
          std::abs(matrix[1]) < .001f && std::abs(matrix[4]) < .001f)) return {};
    const Point center{640.f + matrix[3] / 1.5f, 360.f - matrix[7] / 1.5f};
    const float dx = size[0] * matrix[0] / 3.f, dy = size[1] * matrix[5] / 3.f;
    const Rect rect{center.x - dx, center.y - dy, center.x + dx, center.y + dy};
    if (!(rect[0] >= 0 && rect[1] >= 0 && rect[2] <= 1280 && rect[3] <= 720 &&
          rect[0] < rect[2] && rect[1] < rect[3])) return {};
    return rect;
}

inline float distance_squared(Point a, Point b) {
    const float x = a.x - b.x, y = a.y - b.y;
    return x * x + y * y;
}

struct Slot { U root; size_t index; };

inline std::optional<Slot> identify_slot(U pane) {
    if (!pane) return {};
    const auto field = read<std::array<char, 13>>(pane + 0xb0);
    const auto name = std::string_view(field.data(), field.size());
    const bool extension = name.starts_with("L_BtnBag_");
    if (!extension && !name.starts_with("L_Btn_")) return {};
    const size_t prefix = extension ? 9 : 6;
    const auto tens = name[prefix], ones = name[prefix + 1];
    if (tens < '0' || tens > '1' || ones < '0' || ones > '9' || name[prefix + 2]) return {};
    if (extension) {
        pane = read<U>(pane + 0x18);
        if (!pane_is(pane, "N_Bag_00")) return {};
    }
    constexpr std::array path{"N_ModeItemSel_00"sv, "N_ModeBag_00"sv, "N_Loop_00"sv, "N_Null_00"sv,
                              "N_InOut_00"sv, "N_Size_01"sv, "N_Main_00"sv, "RootPane"sv};
    const U root = dialogue_root(pane, path);
    if (!root) return {};
    return Slot{root, size_t(tens - '0') * 10 + size_t(ones - '0') + (extension ? base_capacity : 0)};
}

struct NamedItem { Point anchor; Page name; };
struct ItemIcon { Rect rect{}; uint32_t texture{}; uint8_t opacity{}; };

struct WalletPane { Rect rect; uint8_t opacity; };

struct Wallet {
    std::optional<WalletPane> normal, selected, icon;
    std::optional<Page> amount;

    bool focused() const {
        return selected && (!normal || selected->opacity > normal->opacity);
    }
};

struct Sample {
    U frame = 0, root = 0;
    uint64_t visible = 0, measured = 0, occupied = 0, equipped = 0, expanded = 0;
    uint8_t opacity = 0;
    std::array<Point, max_capacity> positions{};
    std::array<uint16_t, max_capacity> quantities{};
    std::array<ItemIcon, max_capacity> item_icons{};
    std::array<std::optional<Rect>, art::panels.size()> panels;
    std::array<std::optional<Rect>, max_capacity> slot_rects, equipped_rects;
    std::optional<Rect> cursor_rect;
    std::optional<NamedItem> item;
    std::optional<Point> cursor;
    Wallet wallet;
    bool conflict = false;
};

inline std::mutex mutex;
inline std::array<Sample, 4> samples;

template<class PaneSample, size_t Count>
const PaneSample* latest_pane_sample(const std::array<PaneSample, Count>& ring, U frame) {
    // The game can evaluate these panes every four source frames. Use a newer
    // sample even when it is incomplete, and expire state when evaluation stops.
    for (U age = 0; age < Count && age < frame; ++age) {
        const U observed = frame - age;
        const auto& candidate = ring[observed % Count];
        if (candidate.frame == observed) return &candidate;
    }
    return nullptr;
}

inline Sample& sample_for(U frame, U root) {
    auto& sample = samples[frame % samples.size()];
    if (sample.frame != frame) sample = Sample{frame, root};
    if (!sample.root) sample.root = root;
    else if (root && sample.root != root) sample.conflict = true;
    return sample;
}

inline uint16_t stack_quantity(U pane) {
    const auto text = native_dialogue::read_page(pane);
    if (!text || text->size > 3) return 0;
    unsigned count = 0;
    for (const char16_t code : std::u16string_view(text->text.data(), text->size)) {
        if (code < u'0' || code > u'9') return 0;
        count = count * 10 + unsigned(code - u'0');
    }
    return static_cast<uint16_t>(count);
}

inline void observe_chrome(U frame, U pane, std::string_view label) {
    constexpr std::array panel_names{"P_Base20_00\0"sv, "P_Base30_00\0"sv, "P_Base40_00\0"sv};
    const auto panel = std::ranges::find_if(panel_names, [&](auto name) { return label.starts_with(name); });
    if (panel != panel_names.end()) {
        constexpr std::array base_names{"N_BaseIn_00"sv, "N_BaseIn_01"sv, "N_BaseIn_02"sv};
        constexpr std::array size_names{"N_20_00"sv, "N_30_00"sv, "N_40_00"sv};
        const auto row = size_t(panel - panel_names.begin());
        const std::array path{base_names[row], size_names[row], "N_ChgScale_00"sv, "N_Capture_00"sv,
                              "N_Size_00"sv, "N_Main_00"sv, "RootPane"sv};
        const auto root = dialogue_root(pane, path);
        if (!root) return;
        const auto rect = pane_pixels(pane);
        if (!rect) return;
        std::lock_guard lock(mutex);
        if (native_capture::frame() == frame) sample_for(frame, root).panels[row] = rect;
    } else if (label.starts_with("P_Cursor_00\0"sv)) {
        constexpr std::array path{"N_Loop_00"sv, "N_Cursor_00"sv, "N_Normal_00"sv,
                                  "W_Resize_00"sv, "N_Select_00"sv, "RootPane"sv};
        if (!dialogue_root(pane, path)) return;
        const auto rect = pane_pixels(pane);
        if (!rect) return;
        std::lock_guard lock(mutex);
        if (native_capture::frame() == frame) sample_for(frame, 0).cursor_rect = rect;
    }
}

inline void observe_item_icon(U frame, U pane, uint8_t opacity) {
    constexpr std::array path{"N_Btn_01"sv, "N_Icon_00"sv, "N_IconOff_04"sv, "N_Valid_00"sv};
    const auto valid = dialogue_root(pane, path);
    if (!valid) return;
    const auto slot = identify_slot(read<U>(valid + 0x18));
    if (!slot) return;
    const auto texture = native_menu_art::pocket_icon(pane);
    const auto pixels = pane_pixels(pane);
    if (!texture || !pixels) return;
    std::lock_guard lock(mutex);
    if (native_capture::frame() == frame)
        sample_for(frame, slot->root).item_icons[slot->index] = {*pixels, texture, opacity};
}

inline void observe_wallet(U frame, U pane, U type, std::string_view name, uint8_t opacity) {
    const bool icon = type == 0x4a87220 && name == "P_Icon_00";
    const bool amount = (type == 0x4a875b8 || type == 0x4a87a00) && name == "T_Num_00";
    const bool normal = type == 0x4a88798 && name == "W_BaseStripe_00";
    const bool selected = type == 0x4a88798 && name == "W_BaseStripe_01";
    if (!icon && !amount && !normal && !selected) return;

    const U parent = read<U>(pane + 0x18);
    U wallet_child = parent;
    if (amount || normal || selected) {
        if (!pane_is(parent, amount ? "L_BellCounter_00" : normal ? "N_Select_01" : "N_Select_00")) return;
        wallet_child = read<U>(parent + 0x18);
    }
    if (!pane_is(wallet_child, "N_Scale_00")) return;
    constexpr std::array path{"L_BellBtn_00"sv, "N_Bell_00"sv, "N_Bag_02"sv, "N_Mode_02"sv,
                              "N_InOutEtc_01"sv, "N_Main_00"sv, "RootPane"sv};
    const U root = dialogue_root(wallet_child, path);
    if (!root || !(read<uint8_t>(pane + 0x58) & 1)) return;

    if (amount) {
        const auto label = native_dialogue::read_page(pane);
        if (!label || !label->size || label->size > 15) return;
        std::lock_guard lock(mutex);
        if (native_capture::frame() == frame) sample_for(frame, root).wallet.amount = label;
        return;
    }
    // Use the pane's original centre and scale. The sprite stream draws a rectangle.
    const auto matrix = read<std::array<float, 8>>(pane + 0x70);
    const auto size = read<std::array<float, 2>>(pane + 0x50);
    const Point center{640.f + matrix[3] / 1.5f, 360.f - matrix[7] / 1.5f};
    const float dx = size[0] * std::hypot(matrix[0], matrix[4]) / 3.f;
    const float dy = size[1] * std::hypot(matrix[1], matrix[5]) / 3.f;
    const Rect bounds{center.x - dx, center.y - dy, center.x + dx, center.y + dy};
    if (!(dx > 8 && dy > 4 && bounds[0] >= 0 && bounds[1] >= 0 && bounds[2] <= 1280 && bounds[3] <= 720)) return;
    std::lock_guard lock(mutex);
    if (native_capture::frame() != frame) return;
    auto& wallet = sample_for(frame, root).wallet;
    (icon ? wallet.icon : normal ? wallet.normal : wallet.selected) = WalletPane{bounds, opacity};
}

inline void observe(U pane, U base) {
    const U frame = native_capture::frame();
    if (!pane || !native_dialogue::observing(frame)) return;
    const U type = nx::ld<U>(pane) - base;
    const bool part = type == 0x4a8f128 || type == 0x4a88bd8 || type == 0x4a75fc8;
    if (!part && type != 0x4a875b8 && type != 0x4a85590 && type != 0x4a87220 &&
        type != 0x4a87a00 && type != 0x4a88798) return;
    const auto name = read<std::array<char, 25>>(pane + 0xb0);
    const std::string_view label(name.data(), name.size());
    const auto opacity = nx::ld<uint8_t>(pane + 0x5a);
    const bool authored = pocket_art_enabled();
    if (authored && opacity) observe_wallet(frame, pane, type, label.substr(0, label.find('\0')), opacity);
    if (authored && type == 0x4a87220 && opacity) {
        if (label.starts_with("P_Icon_00\0"sv)) observe_item_icon(frame, pane, opacity);
        else observe_chrome(frame, pane, label);
    }
    if (type == 0x4a875b8 && opacity && (label.starts_with("T_Name_00\0"sv) || label.starts_with("T_Name_01\0"sv))) {
        const U text_pane = pane;
        if (label.starts_with("T_Name_01\0"sv)) {
            pane = read<U>(pane + 0x18);
            if (!pane_is(pane, "T_Name_00")) return;
        }
        constexpr std::array path{"N_Rotate_00"sv, "N_Invalid_00"sv, "N_Pos_00"sv,
                                  "N_InOut_00"sv, "L_ItemBalloon_00"sv};
        constexpr std::array parents{"N_InOut_01"sv, "RootPane"sv};
        const U balloon = dialogue_root(pane, path);
        const U root = balloon ? dialogue_root(balloon, parents) : 0;
        if (!root) return;
        const auto text = native_dialogue::read_page(text_pane);
        if (!text) return;
        const auto anchor = position(balloon);
        std::lock_guard lock(mutex);
        if (native_capture::frame() == frame) sample_for(frame, root).item = NamedItem{anchor, *text};
        return;
    }
    if (type == 0x4a85590 && opacity && label.starts_with("N_Cursor_00\0"sv)) {
        constexpr std::array path{"N_Normal_00"sv, "W_Resize_00"sv, "N_Select_00"sv, "RootPane"sv};
        if (!dialogue_root(pane, path)) return;
        const auto anchor = position(pane);
        std::lock_guard lock(mutex);
        if (native_capture::frame() == frame) sample_for(frame, 0).cursor = anchor;
        return;
    }

    const bool valid = type == 0x4a85590 && label.starts_with("N_Valid_00\0"sv);
    const bool selected = type == 0x4a85590 && opacity && label.starts_with("N_Select_03\0"sv);
    const bool equipped = type == 0x4a87220 && opacity && label.starts_with("P_Equip_00\0"sv);
    const bool stack = type == 0x4a87a00 && opacity && label.starts_with("T_Num_00\0"sv);
    U slot = part && opacity ? pane : 0;
    if (valid) slot = read<U>(pane + 0x18);
    if (selected) {
        const U parent = read<U>(pane + 0x18);
        if (!pane_is(parent, "N_Valid_00")) return;
        slot = read<U>(parent + 0x18);
    }
    if (equipped) {
        constexpr std::array path{"N_null_00"sv, "N_Equip_02"sv, "N_SelectEquip_00"sv,
                                  "N_IconOff_00"sv, "N_Valid_00"sv};
        const auto parent = dialogue_root(pane, path);
        if (!parent) return;
        slot = read<U>(parent + 0x18);
    }
    if (stack) {
        constexpr std::array path{"N_Select_03"sv, "N_Valid_00"sv};
        const auto parent = dialogue_root(pane, path);
        if (!parent) return;
        slot = read<U>(parent + 0x18);
    }
    const auto key = identify_slot(slot);
    if (!key) return;
    const auto anchor = part ? position(pane) : Point{};
    const auto rect = authored && (part || equipped) ? pane_pixels(pane) : std::nullopt;
    const bool focused = selected && read<float>(pane + 0x70) > .97f * read<float>(slot + 0x70);
    const auto quantity = stack ? stack_quantity(pane) : 0;
    std::lock_guard lock(mutex);
    if (native_capture::frame() != frame) return;
    auto& sample = sample_for(frame, key->root);
    const uint64_t bit = uint64_t{1} << key->index;
    if (part) {
        sample.visible |= bit;
        sample.positions[key->index] = anchor;
        sample.slot_rects[key->index] = rect;
        sample.opacity = std::max(sample.opacity, opacity);
    }
    if (valid) {
        sample.measured |= bit;
        if (opacity) sample.occupied |= bit;
    }
    if (focused) sample.expanded |= bit;
    if (equipped) {
        sample.equipped |= bit;
        sample.equipped_rects[key->index] = rect;
    }
    if (quantity) sample.quantities[key->index] = static_cast<uint16_t>(quantity);
}

inline int focus_slot(const Sample& sample, size_t capacity) {
    const auto expanded = sample.expanded & sample.visible;
    if (std::has_single_bit(expanded)) return std::countr_zero(expanded);
    if (!sample.cursor) return -1;
    // LCursor is positioned beside the slot. Its world-space offset stays constant when the grid moves.
    const Point target{sample.cursor->x - 37.57f, sample.cursor->y + 37.57f};
    int focus = -1;
    float nearest = 32.f * 32.f;
    for (size_t index = 0; index < capacity; ++index) {
        const float distance = distance_squared(target, sample.positions[index]);
        if (!(distance < nearest)) continue;
        nearest = distance;
        focus = static_cast<int>(index);
    }
    return focus;
}

struct Result {
    unsigned capacity;
    uint64_t occupied, equipped;
    int focused;
    unsigned quantity = 0;
    std::optional<Page> item;
    U observed_frame = 0;
    std::optional<Page> wallet_amount;
    bool wallet_focused = false;
};

inline void append_wallet(native_dialogue::NativeSceneLiveSpriteList& sprites, const Wallet& wallet,
                          const std::optional<Rect>& cursor_rect) {
    const bool focused = wallet.focused();
    const auto& base = focused ? wallet.selected : wallet.normal;
    if (!base || !wallet.amount) return;
    const auto& rect = base->rect;
    const float cx = (rect[0] + rect[2]) * .5f, cy = (rect[1] + rect[3]) * .5f;
    const float alpha = base->opacity / 255.f;
    const Rect cream{1.f, .95f, .77f, alpha};
    const Rect gold = focused ? Rect{.77f, .60f, .16f, alpha} : Rect{.66f, .53f, .21f, alpha};
    native_dialogue::sprite(sprites, rect, art::uv(art::wallet_base), cream);
    native_dialogue::sprite(sprites, {rect[0] + 3, rect[1] + 3, rect[2] - 3, rect[3] - 3}, art::uv(art::wallet_base), gold);
    if (wallet.icon)
        native_dialogue::sprite(sprites, wallet.icon->rect, art::uv(art::wallet_icon), {1, 1, 1, wallet.icon->opacity / 255.f});

    const std::u16string_view amount(wallet.amount->text.data(), wallet.amount->size);
    float width = 0;
    for (const auto code : amount) width += native_dialogue::find_glyph(code).box[4];
    if (width > 0) {
        const float scale = std::min(.8f, (rect[2] - rect[0] - 16.f) / width);
        native_dialogue::label_sprites(sprites, amount, cx - width * scale * .5f, rect[2] - 3, cy + 8, cream, scale);
    }
    if (focused && cursor_rect)
        native_dialogue::sprite(sprites, *cursor_rect, art::uv(art::cursor), {1, 1, 1, alpha});
}

inline std::optional<Result> append(U frame, native_dialogue::NativeSceneLiveSpriteList& sprites) {
    if (!native_dialogue::observing(frame)) return {};
    Sample sample;
    {
        std::lock_guard lock(mutex);
        const auto* current = latest_pane_sample(samples, frame);
        if (!current || current->conflict || !current->opacity) return {};
        sample = *current;
    }
    const unsigned capacity = std::popcount(sample.visible);
    if (capacity < base_capacity || capacity > max_capacity || capacity % columns ||
        sample.visible != (uint64_t{1} << capacity) - 1 || (sample.measured & sample.visible) != sample.visible) return {};
    Result result{capacity, sample.occupied & sample.visible, sample.equipped & sample.visible, focus_slot(sample, capacity)};
    result.observed_frame = sample.frame;
    result.wallet_amount = sample.wallet.amount;
    result.wallet_focused = sample.wallet.focused();
    if (result.wallet_focused) result.focused = -1;
    if (result.focused >= 0) {
        const auto index = size_t(result.focused);
        result.quantity = sample.quantities[index];
        if (sample.item && distance_squared(sample.item->anchor, sample.positions[index]) < 16.f * 16.f)
            result.item = sample.item->name;
    }

    constexpr float left = 209, top = 82, right = 1071, grid_left = 235, grid_top = 142;
    const float detail = grid_top + float(capacity / columns) * 51 + 27;
    const float alpha = float(sample.opacity) / 255.f;
    const bool authored = pocket_art_enabled();
    const size_t panel_index = (capacity - base_capacity) / columns;
    const auto& live_panel = sample.panels[panel_index];
    const bool live_layout = authored && live_panel && (*live_panel)[2] - (*live_panel)[0] >= 400 &&
        std::ranges::all_of(std::span(sample.slot_rects).first(capacity), [&](const auto& rect) {
            return rect && (*rect)[0] >= (*live_panel)[0] && (*rect)[1] >= (*live_panel)[1] + 36 &&
                   (*rect)[2] <= (*live_panel)[2] && (*rect)[3] <= (*live_panel)[3] - 24 &&
                   (*rect)[2] - (*rect)[0] >= 40 && (*rect)[3] - (*rect)[1] >= 36;
        });
    const Rect panel_rect = live_layout ? *live_panel : Rect{left, top, right, detail + 20};
    const float text_left = panel_rect[0] + 26, text_right = panel_rect[2] - 26;
    const Rect ink{.93f, .96f, .96f, alpha}, muted{.65f, .75f, .78f, alpha}, accent{.59f, .94f, .81f, alpha};
    const Rect art_ink{.32f, .26f, .18f, alpha};
    const auto chrome = [&](Rect bounds, art::Cell cell, const Rect& color) {
        native_dialogue::sprite(sprites, bounds, authored ? art::uv(cell) : native_dialogue::panel_uv, color);
    };
    const auto text = [&](std::u16string_view label, float x, float limit, float baseline, const Rect& color, float scale = 1.f) {
        native_dialogue::label_sprites(sprites, label, x, limit, baseline, color, scale);
    };
    const Rect white{1, 1, 1, alpha};
    chrome(panel_rect, art::panels[panel_index], white);
    text(u"Pockets", text_left, text_right, panel_rect[1] + 34, authored ? art_ink : ink);
    text(u"Space  Actions     Shift  Back", panel_rect[2] - 352, text_right, panel_rect[1] + 34,
         authored ? art_ink : muted, authored ? .75f : 1.f);
    std::optional<Rect> cursor;
    for (size_t index = 0; index < capacity; ++index) {
        const uint64_t bit = uint64_t{1} << index;
        const float x = grid_left + float(index % columns) * 81.5f;
        const float y = grid_top + float(index / columns) * 51;
        const auto rect = live_layout ? *sample.slot_rects[index] : Rect{x, y, x + 72, y + 44};
        const bool focused = static_cast<int>(index) == result.focused;
        const bool filled = (result.occupied & bit) != 0;
        const Rect color = focused ? accent : (filled ? ink : Rect{.55f, .65f, .72f, alpha});
        const Rect art_slot{1, 1, 1, alpha * (filled ? .95f : .45f)};
        chrome(rect, art::slot, authored ? art_slot : color);
        if (authored) {
            const float cx = (rect[0] + rect[2]) * .5f, cy = (rect[1] + rect[3]) * .5f;
            const auto& item = sample.item_icons[index];
            const auto& slot_rect = sample.slot_rects[index];
            if (filled && item.texture && slot_rect) {
                const auto& source = *slot_rect;
                const float sx = (rect[2] - rect[0]) / (source[2] - source[0]);
                const float sy = (rect[3] - rect[1]) / (source[3] - source[1]);
                const float scale = std::min(sx, sy);
                const float source_x = (source[0] + source[2]) * .5f, source_y = (source[1] + source[3]) * .5f;
                const Rect bounds{cx + (item.rect[0] - source_x) * scale,
                                  cy + (item.rect[1] - source_y) * scale,
                                  cx + (item.rect[2] - source_x) * scale,
                                  cy + (item.rect[3] - source_y) * scale};
                native_dialogue::sprite(sprites, bounds, {0, 0, 1, 1}, {1, 1, 1, float(item.opacity) / 255.f});
                sprites.back().texture = item.texture;
            } else if (filled) {
                text(u"?", cx - 7, cx + 20, cy + 6, art_ink, .7f);
            }
            if (result.equipped & bit) {
                const Rect badge{rect[0] + 2, rect[1] + 2, rect[0] + 23, rect[1] + 23};
                chrome(live_layout ? sample.equipped_rects[index].value_or(badge) : badge, art::equipped, white);
            }
            if (focused) {
                cursor = Rect{rect[2] - 25, rect[3] - 24, std::min(1280.f, rect[2] + 7), std::min(720.f, rect[3] + 8)};
                if (live_layout && sample.cursor_rect) {
                    const auto& live = *sample.cursor_rect;
                    const Point center{(live[0] + live[2]) * .5f, (live[1] + live[3]) * .5f};
                    if (distance_squared(center, {cx, cy}) < 64.f * 64.f) cursor = live;
                }
            }
        }
        const unsigned count = sample.quantities[index];
        if (filled && count > 1) {
            std::array<char16_t, 3> digits{};
            const auto length = count >= 100 ? 3u : (count >= 10 ? 2u : 1u);
            unsigned value = count;
            for (size_t digit = length; digit-- > 0; value /= 10) digits[digit] = char16_t(u'0' + value % 10);
            if (authored) {
                text({digits.data(), length}, rect[2] - 12.f * length - 3.f, rect[2], rect[3] - 3, art_ink, .55f);
            } else {
                text({digits.data(), length}, x + 29, x + 70, y + 29, color);
            }
        } else if (filled && !authored) {
            text((result.equipped & bit) ? u"E" : u"o", x + 29, x + 60, y + 29, color);
        }
        if (focused && !authored) text(u">", x + 9, x + 25, y + 29, accent);
    }
    if (cursor) chrome(*cursor, art::cursor, white);
    const auto detail_baseline = panel_rect[3] - 20;
    if (result.item) {
        text({result.item->text.data(), result.item->size}, text_left, text_right, detail_baseline,
             authored ? art_ink : ink);
    } else if (result.focused >= 0 && !(result.occupied & (uint64_t{1} << result.focused))) {
        text(u"Empty slot", text_left, text_right, detail_baseline, authored ? art_ink : muted);
    }
    if (authored) append_wallet(sprites, sample.wallet, sample.cursor_rect);
    return result;
}
}  // namespace native_pockets
