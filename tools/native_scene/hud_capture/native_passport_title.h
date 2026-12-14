#pragma once

#include "native_nook_miles.h"
#include "passport_atlas.h"

namespace native_passport_title {

using namespace native_road_picker;
using native_nook_miles::Label;
using native_nook_miles::Picture;
using native_nook_miles::picture;
namespace art = native_scene::passport_atlas;

struct Word {
    U part{}, key{};
    Label label, noun;
};

struct Column {
    Picture clip, previous, next, scroll_track, scroll_thumb;
    std::array<Word, 24> words;
};

struct Page {
    U frame{};
    Picture shell, confirm, confirm_focus;
    Label confirm_label;
    std::array<Column, 2> columns;
};

inline std::mutex mutex;
inline std::array<Page, 4> pages;

struct Path {
    int column = -1;
    bool confirm{};
    U part{};
    bool previous{}, next{};
};

inline Path context(U pane) {
    Path path;
    for (U node = parent(pane), depth = 24; node && depth; node = parent(node), --depth) {
        if (!(read<uint8_t>(node + 0x58) & 1)) return {};
        const auto field = pane_name(node);
        const auto name = field.name();
        if (name == "N_TitleList_00" || name == "N_TitleList_01") {
            path.column = name.back() - '0';
            return path;
        }
        if (name == "L_BtnOk_00") {
            path.confirm = pane_name(parent(node)).name() == "N_All_00";
            return path;
        }
        if (name.size() == 8 && name.starts_with("L_Btn_")) path.part = node;
        else if (name == "L_Prev_00") path.previous = true;
        else if (name == "L_Next_00") path.next = true;
    }
    return {};
}

inline void observe(U frame, U pane, std::string_view name) {
    constexpr std::array relevant{"T_Keyword_00", "T_Noun_00", "N_Scissor_00", "W_Frame_00", "W_Base_00",
                                  "W_ScrollBar_00", "W_SlideButton_01", "W_BaseLoop_00", "P_Capture_00", "T_Text_01"};
    if (std::ranges::find(relevant, name) == relevant.end()) return;
    const auto shell = name == "W_Base_00" && ancestor(pane, {"N_All_00", "RootPane"}) &&
        read<std::array<float, 2>>(pane + 0x50) == std::array{1760.f, 1080.f};
    const auto path = shell ? Path{} : context(pane);
    if (!shell && path.column < 0 && !path.confirm) return;
    const auto region = picture(pane);
    if (!region) return;
    const auto text = [&] { return Label{*region, read_text(pane, region->bounds)}; };
    std::lock_guard lock(mutex);
    auto& page = pages[frame % pages.size()];
    if (page.frame > frame) return;
    if (page.frame != frame) page = Page{frame};
    if (shell) page.shell = *region;
    else if (path.confirm) {
        if (name == "P_Capture_00") page.confirm = *region;
        else if (name == "W_BaseLoop_00") {
            const auto selection = parent(pane);
            if (read<uint8_t>(selection + 0x5a)) page.confirm_focus = *region;
        } else if (name == "T_Text_01") page.confirm_label = text();
    } else {
        auto& column = page.columns[size_t(path.column)];
        if (name == "N_Scissor_00") column.clip = *region;
        else if (name == "W_Frame_00") {
            if (path.previous) column.previous = *region;
            if (path.next) column.next = *region;
        } else if (name == "W_ScrollBar_00") column.scroll_track = *region;
        else if (name == "W_SlideButton_01") column.scroll_thumb = *region;
        else if (path.part && (name == "T_Keyword_00" || name == "T_Noun_00")) {
            auto* word = native_nook_miles::entry(column.words, path.part);
            if (!word) return;
            if (name == "T_Keyword_00") {
                word->label = text();
                const auto caption = native_dialogue::read_page(pane);
                if (caption && caption->size) word->key = native_dialogue::page_key(*caption);
            } else word->noun = text();
        }
    }
}

inline std::optional<Page> sample(U frame) {
    std::lock_guard lock(mutex);
    const auto& page = pages[frame % pages.size()];
    if (page.frame != frame || !page.shell || !page.columns[0].clip || !page.columns[1].clip) return {};
    return page;
}

struct Selection {
    std::array<U, 2> word_keys{};
    std::array<unsigned, 2> rows{};
    int focus = -1;
};

inline Bounds overlap(const Bounds& a, const Bounds& b) {
    return {std::max(a[0], b[0]), std::max(a[1], b[1]), std::min(a[2], b[2]), std::min(a[3], b[3])};
}

template<class Draw, class DrawLabel, class DrawPanel>
Selection append(const Page& page, const std::optional<Cursor>& cursor, const Draw& draw,
                 const DrawLabel& label, const DrawPanel& panel) {
    constexpr Bounds ink{.31f, .27f, .16f, 1.f}, soft_ink{.42f, .39f, .25f, 1.f};
    constexpr Bounds aqua{.00f, .71f, .68f, 1.f}, paper{.99f, .97f, .87f, 1.f};
    const auto alpha = page.shell.alpha;
    const auto& shell = page.shell.bounds;
    draw(Picture{{0, 0, 1, 1}, alpha}, art::grain, Bounds{.62f, .74f, .61f, 1});
    draw(Picture{{0, 0, 1, 1}, alpha}, art::editor_dots, Bounds{.80f, .87f, .77f, .20f});
    panel(page.shell, art::card_corners, paper, .058f, .092f);
    Selection result;
    for (unsigned i = 0; i < page.columns.size(); ++i) {
        const auto& column = page.columns[i];
        if (!column.clip) continue;
        auto clip = column.clip.bounds;
        const auto center_y = (clip[1] + clip[3]) * .5f;
        clip[1] = std::max(clip[1], shell[1] + .024f);
        clip[3] = std::min(clip[3], shell[3] - .024f);
        panel(Picture{clip, alpha}, art::card_corners, {.89f, .86f, .73f, 1}, .035f, .054f);
        const Bounds band = overlap(clip, {clip[0], center_y - .040f, clip[2], center_y + .040f});
        draw(Picture{band, alpha}, art::editor_stripe, {1.f, .94f, .24f, 1.f});
        const bool focus = column.previous || column.next;
        if (focus) {
            result.focus = int(i);
            constexpr float thickness = .006f;
            const auto& [left, top, right, bottom] = band;
            for (const auto edge : {Bounds{left, top, right, top + thickness}, Bounds{left, bottom - thickness, right, bottom},
                                    Bounds{left, top, left + thickness, bottom}, Bounds{right - thickness, top, right, bottom}})
                draw(Picture{edge, alpha}, art::grain, aqua);
            const auto x = (left + right) * .5f;
            if (column.previous)
                draw(Picture{{x - .018f, top - .020f, x + .018f, top}, column.previous.alpha}, art::editor_up, aqua);
            if (column.next)
                draw(Picture{{x - .018f, bottom, x + .018f, bottom + .020f}, column.next.alpha}, art::editor_down, aqua);
            draw(column.scroll_track, art::editor_scroll, {.98f, .95f, .73f, .78f});
            draw(column.scroll_thumb, art::editor_scroll, {.62f, .56f, .35f, .88f});
        }
        float nearest = 1.f;
        for (const auto& word : column.words) {
            const auto& bounds = word.label.picture.bounds;
            if (!word.key || bounds[3] <= clip[1] || bounds[1] >= clip[3]) continue;
            const auto y = (bounds[1] + bounds[3]) * .5f;
            const auto distance = std::abs(y - center_y);
            if (distance < nearest) {
                nearest = distance;
                result.word_keys[i] = word.key;
            }
            ++result.rows[i];
            auto color = distance <= .038f ? ink : soft_ink;
            if (distance > .038f) color[3] *= std::max(.28f, 1.f - distance * 2.1f);
            auto keyword = word.label;
            keyword.picture.bounds[0] = clip[0] + .018f;
            keyword.picture.bounds[2] = clip[2] - .018f;
            label(word.noun, .67f, color, 0.f);
            label(keyword, distance <= .038f ? .90f : .66f, color, i == 0 ? 1.f : 0.f);
        }
    }
    const auto& left = page.columns[0].clip.bounds;
    const auto& right = page.columns[1].clip.bounds;
    const auto divider_x = (left[2] + right[0]) * .5f;
    draw(Picture{{divider_x - .005f, std::max(left[1], shell[1] + .024f),
                   divider_x + .005f, std::min(left[3], shell[3] - .024f)}, alpha},
         art::editor_divider, {1, .98f, .88f, .75f});
    if (page.confirm) {
        const bool focused = page.confirm_focus || (cursor && !cursor->conflict &&
            cursor->bounds[0] >= page.confirm.bounds[0] && cursor->bounds[1] < page.confirm.bounds[3]);
        if (focused) result.focus = 2;
        panel(page.confirm, art::portrait_corners, focused ? aqua : Bounds{.05f, .73f, .69f, 1.f}, .069f, .071f);
        label(page.confirm_label, .92f, {1, 1, 1, 1}, .5f);
    }
    return result;
}

} // namespace native_passport_title
