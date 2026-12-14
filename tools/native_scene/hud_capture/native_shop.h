#pragma once

#include "native_pockets.h"

#include <initializer_list>
#include <limits>

namespace native_shop {

using native_dialogue::Page;
using native_dialogue::Rect;
using native_dialogue::U;
using native_dialogue::pane_is;
using native_dialogue::read;
using native_dialogue::NativeSceneLiveSpriteList;
using namespace std::string_view_literals;
namespace art = native_scene::pocket_atlas;

struct Label { Page page; Rect rect; };
struct Item {
    native_pockets::ItemIcon icon;
    std::optional<Label> price;
};

struct Sample {
    U frame{};
    std::optional<Rect> panel, clip, wallet, wallet_icon;
    std::optional<Label> category, selected, balance;
    std::array<Item, 64> items;
    uint8_t opacity{}, wallet_opacity{};
};

inline std::mutex mutex;
inline std::array<Sample, 4> samples;

inline U parent(U pane) { return pane ? read<U>(pane + 0x18) : 0; }

inline U ancestor(U pane, std::span<const std::string_view> path) {
    if (pane_is(parent(pane), "LazyFontPane")) pane = parent(pane);
    for (const auto name : path) {
        pane = parent(pane);
        if (!pane_is(pane, name)) return 0;
    }
    return pane;
}

// The capture layouts run their own evaluation pass. The original pane list
// still contains the title's animated translations, visibility, and bindings.
template<class Visit>
void each_child(U pane, Visit visit) {
    if (!pane) return;
    // nn::ui2d::Pane::children holds a sentinel; its nodes are Pane::link.
    const U head = pane + 0x20;
    U node = read<U>(head + 8);
    for (size_t count = 0; node >= 8 && node != head && count < 96; ++count) {
        const U child = node - 8;
        if (parent(child) != pane || visit(child)) return;
        node = read<U>(node + 8);
    }
}

inline U child(U pane, std::string_view name) {
    U result = 0;
    each_child(pane, [&](U candidate) {
        if (!pane_is(candidate, name)) return false;
        result = candidate;
        return true;
    });
    return result;
}

inline U descendant(U pane, std::initializer_list<std::string_view> path) {
    for (const auto name : path) {
        const auto direct = child(pane, name);
        pane = direct ? direct : child(child(pane, "RootPane"), name);
        if (!pane) return 0;
    }
    return pane;
}

inline U textbox(U holder, std::string_view name) {
    if (const auto pane = descendant(holder, {name})) return pane;
    return descendant(holder, {"LazyFontPane", name});
}

inline Rect window_clip(Rect rect) {
    return {std::clamp(rect[0], 0.f, 1280.f), std::clamp(rect[1], 0.f, 720.f),
            std::clamp(rect[2], 0.f, 1280.f), std::clamp(rect[3], 0.f, 720.f)};
}

inline std::optional<Rect> box(U pane, bool local) {
    if (!pane) return {};
    const auto size = read<std::array<float, 2>>(pane + 0x50);
    float x = 0, y = 0, sx = 1, sy = 1;
    if (local) {
        for (size_t depth = 0; pane; ++depth, pane = parent(pane)) {
            if (depth == 20) return {};
            const auto translate = read<std::array<float, 2>>(pane + 0x30);
            const auto scale = read<std::array<float, 2>>(pane + 0x48);
            x = x * scale[0] + translate[0];
            y = y * scale[1] + translate[1];
            sx *= scale[0];
            sy *= scale[1];
        }
    } else {
        const auto matrix = read<std::array<float, 8>>(pane + 0x70);
        x = matrix[3];
        y = matrix[7];
        sx = matrix[0];
        sy = matrix[5];
    }
    const float cx = 640.f + x / 1.5f, cy = 360.f - y / 1.5f;
    const float dx = std::abs(size[0] * sx) / 3.f, dy = std::abs(size[1] * sy) / 3.f;
    if (!(dx > 0 && dy > 0 && dx <= 1280 && dy <= 720 &&
          cx > -1280 && cx < 2560 && cy > -720 && cy < 1440)) return {};
    return Rect{cx - dx, cy - dy, cx + dx, cy + dy};
}

inline bool visible(U pane) {
    const auto flags = pane ? read<std::array<uint8_t, 2>>(pane + 0x58) : std::array<uint8_t, 2>{};
    return (flags[0] & 1) && flags[1];
}

inline bool overlaps(const Rect& a, const Rect& b) {
    return a[0] < b[2] && a[2] > b[0] && a[1] < b[3] && a[3] > b[1];
}

inline std::optional<Label> read_label(U pane, const std::optional<Rect>& rect) {
    if (!rect) return {};
    const auto page = native_dialogue::read_page(pane);
    return page ? std::optional<Label>(Label{*page, *rect}) : std::nullopt;
}

inline void read_catalog(U pattern, U root, Sample& sample) {
    sample.panel = box(pattern, true);
    const U scissor = descendant(root, {"N_InOut_01", "N_Out_00", "L_BtnList_00", "N_InOut_00", "N_Scissor_00"});
    sample.clip = box(scissor, true);
    if (sample.clip) {
        const U slides = child(scissor, "N_SlideArea_00");
        size_t count = 0;
        each_child(slides, [&](U button) {
            const U valid = descendant(button, {"N_Valid_00"});
            if (!visible(button) || !visible(valid)) return false;
            const U icon = child(valid, "P_Icon_00");
            const auto rect = box(icon, true);
            if (!rect || !overlaps(*rect, *sample.clip)) return false;
            const U price = textbox(child(valid, "N_Align_00"), "T_Price_00");
            auto& item = sample.items[count++];
            if (visible(price)) item.price = read_label(price, box(price, true));
            auto info = native_menu_art::picture_texture(icon, 2);
            if (!info) info = native_menu_art::picture_texture(icon);
            if (visible(icon)) item.icon = {*rect, native_menu_art::dynamic_icon(info), sample.opacity};
            return count == sample.items.size();
        });
    }
    const U balloon = descendant(root, {"L_ItemName_00", "N_InOut_00", "N_Pos_00", "N_Invalid_00"});
    const U rotate = child(balloon, "N_Rotate_00");
    if (visible(balloon) && visible(rotate)) {
        const U selected = textbox(rotate, "T_Name_00");
        const auto anchor = box(child(rotate, "P_Cap_00"), true);
        if (visible(selected)) sample.selected = read_label(selected, anchor);
    }
}

inline void observe(U frame, U pane, U type, uint8_t opacity) {
    const bool picture = type == 0x4a87220, text = type == 0x4a875b8, window = type == 0x4a88798;
    if ((!picture && !text && !window) || !native_pockets::pocket_art_enabled()) return;
    auto field = read<std::array<char, 25>>(pane + 0xb0);
    field.back() = 0;
    const std::string_view name(field.data());
    constexpr std::array pattern_path{"N_CapBase_00"sv, "N_Out_04"sv, "N_InOut_03"sv, "RootPane"sv};
    constexpr std::array wallet_path{"N_Pos_01"sv, "N_Align_01"sv, "N_BU_00"sv,
                                     "L_Bell_00"sv, "N_InOut_00"sv, "RootPane"sv};
    constexpr std::array category_path{"N_Center_00"sv, "N_All_00"sv};
    constexpr std::array category_base{"N_Category_00"sv, "N_CapBase_00"sv, "N_Out_04"sv, "N_InOut_03"sv};
    const U panel = window && name == "W_Pattern_00" ? ancestor(pane, pattern_path) : 0;
    const bool wallet = window && name == "W_BaseL_00" && ancestor(pane, wallet_path);
    const bool wallet_icon = picture && name == "P_Icon_00" && ancestor(pane, wallet_path);
    const bool balance = text && name == "T_Num_00" && ancestor(pane, wallet_path);
    const U category_part = text && name == "T_Category_00" ? parent(ancestor(pane, category_path)) : 0;
    const bool category = category_part && ancestor(category_part, category_base);
    if (!panel && !wallet && !wallet_icon && !balance && !category) return;

    std::lock_guard lock(mutex);
    if (native_capture::frame() != frame) return;
    auto& sample = samples[frame % samples.size()];
    if (sample.frame != frame) sample = Sample{.frame = frame};
    if (panel && !sample.panel) {
        sample.opacity = opacity;
        read_catalog(pane, panel, sample);
    }
    if (wallet) {
        sample.wallet = box(pane, false);
        sample.wallet_opacity = opacity;
    }
    if (wallet_icon) sample.wallet_icon = box(pane, false);
    if (balance) sample.balance = read_label(pane, box(pane, false));
    if (category) sample.category = read_label(pane, box(pane, true));
}

inline void append_icon(NativeSceneLiveSpriteList& sprites, const native_pockets::ItemIcon& icon, const Rect& clip) {
    if (!icon.texture || !overlaps(icon.rect, clip)) return;
    NativeSceneLiveSpriteList::value_type sprite{icon.texture};
    std::fill_n(sprite.rgba, 3, 1.f);
    sprite.rgba[3] = icon.opacity / 255.f;
    for (size_t axis = 0; axis < 2; ++axis) {
        const float first = std::max(icon.rect[axis], clip[axis]);
        const float last = std::min(icon.rect[axis + 2], clip[axis + 2]);
        const float size = icon.rect[axis + 2] - icon.rect[axis];
        const float extent = axis ? 720.f : 1280.f;
        sprite.rect[axis] = first / extent;
        sprite.rect[axis + 2] = last / extent;
        sprite.uv[axis] = (first - icon.rect[axis]) / size;
        sprite.uv[axis + 2] = (last - icon.rect[axis]) / size;
    }
    sprites.push_back(sprite);
}

inline float text_width(const Page& page, float scale) {
    float width = 0;
    for (const auto code : std::u16string_view(page.text.data(), page.size))
        width += native_dialogue::find_glyph(code).box[4] * scale;
    return width;
}

inline void label(NativeSceneLiveSpriteList& sprites, const Label& entry, const Rect& ink, float scale) {
    const auto& [left, top, right, bottom] = entry.rect;
    const float width = std::min(text_width(entry.page, scale), right - left);
    const float x = (left + right - width) * .5f;
    native_dialogue::label_sprites(sprites, {entry.page.text.data(), entry.page.size},
                                   x, right + 1.f, (top + bottom) * .5f + 13.f * scale, ink, scale);
}

inline unsigned amount(const Page& page) {
    unsigned value = 0;
    for (const auto code : std::u16string_view(page.text.data(), page.size)) {
        if (code == u',') continue;
        if (code < u'0' || code > u'9' || value > 99999999) return 0;
        value = value * 10 + unsigned(code - u'0');
    }
    return value;
}

inline std::optional<Rect> cabinet_cursor(U frame, const Rect& clip) {
    std::lock_guard lock(native_pockets::mutex);
    const auto* current = native_pockets::latest_pane_sample(native_pockets::samples, frame);
    if (!current || !current->cursor_rect || !overlaps(*current->cursor_rect, clip)) return {};
    return current->cursor_rect;
}

inline void append_wallet(const Sample& sample, NativeSceneLiveSpriteList& sprites) {
    if (!sample.balance || !sample.wallet) return;
    const float alpha = sample.wallet_opacity / 255.f;
    native_dialogue::sprite(sprites, window_clip(*sample.wallet), art::uv(art::wallet_base), {.65f, .52f, .19f, alpha});
    if (sample.wallet_icon)
        native_dialogue::sprite(sprites, window_clip(*sample.wallet_icon), art::uv(art::wallet_icon), {1, 1, 1, alpha});
    label(sprites, *sample.balance, {1.f, .97f, .85f, alpha}, 1.f);
}

inline void report_market(U frame, const Sample& sample) {
    uint64_t speech = 0;
    {
        std::lock_guard lock(native_dialogue::dialogue_mutex);
        const auto& dialogue = native_dialogue::samples[frame % native_dialogue::samples.size()];
        if (dialogue.frame == frame && !dialogue.conflict && dialogue.message)
            speech = native_dialogue::page_key(*dialogue.message);
    }
    const unsigned bells = sample.balance ? amount(sample.balance->page) : 0;
    static U last{};
    static unsigned last_bells{};
    static uint64_t last_speech{};
    if (frame != last && (frame - last > 60 || bells != last_bells || speech != last_speech)) {
        std::fprintf(stderr, "native scene live market: frame %llu bells %u dialogue %016llx\n",
                     static_cast<unsigned long long>(frame), bells, static_cast<unsigned long long>(speech));
        last = frame;
        last_bells = bells;
        last_speech = speech;
    }
}

inline bool append(U frame, NativeSceneLiveSpriteList& sprites, bool market = false) {
    Sample sample;
    {
        std::lock_guard lock(mutex);
        const auto* current = native_pockets::latest_pane_sample(samples, frame);
        if (!current || (!current->panel && !market)) return false;
        sample = *current;
    }
    if (market) report_market(frame, sample);
    if (!sample.panel) {
        if (market) append_wallet(sample, sprites);
        return false;
    }
    const auto panel = window_clip(*sample.panel);
    const auto clip = window_clip(sample.clip.value_or(panel));
    const float alpha = sample.opacity / 255.f;
    const Rect cream{1.f, .97f, .85f, alpha};
    const Rect brown{.28f, .17f, .05f, alpha};
    native_dialogue::sprite(sprites, panel, art::uv(art::action_panel), brown);
    if (sample.category) {
        const auto [left, top, right, bottom] = sample.category->rect;
        const float center = (left + right) * .5f;
        const float width = text_width(sample.category->page, .82f) * .5f + 34.f;
        native_dialogue::sprite(sprites, {center - width, top - 13.f, center + width, bottom + 13.f},
                                art::uv(art::wallet_base), brown);
        label(sprites, *sample.category, cream, .82f);
    }
    unsigned icons = 0, prices = 0;
    for (const auto& item : sample.items) {
        if (item.icon.texture && overlaps(item.icon.rect, clip)) {
            append_icon(sprites, item.icon, clip);
            ++icons;
        }
        if (!item.price || item.price->rect[1] < clip[1] || item.price->rect[3] > clip[3]) continue;
        const auto [left, top, right, bottom] = item.price->rect;
        const float x = (left + right - text_width(item.price->page, .72f)) * .5f;
        native_dialogue::sprite(sprites, {x - 21.f, bottom - 19.f, x - 3.f, bottom - 1.f},
                                art::uv(art::wallet_icon), cream);
        label(sprites, *item.price, cream, .72f);
        ++prices;
    }
    if (sample.selected) {
        const auto cursor = cabinet_cursor(frame, clip);
        auto& title = *sample.selected;
        constexpr float scale = .9f;
        const float width = std::min(340.f, text_width(title.page, scale) * .5f + 24.f);
        float x = (title.rect[0] + title.rect[2]) * .5f;
        float y = panel[1] - 8.f;
        if (cursor) {
            const float aim_x = cursor->at(0) - 30.f, aim_y = cursor->at(1) - 25.f;
            float best_distance = std::numeric_limits<float>::infinity();
            for (const auto& item : sample.items) {
                if (!item.icon.texture) continue;
                const auto& item_bounds = item.icon.rect;
                const float cx = (item_bounds[0] + item_bounds[2]) * .5f;
                const float cy = (item_bounds[1] + item_bounds[3]) * .5f;
                const float distance = native_pockets::distance_squared({aim_x, aim_y}, {cx, cy});
                if (distance >= best_distance) continue;
                best_distance = distance;
                x = cx;
                y = item_bounds[1] - 16.f;
            }
            native_dialogue::sprite(sprites, *cursor, art::uv(art::cursor), {1, 1, 1, alpha});
        }
        x = std::clamp(x, width, 1280.f - width);
        y = std::clamp(y, 36.f, 684.f);
        title.rect = {x - width, y - 31.f, x + width, y + 26.f};
        native_dialogue::sprite(sprites, title.rect, art::uv(art::item_balloon), {.07f, .62f, .56f, alpha});
        label(sprites, title, cream, scale);
    }
    append_wallet(sample, sprites);
    const uint64_t selection = sample.selected ? native_dialogue::page_key(sample.selected->page) : 0;
    const unsigned bells = sample.balance ? amount(sample.balance->page) : 0;
    static U last{};
    static uint64_t previous_selection{};
    static unsigned previous_bells{}, previous_icons{}, previous_prices{};
    if (sample.frame != last && (frame - last > 60 || selection != previous_selection || bells != previous_bells ||
                                 icons != previous_icons || prices != previous_prices)) {
        std::fprintf(stderr, "native scene live shop cabinet: frame %llu icons %u prices %u selection %016llx bells %u\n",
                     static_cast<unsigned long long>(sample.frame), icons, prices,
                     static_cast<unsigned long long>(selection), bells);
        last = sample.frame;
        previous_selection = selection;
        previous_bells = bells;
        previous_icons = icons;
        previous_prices = prices;
    }
    return true;
}

}  // namespace native_shop
