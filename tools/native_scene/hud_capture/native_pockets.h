#pragma once

#include "native_dialogue.h"

#include <bit>
#include <cmath>

namespace native_pockets {
using native_dialogue::Page;
using native_dialogue::Rect;
using native_dialogue::U;
using native_dialogue::dialogue_root;
using native_dialogue::pane_is;
using native_dialogue::read;
using namespace std::string_view_literals;

constexpr size_t columns = 10, base_capacity = 20, max_capacity = 40;

struct Point { float x, y; };

inline Point position(U pane) {
    const auto matrix = read<std::array<float, 8>>(pane + 0x70);
    return {matrix[3], matrix[7]};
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

struct Sample {
    U frame = 0, root = 0;
    uint64_t visible = 0, measured = 0, occupied = 0, equipped = 0, expanded = 0;
    uint8_t opacity = 0;
    std::array<Point, max_capacity> positions{};
    std::array<uint16_t, max_capacity> quantities{};
    std::optional<NamedItem> item;
    std::optional<Point> cursor;
    bool conflict = false;
};

inline std::mutex mutex;
inline std::array<Sample, 4> samples;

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

inline void observe(U pane, U base) {
    const U frame = native_capture::frame();
    if (!pane || !native_dialogue::observing(frame)) return;
    const U type = nx::ld<U>(pane) - base;
    const bool part = type == 0x4a8f128 || type == 0x4a88bd8 || type == 0x4a75fc8;
    if (!part && type != 0x4a875b8 && type != 0x4a85590 && type != 0x4a87220 && type != 0x4a87a00) return;
    const auto name = read<std::array<char, 25>>(pane + 0xb0);
    const std::string_view label(name.data(), name.size());
    const auto opacity = nx::ld<uint8_t>(pane + 0x5a);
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
    const bool focused = selected && read<float>(pane + 0x70) > .97f * read<float>(slot + 0x70);
    const auto quantity = stack ? stack_quantity(pane) : 0;
    std::lock_guard lock(mutex);
    if (native_capture::frame() != frame) return;
    auto& sample = sample_for(frame, key->root);
    const uint64_t bit = uint64_t{1} << key->index;
    if (part) {
        sample.visible |= bit;
        sample.positions[key->index] = anchor;
        sample.opacity = std::max(sample.opacity, opacity);
    }
    if (valid) {
        sample.measured |= bit;
        if (opacity) sample.occupied |= bit;
    }
    if (focused) sample.expanded |= bit;
    if (equipped) sample.equipped |= bit;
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
};

inline std::optional<Result> append(U frame, native_dialogue::NativeSceneLiveSpriteList& sprites) {
    if (!native_dialogue::observing(frame)) return {};
    Sample sample;
    {
        std::lock_guard lock(mutex);
        const auto& current = samples[frame % samples.size()];
        if (current.frame != frame || current.conflict || !current.opacity) return {};
        sample = current;
    }
    const unsigned capacity = std::popcount(sample.visible);
    if (capacity < base_capacity || capacity > max_capacity || capacity % columns ||
        sample.visible != (uint64_t{1} << capacity) - 1 || (sample.measured & sample.visible) != sample.visible) return {};
    Result result{capacity, sample.occupied & sample.visible, sample.equipped & sample.visible, focus_slot(sample, capacity)};
    if (result.focused >= 0) {
        const auto index = size_t(result.focused);
        result.quantity = sample.quantities[index];
        if (sample.item && distance_squared(sample.item->anchor, sample.positions[index]) < 16.f * 16.f)
            result.item = sample.item->name;
    }

    constexpr float left = 209, top = 82, right = 1071, grid_left = 235, grid_top = 142;
    const float detail = grid_top + float(capacity / columns) * 51 + 27;
    const float alpha = float(sample.opacity) / 255.f;
    const Rect ink{.93f, .96f, .96f, alpha}, muted{.65f, .75f, .78f, alpha}, accent{.59f, .94f, .81f, alpha};
    const auto panel = [&](Rect bounds, const Rect& color) {
        native_dialogue::sprite(sprites, bounds, native_dialogue::panel_uv, color);
    };
    const auto text = [&](std::u16string_view label, float x, float limit, float baseline, const Rect& color) {
        native_dialogue::label_sprites(sprites, label, x, limit, baseline, color);
    };
    panel({left, top, right, detail + 20}, {1, 1, 1, alpha});
    text(u"Pockets", grid_left, right - 26, top + 34, ink);
    text(u"Space  Actions     Shift  Back", right - 352, right - 26, top + 34, muted);
    for (size_t index = 0; index < capacity; ++index) {
        const uint64_t bit = uint64_t{1} << index;
        const float x = grid_left + float(index % columns) * 81.5f;
        const float y = grid_top + float(index / columns) * 51;
        const bool focused = static_cast<int>(index) == result.focused;
        const bool filled = (result.occupied & bit) != 0;
        const Rect color = focused ? accent : (filled ? ink : Rect{.55f, .65f, .72f, alpha});
        panel({x, y, x + 72, y + 44}, color);
        const unsigned count = sample.quantities[index];
        if (filled && count > 1) {
            std::array<char16_t, 3> digits{};
            const auto length = count >= 100 ? 3u : (count >= 10 ? 2u : 1u);
            unsigned value = count;
            for (size_t digit = length; digit-- > 0; value /= 10) digits[digit] = char16_t(u'0' + value % 10);
            text({digits.data(), length}, x + 29, x + 70, y + 29, color);
        } else if (filled) {
            text((result.equipped & bit) ? u"E" : u"o", x + 29, x + 60, y + 29, color);
        }
        if (focused) text(u">", x + 9, x + 25, y + 29, accent);
    }
    if (result.item) {
        text({result.item->text.data(), result.item->size}, grid_left, right - 26, detail, ink);
    } else if (result.focused >= 0 && !(result.occupied & (uint64_t{1} << result.focused))) {
        text(u"Empty slot", grid_left, right - 26, detail, muted);
    }
    return result;
}
}  // namespace native_pockets
