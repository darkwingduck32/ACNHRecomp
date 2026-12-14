#pragma once

#include "native_nook_miles.h"
#include "native_passport_title.h"
#include "native_software_keyboard.h"
#include "passport_atlas.h"
#include "passport_photo_channel.h"

#include <nx/cpu_jpeg.h>

namespace native_passport {

using namespace native_road_picker;
using native_nook_miles::Label;
using native_nook_miles::Picture;
using native_nook_miles::picture;
namespace art = native_scene::passport_atlas;
namespace photo = native_scene::passport_photo;

inline constexpr std::array card_panes{
    "W_Base_00", "P_Tree_00", "P_PhotoBase_00", "P_PhotoDummy_00", "P_Icon_00",
    "P_Fruit_00", "P_BirthdayIcon", "P_StampIcon_00", "W_WordBase_00", "W_StampFrame_JP",
    "W_StampFrame_00", "P_Line_00", "P_Pattern_02", "T_Passport_00", "T_Word_00",
    "T_VillageName_01", "T_Fruit_00", "T_Title_00", "T_Name_00", "T_Birthday_00", "T_Date_00", "T_Head_00",
};

struct Card {
    U part{};
    Picture body, palm, portrait_frame, portrait, island, fruit, birthday, stamp, comment, badge, rule, chevrons;
    Label heading, words, island_name, fruit_name, title, name, birthday_text, registered, role;
    int fruit_art = -1, zodiac_art = -1;
    U resident_key{}, island_key{}, title_key{}, comment_key{};
};

struct Choice { Label normal, selected; Picture highlight; };
struct Page {
    U frame{};
    Picture popup;
    std::array<Card, 3> cards;
    std::array<Choice, 3> choices;
};

inline std::mutex mutex;
inline std::array<Page, 4> pages;
inline std::atomic<U> heading_frame{};
inline std::atomic<uint32_t> photo_revision{};
inline std::mutex photo_mutex;

inline void capture_photo(U caller, const uint8_t* rgba, uint32_t width, uint32_t height, U stride) {
    constexpr auto decode_return = nx::kModuleBase + 0x3db4230;
    const auto frame = native_capture::frame();
    const auto heading = heading_frame.load(std::memory_order_acquire);
    if (caller != decode_return || !heading || frame < heading || frame - heading > 2 ||
        width != photo::extent || height != photo::extent)
        return;
    const auto* channel_name = _wgetenv(L"NX_NATIVE_SCENE_CHANNEL");
    if (!channel_name) return;
    std::lock_guard lock(photo_mutex);
    static photo::Channel channel(channel_name, true);
    if (const auto revision = channel.publish(rgba, size_t(stride))) {
        photo_revision.store(revision, std::memory_order_release);
        std::fprintf(stderr, "native scene live Passport photo: frame %llu caller %llx revision %u\n",
                     static_cast<unsigned long long>(frame), static_cast<unsigned long long>(caller), revision);
    }
}

inline U card_root(U pane) {
    for (U current = parent(pane), depth = 16; current && depth; current = parent(current), --depth) {
        if (!(read<uint8_t>(current + 0x58) & 1)) return 0;
        if (pane_name(current).name() == "N_All_00" &&
            read<std::array<float, 2>>(current + 0x50) == std::array{1800.f, 850.f})
            return current;
    }
    return 0;
}

inline int choice_index(U pane, std::string_view name) {
    const auto part = name == "T_Text_00" ? ancestor(pane, {"N_Normal_00"}) :
        name == "T_Text_01" ? ancestor(pane, {"N_Decide_02", "N_Select_00"}) :
        ancestor(pane, {"N_Decide_00", "N_Select_00"});
    if (!part) return -1;
    const auto field = pane_name(parent(part));
    const auto label = field.name();
    if (label.size() != 11 || !label.starts_with("L_SelBtn_0") || label.back() < '0' || label.back() > '2')
        return -1;
    const auto holder = parent(parent(part));
    if (!ancestor(holder, {"N_AdjustMax_00", "N_All_00", "N_In_00", "N_BtnNum_01", "N_InOut_00", "N_Re_00", "N_TypeH_00"}))
        return -1;
    for (auto current = parent(pane); current != holder; current = parent(current)) {
        if (!current || !(read<uint8_t>(current + 0x58) & 1)) return -1;
    }
    return label.back() - '0';
}

inline void observe(U pane) {
    const auto frame = native_capture::frame();
    if (!pane || !observing(frame)) return;
    const auto field = pane_name(pane);
    const auto name = field.name();
    native_passport_title::observe(frame, pane, name);
    native_software_keyboard::observe(frame, pane, name);
    const bool popup = name == "P_Base_03" && ancestor(pane, {"N_Btn_03", "N_All_00", "N_In_00", "N_BtnNum_01"});
    const auto choice = name == "T_Text_00" || name == "T_Text_01" || name == "W_Base_00" ? choice_index(pane, name) : -1;
    const auto root = std::ranges::find(card_panes, name) != card_panes.end() ? card_root(pane) : 0;
    if (!root && !popup && choice < 0) return;
    const auto region = picture(pane);
    if (!region || (popup && !(read<uint8_t>(parent(pane) + 0x58) & 1))) return;
    const auto text = [&] { return Label{*region, read_text(pane, region->bounds)}; };
    std::lock_guard lock(mutex);
    auto& page = pages[frame % pages.size()];
    if (page.frame > frame) return;
    if (page.frame != frame) page = Page{frame};
    if (popup) page.popup = *region;
    if (choice >= 0) {
        auto& item = page.choices[size_t(choice)];
        if (name == "T_Text_00") item.normal = text();
        else if (name == "T_Text_01") item.selected = text();
        else item.highlight = *region;
    }
    if (!root) return;
    auto* card = native_nook_miles::entry(page.cards, root);
    if (!card) return;
    if (name == "W_Base_00" && read<std::array<float, 2>>(pane + 0x50) == std::array{1818.f, 1250.f}) card->body = *region;
    else if (name == "P_Tree_00") card->palm = *region;
    else if (name == "P_PhotoBase_00") card->portrait_frame = *region;
    else if (name == "P_PhotoDummy_00") card->portrait = *region;
    else if (name == "P_Icon_00" && ancestor(pane, {"P_VillageBase_00", "N_Village_00"})) card->island = *region;
    else if (name == "P_Fruit_00" || name == "P_BirthdayIcon") {
        const auto binding = native_nook_miles::texture_name(native_nook_miles::texture_info(pane));
        const auto find = [&](const auto& names) {
            const auto found = std::ranges::find(names, binding.view());
            return found == names.end() ? -1 : int(found - names.begin());
        };
        if (name == "P_Fruit_00") {
            card->fruit = *region;
            card->fruit_art = find(art::fruits);
        } else {
            card->birthday = *region;
            card->zodiac_art = find(art::zodiac);
        }
    } else if (name == "P_StampIcon_00") card->stamp = *region;
    else if (name == "W_WordBase_00") card->comment = *region;
    else if (name == "W_StampFrame_JP" || name == "W_StampFrame_00") card->badge = *region;
    else if (name == "P_Line_00") card->rule = *region;
    else if (name == "P_Pattern_02") card->chevrons = *region;
    else if (name == "T_Passport_00") {
        card->heading = text();
        static const bool installed = (nx::set_cpu_jpeg_observer(capture_photo), true);
        if (installed) heading_frame.store(frame, std::memory_order_release);
    }
    else if (name == "T_Word_00") {
        card->words = text();
        if (const auto caption = native_dialogue::read_page(pane); caption && caption->size)
            card->comment_key = native_dialogue::page_key(*caption);
    }
    else if (name == "T_Fruit_00") card->fruit_name = text();
    else if (name == "T_Title_00") {
        card->title = text();
        const auto caption = native_dialogue::read_page(pane);
        if (caption && caption->size) card->title_key = native_dialogue::page_key(*caption);
    }
    else if (name == "T_Birthday_00") card->birthday_text = text();
    else if (name == "T_Date_00") card->registered = text();
    else if (name == "T_Head_00") card->role = text();
    else if (name == "T_Name_00" || name == "T_VillageName_01") {
        const auto caption = native_dialogue::read_page(pane);
        const auto key = caption && caption->size ? native_dialogue::page_key(*caption) : 0;
        if (name == "T_Name_00") {
            card->name = text();
            card->resident_key = key;
        } else {
            card->island_name = text();
            card->island_key = key;
        }
    }
}

struct Result {
    unsigned fields{}, photo{}, choices{};
    int selected = -1;
    U resident{}, island{}, title{}, comment{};
    std::optional<native_passport_title::Selection> editor;
    std::optional<native_software_keyboard::State> keyboard;
};

inline std::optional<Result> append(U frame, std::vector<NativeSceneLiveSprite>& sprites) {
    if (!observing(frame)) return {};
    Page page;
    {
        std::lock_guard lock(mutex);
        page = pages[frame % pages.size()];
    }
    if (page.frame != frame) page = Page{frame};
    const auto editor = native_passport_title::sample(frame);
    const auto keyboard = native_software_keyboard::sample(frame);
    const bool visible_card = std::ranges::any_of(page.cards, [](const Card& card) {
        return card.body && card.heading.text.size;
    });
    if (!editor && !keyboard && !visible_card) return {};
    constexpr Bounds screen{0, 0, 1, 1}, ink{.30f, .24f, .13f, 1.f}, muted{.61f, .54f, .41f, 1.f};
    auto add = [&](const Bounds& rect, const Bounds& uv, const Bounds& color, uint32_t texture = art::texture) {
        const Bounds clipped{std::max(rect[0], 0.f), std::max(rect[1], 0.f), std::min(rect[2], 1.f), std::min(rect[3], 1.f)};
        if (clipped[0] >= clipped[2] || clipped[1] >= clipped[3]) return;
        NativeSceneLiveSprite sprite{texture};
        for (size_t i = 0; i < clipped.size(); ++i) {
            const auto axis = i % 2;
            sprite.rect[i] = clipped[i];
            sprite.uv[i] = std::lerp(uv[axis], uv[axis + 2], (clipped[i] - rect[axis]) / (rect[axis + 2] - rect[axis]));
            sprite.rgba[i] = color[i];
        }
        sprites.push_back(sprite);
    };
    const auto draw = [&](const Picture& piece, art::Cell cell, Bounds tint = {1, 1, 1, 1}) {
        if (!piece) return;
        tint[3] *= piece.alpha / 255.f;
        add(piece.bounds, art::uv(cell), tint);
    };
    const auto label = [&](const Label& field, float scale, Bounds color, float justification = 0.f) {
        if (!field.picture || !field.text.size) return;
        const auto& r = field.picture.bounds;
        float advance = 0;
        for (const auto c : field.text.view()) advance += native_dialogue::find_glyph(c).box[4];
        if (advance <= 0) return;
        scale = std::min(scale, (r[2] - r[0]) * 1280.f / advance);
        const auto left = r[0] * 1280.f + ((r[2] - r[0]) * 1280.f - advance * scale) * justification;
        const auto baseline = (r[1] + r[3]) * 360.f + 10.f * scale;
        color[3] *= field.picture.alpha / 255.f;
        const auto first = sprites.size();
        native_dialogue::label_sprites(sprites, field.text.view(), left, left + advance * scale + 1.f,
                                       baseline, color, scale);
        sprites.erase(std::remove_if(sprites.begin() + first, sprites.end(), [](const auto& glyph) {
            return !std::ranges::all_of(glyph.rect, [](float v) { return v >= 0.f && v <= 1.f; });
        }), sprites.end());
    };
    const auto nine_slice = [&](const Picture& piece, std::array<art::Cell, 4> corners, Bounds tint,
                                float cap_x, float cap_y, bool keyboard_art = false) {
        if (!piece) return;
        const auto& r = piece.bounds;
        const auto& [tl, tr, bl, br] = corners;
        cap_x = std::min(cap_x, (r[2] - r[0]) * .49f);
        cap_y = std::min(cap_y, (r[3] - r[1]) * .49f);
        const std::array x{r[0], r[0] + cap_x, r[2] - cap_x, r[2]};
        const std::array y{r[1], r[1] + cap_y, r[3] - cap_y, r[3]};
        namespace swkbd = native_scene::software_keyboard_atlas;
        const auto uv = [&](art::Cell cell) { return keyboard_art ? swkbd::uv(cell) : art::uv(cell); };
        const std::array tiles{uv(tl), uv({tl.x + tl.width - 2, tl.y, 1, tl.height}), uv(tr),
            uv({tl.x, tl.y + tl.height - 2, tl.width, 1}),
            uv({tl.x + tl.width - 2, tl.y + tl.height - 2, 1, 1}),
            uv({tr.x, tr.y + tr.height - 2, tr.width, 1}),
            uv(bl), uv({bl.x + bl.width - 2, bl.y, 1, bl.height}), uv(br)};
        tint[3] *= piece.alpha / 255.f;
        for (size_t row = 0; row < 3; ++row)
            for (size_t col = 0; col < 3; ++col)
                add({x[col], y[row], x[col + 1], y[row + 1]}, tiles[row * 3 + col], tint,
                    keyboard_art ? swkbd::texture : art::texture);
    };
    Result result;
    const auto guides = [&] {
        append_labels(frame, 0, -1, sprites, [&](const Bounds& rect, const Bounds& uv, const Bounds& rgba) {
            add(rect, uv, rgba, native_road_picker::atlas_texture);
        });
    };
    Cursor cursor;
    {
        std::lock_guard lock(picker_mutex);
        cursor = cursors[frame % cursors.size()];
    }
    if (editor) {
        const auto active_cursor = cursor.frame == frame && !cursor.conflict ? std::optional{cursor} : std::nullopt;
        result.editor = native_passport_title::append(*editor, active_cursor, draw, label, nine_slice);
        guides();
        if (active_cursor)
            add(cursor.bounds, native_scene::road_picker_atlas::uv(native_scene::road_picker_atlas::cursor),
                {1, 1, 1, cursor.alpha / 255.f}, native_road_picker::atlas_texture);
        return result;
    }
    if (visible_card) draw({screen, 255}, art::grain, {.71f, .69f, .61f, 1.f});
    const auto revision = photo_revision.load(std::memory_order_acquire);
    const auto visible_card_count = std::ranges::count_if(page.cards, [](const Card& card) {
        return card.body && card.heading.text.size;
    });
    for (const auto& card : page.cards) {
        if (!card.body || !card.heading.text.size) continue;
        auto shadow = card.body;
        shadow.bounds[1] += .018f;
        shadow.bounds[3] += .018f;
        nine_slice(shadow, art::card_corners, {.47f, .44f, .36f, .45f}, .044f, .078f);
        nine_slice(card.body, art::card_corners, {.99f, .95f, .85f, 1}, .044f, .078f);
        if (card.rule && card.registered.picture) {
            const Bounds paper{card.body.bounds[0] + .012f, card.rule.bounds[3],
                card.body.bounds[2] - .012f, card.registered.picture.bounds[1] - .04f};
            draw({paper, card.body.alpha}, art::grain, {1.f, .91f, .75f, .51f});
        }
        draw(card.palm, art::palm, {1, 1, 1, .65f});
        nine_slice(card.portrait_frame, art::portrait_corners, {.99f, .98f, .87f, 1}, .037f, .06f);
        if (revision && visible_card_count == 1 && card.portrait_frame) {
            auto portrait = card.portrait ? card.portrait : card.portrait_frame;
            if (!card.portrait) {
                auto& bounds = portrait.bounds;
                const auto inset_x = (bounds[2] - bounds[0]) * .0625f;
                const auto inset_y = (bounds[3] - bounds[1]) * .0625f;
                bounds[0] += inset_x;
                bounds[1] += inset_y;
                bounds[2] -= inset_x;
                bounds[3] -= inset_y;
            }
            add(portrait.bounds, screen, {1, 1, 1, portrait.alpha / 255.f}, photo::tag | revision);
            result.photo = revision;
        }
        draw(card.comment, art::comment, {1.f, .98f, .88f, .86f});
        draw(card.badge, art::comment, {.96f, .88f, .70f, 1});
        draw(card.island, art::island, {.24f, .47f, .25f, 1});
        draw(card.stamp, art::stamp, {.49f, .32f, .18f, 1});
        if (card.fruit_art >= 0) draw(card.fruit, art::fruit(unsigned(card.fruit_art)), {.92f, .48f, .42f, 1});
        if (card.zodiac_art >= 0) draw(card.birthday, art::birthday(unsigned(card.zodiac_art)), {.94f, .51f, .45f, 1});
        draw(card.rule, art::rule, {1.f, .98f, .88f, .9f});
        for (unsigned i = 0; card.chevrons && i < 20; ++i) {
            const auto& b = card.chevrons.bounds;
            const float x = (b[2] - b[0]) / 20;
            draw({{b[0] + x * i, b[1], b[0] + x * (i + 1), b[3]}, card.chevrons.alpha}, art::chevrons, muted);
        }
        label(card.heading, .65f, muted, .5f);
        label(card.words, .83f, muted);
        label(card.island_name, .83f, ink);
        label(card.fruit_name, .74f, muted);
        label(card.title, .75f, ink);
        label(card.name, 1.f, ink);
        label(card.birthday_text, .75f, muted);
        label(card.registered, .67f, muted);
        label(card.role, .66f, muted);
        result.fields += unsigned(bool(card.name.text.size)) + unsigned(bool(card.island_name.text.size)) +
            unsigned(bool(card.fruit_name.text.size)) + unsigned(bool(card.title.text.size)) +
            unsigned(bool(card.birthday_text.text.size)) + unsigned(bool(card.registered.text.size));
        result.resident = card.resident_key;
        result.island = card.island_key;
        result.title = card.title_key;
        result.comment = card.comment_key;
    }
    Picture selected_row;
    if (page.popup) {
        nine_slice(page.popup, art::popup_corners, {1.f, .91f, .57f, 1}, .105f, .145f);
        const auto popup_label_x = page.popup.bounds[0] + .048f;
        for (unsigned i = 0; i < page.choices.size(); ++i) {
            const auto& choice = page.choices[i];
            auto active = choice.selected.text.size ? choice.selected : choice.normal;
            if (!active.text.size) continue;
            auto& r = active.picture.bounds;
            r[2] = popup_label_x + (r[2] - r[0]);
            r[0] = popup_label_x;
            if (choice.selected.text.size) {
                result.selected = int(i);
                selected_row = active.picture;
                auto highlight = choice.highlight;
                const auto width = highlight.bounds[2] - highlight.bounds[0];
                highlight.bounds[0] = popup_label_x;
                highlight.bounds[2] = popup_label_x + width;
                draw(highlight, art::highlight, {1.f, .78f, .12f, 1});
            }
            ++result.choices;
            label(active, .8f, ink);
        }
    }
    if (keyboard) {
        namespace swkbd = native_scene::software_keyboard_atlas;
        const auto keyboard_draw = [&](const Picture& piece, art::Cell cell, Bounds tint) {
            if (!piece) return;
            tint[3] *= piece.alpha / 255.f;
            add(piece.bounds, swkbd::uv(cell), tint, swkbd::texture);
        };
        const auto keyboard_panel = [&](const Picture& piece, std::array<art::Cell, 4> corners,
                                        Bounds tint, float width, float height) {
            nine_slice(piece, corners, tint, width, height, true);
        };
        result.keyboard = native_software_keyboard::append(*keyboard, keyboard_draw, label, keyboard_panel);
    }
    if (!keyboard) guides();
    if (!keyboard && page.popup && selected_row) {
        if (cursor.frame != frame || cursor.conflict) {
            const auto& row = selected_row.bounds;
            const auto center_y = (row[1] + row[3]) * .5f;
            cursor.bounds = {row[0] - .046f, center_y - .031f, row[0] + .007f, center_y + .031f};
            cursor.alpha = selected_row.alpha;
        }
        add(cursor.bounds, native_scene::road_picker_atlas::uv(native_scene::road_picker_atlas::cursor),
            {1, 1, 1, cursor.alpha / 255.f}, native_road_picker::atlas_texture);
    }
    return result;
}

inline void report(U frame, const std::optional<Result>& page) {
    if (!page) return;
    if (page->keyboard) {
        const auto& entry = *page->keyboard;
        std::fprintf(stderr, "native scene live software keyboard: frame %llu keys %u units %u focus %u text %016llx\n",
                     static_cast<unsigned long long>(frame), entry.keys, entry.units, entry.focus,
                     static_cast<unsigned long long>(entry.text_key));
        return;
    }
    if (page->editor) {
        const auto& edit = *page->editor;
        std::fprintf(stderr, "native scene live Passport title editor: frame %llu focus %d rows %u %u words %016llx %016llx\n",
            static_cast<unsigned long long>(frame), edit.focus, edit.rows[0], edit.rows[1],
            static_cast<unsigned long long>(edit.word_keys[0]), static_cast<unsigned long long>(edit.word_keys[1]));
        return;
    }
    std::fprintf(stderr, "native scene live Passport: frame %llu fields %u photo %u resident %016llx island %016llx choices %u selected %d\n",
        static_cast<unsigned long long>(frame), page->fields, page->photo,
        static_cast<unsigned long long>(page->resident), static_cast<unsigned long long>(page->island),
        page->choices, page->selected);
    if (page->title)
        std::fprintf(stderr, "native scene live Passport card title: frame %llu key %016llx\n",
            static_cast<unsigned long long>(frame), static_cast<unsigned long long>(page->title));
    if (page->comment)
        std::fprintf(stderr, "native scene live Passport comment: frame %llu key %016llx\n",
                     static_cast<unsigned long long>(frame), static_cast<unsigned long long>(page->comment));
}

} // namespace native_passport
