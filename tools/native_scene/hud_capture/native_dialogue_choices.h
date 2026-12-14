#pragma once

#include "native_dialogue.h"
#include "native_pockets.h"
#include "native_shop.h"

namespace native_dialogue_choices {
using native_dialogue::Page;
using native_dialogue::Rect;
using native_dialogue::U;
using native_dialogue::pane_is;
using native_dialogue::read;

inline constexpr size_t option_count = 7;
enum class Menu { dialogue, item_actions };

struct Option {
    std::optional<Page> normal, selected;
    uint8_t opacity = 0;
};

struct Sample {
    U frame = 0, root = 0;
    unsigned visible = 0;
    bool conflict = false;
    std::array<Option, option_count> options{};
};

inline std::mutex choices_mutex;
inline std::array<std::array<Sample, 4>, 2> samples;

struct Control { U root; size_t index; Menu menu; };

inline std::optional<Control> control(U pane) {
    if (!pane) return {};
    const auto name = read<std::array<char, 12>>(pane + 0xb0);
    const std::string_view label(name.data(), name.size());
    const bool actions = label.starts_with("L_SelBtn_0");
    if (!actions && !label.starts_with("L_Btn_0")) return {};
    const size_t suffix = actions ? 10 : 7;
    const char index = name[suffix];
    if (index < '0' || index > '6' || name[suffix + 1]) return {};
    const auto holder = read<U>(pane + 0x18);
    char holder_name[] = "N_SelBtn_00";
    holder_name[10] = index;
    if (!pane_is(holder, holder_name)) return {};
    using namespace std::string_view_literals;
    constexpr std::array path{"N_AdjustMax_00"sv, "N_In_00"sv, "RootPane"sv};
    constexpr std::array action_path{"N_AdjustMax_00"sv, "N_All_00"sv, "N_In_00"sv, "N_BtnNum_01"sv,
                                     "N_InOut_00"sv, "N_Re_00"sv, "N_TypeH_00"sv, "RootPane"sv};
    const auto root = actions ? native_dialogue::dialogue_root(holder, action_path) :
                                native_dialogue::dialogue_root(holder, path);
    if (!root) return {};
    return Control{root, size_t(index - '0'), actions ? Menu::item_actions : Menu::dialogue};
}

inline void observe(U pane, U base) {
    const U frame = native_capture::frame();
    if (!pane || !native_dialogue::observing(frame)) return;
    const auto type = nx::ld<U>(pane);
    const auto opacity = nx::ld<uint8_t>(pane + 0x5a);
    if (!opacity) return;
    native_shop::observe(frame, pane, type - base, opacity);
    const bool part = type == base + 0x4a8f128 || type == base + 0x4a88bd8 || type == base + 0x4a75fc8;
    if (!part && type != base + 0x4a875b8) return;

    auto button = pane;
    bool selected = false;
    if (!part) {
        selected = pane_is(pane, "T_Text_01");
        if (!selected && !pane_is(pane, "T_Text_00")) return;
        auto parent = read<U>(pane + 0x18);
        if (!pane_is(parent, selected ? "N_Decide_02" : "N_Normal_00")) return;
        if (selected) {
            parent = read<U>(parent + 0x18);
            if (!pane_is(parent, "N_Select_00")) return;
        }
        button = read<U>(parent + 0x18);
    }
    const auto entry = control(button);
    if (!entry) return;
    const auto label = part ? std::nullopt : native_dialogue::read_page(pane);
    if (!part && !label) return;

    std::lock_guard guard(choices_mutex);
    if (native_capture::frame() != frame) return;
    auto& ring = samples[size_t(entry->menu)];
    auto& sample = ring[frame % ring.size()];
    if (sample.frame != frame) sample = Sample{frame, entry->root};
    if (sample.root != entry->root) {
        sample.conflict = true;
        return;
    }
    if (part) {
        sample.visible |= 1u << entry->index;
    } else {
        auto& option = sample.options[entry->index];
        auto& existing = selected ? option.selected : option.normal;
        if (existing && existing != label) sample.conflict = true;
        existing = label;
        option.opacity = std::max(option.opacity, opacity);
    }
}

struct Result { unsigned count; int focused; uint64_t label_key; U observed_frame; };

inline std::optional<Result> append(U frame, native_dialogue::NativeSceneLiveSpriteList& sprites,
                                    Menu menu = Menu::dialogue, bool market = false) {
    if (!native_dialogue::observing(frame)) return {};
    const bool cabinet = menu == Menu::dialogue && native_shop::append(frame, sprites, market);
    const bool shop_choices = menu == Menu::dialogue && (cabinet || (market && native_pockets::pocket_art_enabled()));
    Sample sample;
    {
        std::lock_guard guard(choices_mutex);
        const auto& ring = samples[size_t(menu)];
        const auto* current = native_pockets::latest_pane_sample(ring, frame);
        if (!current || current->conflict || !current->visible) return {};
        sample = *current;
    }
    Result result{0, -1, 0, sample.frame};
    unsigned selected = 0;
    float alpha = 0;
    for (size_t i = 0; i < option_count; ++i) {
        if (!(sample.visible & (1u << i))) continue;
        const auto& option = sample.options[i];
        if (!option.normal && !option.selected) return {};
        ++result.count;
        alpha = std::max(alpha, float(option.opacity) / 255.f);
        if (option.selected) {
            ++selected;
            result.focused = int(i);
        }
    }
    if (selected != 1) result.focused = -1;
    else result.label_key = native_dialogue::page_key(*sample.options[size_t(result.focused)].selected);
    const bool actions = menu == Menu::item_actions;
    const float left = shop_choices ? 884.f : actions ? 733.f : 668.f;
    const float right = shop_choices ? 1248.f : actions ? 1071.f : 1060.f;
    const float bottom = shop_choices ? 480.f : actions ? 689.f : 494.f;
    const float row_height = shop_choices ? 54.f : 36.f;
    const float top = bottom - 43 - result.count * row_height;
    const bool authored = shop_choices || (actions && native_pockets::pocket_art_enabled());
    const auto uv = authored ? native_scene::pocket_atlas::uv(native_scene::pocket_atlas::action_panel) : native_dialogue::panel_uv;
    native_dialogue::sprite(sprites, {left, top, right, bottom}, uv, {1, 1, 1, alpha});
    if (!shop_choices)
        native_dialogue::label_sprites(sprites, u"Space  Select", left + 24, right - 24, top + 27,
                                       authored ? Rect{.36f, .27f, .18f, alpha} : Rect{.82f, .89f, .91f, alpha});
    float baseline = top + (shop_choices ? 53.f : 62.f);
    // The authored slots run from bottom to top.
    for (size_t i = option_count; i-- > 0;) {
        if (!(sample.visible & (1u << i))) continue;
        const auto& option = sample.options[i];
        const auto& page = option.selected ? *option.selected : *option.normal;
        const float opacity = float(option.opacity) / 255.f;
        const bool focused = int(i) == result.focused;
        const Rect normal = authored ? Rect{.36f, .27f, .18f, opacity} : Rect{.89f, .92f, .93f, opacity};
        const Rect highlight = authored ? Rect{.24f, .16f, .08f, opacity} : Rect{.59f, .94f, .81f, opacity};
        const Rect color = focused ? highlight : normal;
        if (focused && authored)
            native_dialogue::sprite(sprites, {left + 12, baseline - 23, left + 45, baseline + 10},
                                    native_scene::pocket_atlas::uv(native_scene::pocket_atlas::cursor), {1, 1, 1, opacity});
        else if (focused)
            native_dialogue::label_sprites(sprites, u">", left + 24, left + 46, baseline, color);
        const float scale = shop_choices ? std::min(.84f, (right - left - 71.f) /
                                              (native_shop::text_width(page, 1.f) + 1.f)) : 1.f;
        native_dialogue::label_sprites(sprites, {page.text.data(), page.reveal.value_or(page.size)},
                                       left + 48, right - 22, baseline, color, scale);
        baseline += row_height;
    }
    return result;
}

}  // namespace native_dialogue_choices
