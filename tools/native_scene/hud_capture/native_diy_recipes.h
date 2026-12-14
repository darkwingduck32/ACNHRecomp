#pragma once

#include "native_dialogue.h"
#include "diy_recipe_atlas.h"
#include "native_menu_art.h"
#include "native_road_picker.h"

#include <cmath>
#include <cstdio>
#include <mutex>

namespace native_diy_recipes {
using native_capture::U;
using native_dialogue::read;
using Rect = std::array<float, 4>;
namespace art = native_scene::diy_recipe_atlas;

template<size_t Size = 25>
struct Name {
    std::array<char, Size> value{};
    std::string_view view() const { return value.data(); }
};

inline bool observing(U frame) {
    return native_dialogue::observing(frame);
}

inline Name<> pane_name(U pane) {
    auto name = pane ? read<Name<>>(pane + 0xb0) : Name<>{};
    name.value.back() = 0;
    return name;
}

inline U parent(U pane) { return pane ? read<U>(pane + 0x18) : 0; }

inline U ancestor(U pane, std::string_view name, unsigned depth = 12) {
    for (U p = parent(pane); p && depth; p = parent(p), --depth)
        if (pane_name(p).view() == name) return p;
    return 0;
}

inline U part(U pane, std::string_view prefix) {
    unsigned depth = 12;
    for (U p = parent(pane); p && depth; p = parent(p), --depth) {
        const auto field = pane_name(p);
        const auto name = field.view();
        if (name.size() == prefix.size() + 2 && name.starts_with(prefix) &&
            name[prefix.size()] >= '0' && name[prefix.size()] <= '9' && name.back() >= '0' && name.back() <= '9')
            return p;
        // At most the part's own RootPane may interrupt the path.
        if (name == "RootPane" && !pane_name(parent(p)).view().starts_with("L_")) break;
    }
    return 0;
}

inline U page_root(U pane) {
    unsigned depth = 16;
    for (U p = parent(pane); p && depth; p = parent(p), --depth) {
        const auto field = pane_name(p);
        if ((field.view() == "N_InOut_00" || field.view() == "N_InOut_01") &&
            pane_name(parent(p)).view() == "RootPane" && !pane_name(parent(parent(p))).view().starts_with("L_"))
            return parent(p);
    }
    return 0;
}

inline Name<80> texture_binding(U pane, uint32_t format) {
    const U material = read<U>(pane + 0xd8);
    if (!material || (read<uint32_t>(material + 0x14) & 3) != 1) return {};
    const U maps = read<U>(material + 0x18);
    const U record = read<U>(read<U>(maps + 8) + 0x10);
    if (read<uint32_t>(record) != 0x49545242 || read<uint32_t>(record + 0x1c) != format) return {};
    const U name = read<U>(record + 0x60);
    const auto size = read<uint16_t>(name);
    Name<80> text{};
    if (!size || size >= text.value.size() ||
        !native_capture::read_metadata(text.value.data(), name + 2, size + 1) || text.value[size]) return {};
    return text;
}

inline std::optional<unsigned> category_art(U pane) {
    const auto binding = texture_binding(pane, 0x1d01);
    const auto match = std::ranges::find(art::category_textures, binding.view());
    return match == art::category_textures.end() ? std::nullopt :
        std::optional{unsigned(match - art::category_textures.begin())};
}

struct Picture {
    Rect box{};
    uint8_t alpha{};
    explicit operator bool() const { return alpha != 0; }
};

inline Picture picture(U pane) {
    const auto flags = read<uint32_t>(pane + 0x58);
    const auto opacity = uint8_t(flags >> 16);
    if (!(flags & 1) || !opacity) return {};
    const auto transform = read<std::array<float, 12>>(pane + 0x70);
    const auto size = read<std::array<float, 2>>(pane + 0x50);
    if (!(size[0] > 0.f && size[1] > 0.f && size[0] <= 1920 && size[1] <= 1080 &&
          transform[0] > 0.f && transform[5] > 0.f && std::abs(transform[1]) < .001f &&
          std::abs(transform[4]) < .001f)) return {};
    const auto origin = flags >> 24;
    const auto w = size[0] * transform[0], h = size[1] * transform[5];
    const auto x = transform[3] - ((origin & 3) == 1 ? 0 : (origin & 3) == 2 ? w : w / 2);
    const auto y = transform[7] + ((origin & 12) == 4 ? 0 : (origin & 12) == 8 ? h : h / 2);
    const Rect box{.5f + x / 1920.f, .5f - y / 1080.f, .5f + (x + w) / 1920.f, .5f - (y - h) / 1080.f};
    if (!std::ranges::all_of(box, [](float v) { return std::isfinite(v) && v >= -2.f && v <= 3.f; })) return {};
    unsigned depth = 20;
    for (U p = parent(pane); p && depth; p = parent(p), --depth)
        if (!(read<uint8_t>(p + 0x58) & 1)) return {};
    return {box, opacity};
}

struct Text {
    Picture picture;
    std::array<char16_t, 80> units{};
    uint16_t size{};
    std::u16string_view view() const { return {units.data(), size}; }
};

inline Text text(U pane, Picture picture) {
    Text result{picture};
    const auto page = native_dialogue::read_page(pane);
    if (page && page->size <= result.units.size()) {
        result.size = page->size;
        std::copy_n(page->text.begin(), result.size, result.units.begin());
    }
    return result;
}

struct Category {
    Picture icon, label_background;
    Text label;
    std::optional<unsigned> artwork;
};
struct Card {
    U part{};
    Picture body, ready, thumbnail, new_badge, favorite;
    Text new_label;
    uint32_t texture{};
    art::Card kind{};
    bool cooking{};
};
struct Ingredient {
    Picture number_background, rule, gauge, gauge_background, thumbnail;
    uint32_t texture{};
    Text name, available, required, separator;
};
struct Page {
    U frame{}, root{};
    Picture background, paper, tab_bar, cursor, title_rule;
    bool side_cursor{};
    Text title, empty, left_button, right_button;
    static constexpr std::array<std::string_view, 9> detail_names{
        "T_SizeNumL_00", "T_SizeMultiply_00", "T_SizeNumR_00",
        "T_Pocket_00", "T_PocketColon_00", "T_PocketNum_00",
        "T_Storage_00", "T_StorageColon_00", "T_StorageNum_00"};
    std::array<Text, detail_names.size()> details{};
    std::array<Category, 15> categories{};
    std::array<Card, 40> cards{};
    size_t card_count{};
    std::array<Ingredient, 6> ingredients{};
};

inline std::array<Page, 4> pages;
inline std::mutex mutex;

inline size_t index(U part) {
    const auto field = pane_name(part);
    const auto name = field.view();
    return 10 * size_t(name[name.size() - 2] - '0') + size_t(name.back() - '0');
}

inline Card* card_for(Page& page, U part) {
    auto begin = page.cards.begin(), end = begin + page.card_count;
    const auto found = std::find_if(begin, end, [&](const Card& card) { return card.part == part; });
    if (found != end) return &*found;
    if (page.card_count >= page.cards.size()) return nullptr;
    auto& card = page.cards[page.card_count++];
    card.part = part;
    return &card;
}

inline void observe(U pane) {
    const U frame = native_capture::frame();
    if (!pane || !observing(frame)) return;
    const auto field = pane_name(pane);
    const auto name = field.view();
    constexpr std::array card_panes{"P_CardDIY_00", "P_CardCook_00", "P_CardTapa_00", "P_CardNook_00"};
    const auto card_kind = std::ranges::find(card_panes, name);
    const auto detail = std::ranges::find(Page::detail_names, name);
    const bool card_badge = name == "W_NewBase_00" || name == "T_New_00" || name == "P_Star_02";
    const bool ready = name == "P_CanMakeIcon_00" || name == "P_CanMakeIconCook_00";
    const bool cursor = name == "P_Cursor_00" || name == "P_Side_00";
    U card = 0, category = 0, ingredient = 0;
    if (card_kind != card_panes.end() || ready || card_badge) {
        card = part(pane, "L_Btn_");
        if (!card || !ancestor(card, "L_BtnList_00", 5)) return;
    } else if (name == "P_Icon_00") {
        if ((card = part(pane, "L_Btn_")) && !ancestor(card, "L_BtnList_00", 5)) return;
        if (!card) ingredient = part(pane, "L_Material_");
        if (!card && !ingredient) category = part(pane, "L_Category_");
        if (!card && !ingredient && (!category || !ancestor(category, "N_Category_00", 4))) return;
    } else if (name == "P_Icon_01" || name == "T_Category_00" || name == "W_Base_00") {
        category = part(pane, "L_Category_");
        if (!category || !ancestor(category, "N_Category_00", 4)) return;
    } else if (detail != Page::detail_names.end()) {
        if (!ancestor(pane, "N_ItemName_00")) return;
    } else if (name == "T_Name_00" || name == "T_Num_01" || name == "T_NeedNum_00" || name == "T_Slash_00" ||
               name == "P_NumBase_00" || name == "P_NameLine_00" || name == "P_Gauge_00" || name == "P_GaugeBase_00") {
        ingredient = part(pane, "L_Material_");
        if (!ingredient && !ancestor(pane, "N_ItemName_00", 2)) return;
    } else if (cursor) {
        if (!ancestor(pane, "L_Cursor_00")) return;
    } else if (name == "P_Base_00") {
        if (read<std::array<float, 2>>(pane + 0x50) != std::array{1920.f, 1080.f} ||
            pane_name(parent(pane)).view() != "N_InOut_00" || read<uint8_t>(pane + 0x5b) != 8) return;
    } else if (name != "P_Tex_00" && name != "W_CategoryBase_00" && name != "T_Empty_00" &&
               name != "T_L_00" && name != "T_R_00") return;

    const auto root = page_root(pane);
    const auto draw = picture(pane);
    if (!root || !draw) return;
    const auto label = name.starts_with("T_") ? text(pane, draw) : Text{};
    const auto icon = category && name.starts_with("P_Icon_") ? category_art(pane) : std::nullopt;
    const auto thumbnail = (card || ingredient) && name == "P_Icon_00"
        ? native_menu_art::dynamic_icon(native_menu_art::picture_texture(pane)) : 0;
    std::lock_guard lock(mutex);
    if (native_capture::frame() != frame) return;
    auto& page = pages[frame % pages.size()];
    if (page.frame != frame) page = Page{.frame = frame, .root = root};
    if (page.root != root) {
        if (name != "P_Base_00") return;
        page = Page{.frame = frame, .root = root};
    }

    if (card) {
        auto* value = card_for(page, card);
        if (!value) return;
        if (thumbnail) {
            value->texture = thumbnail;
            value->thumbnail = draw;
        } else if (ready) {
            value->ready = draw;
            value->cooking = name == "P_CanMakeIconCook_00";
        } else if (card_kind != card_panes.end()) {
            value->body = draw;
            value->kind = static_cast<art::Card>(card_kind - card_panes.begin());
        } else if (name == "W_NewBase_00") value->new_badge = draw;
        else if (name == "T_New_00") value->new_label = label;
        else if (name == "P_Star_02") value->favorite = draw;
    } else if (category) {
        const auto at = index(category);
        if (at >= page.categories.size()) return;
        auto& value = page.categories[at];
        if (icon) {
            value.icon = draw;
            value.artwork = icon;
        } else if (name == "T_Category_00") value.label = label;
        else if (name == "W_Base_00") value.label_background = draw;
    } else if (ingredient) {
        const auto at = index(ingredient);
        if (at >= page.ingredients.size()) return;
        auto& value = page.ingredients[at];
        if (thumbnail) {
            value.texture = thumbnail;
            value.thumbnail = draw;
        } else if (name == "T_Name_00") value.name = label;
        else if (name == "T_Slash_00") value.separator = label;
        else if (name == "T_Num_01") value.available = label;
        else if (name == "T_NeedNum_00") value.required = label;
        else if (name == "P_NumBase_00") value.number_background = draw;
        else if (name == "P_GaugeBase_00") value.gauge_background = draw;
        else if (name == "P_Gauge_00") value.gauge = draw;
        else if (name == "P_NameLine_00") value.rule = draw;
    } else if (cursor) {
        page.cursor = draw;
        page.side_cursor = name == "P_Side_00";
    } else if (name == "P_Base_00") page.background = draw;
    else if (name == "P_Tex_00") page.paper = draw;
    else if (name == "W_CategoryBase_00") page.tab_bar = draw;
    else if (name == "P_NameLine_00") page.title_rule = draw;
    else if (name == "T_Name_00") page.title = label;
    else if (name == "T_Empty_00") page.empty = label;
    else if (name == "T_L_00") page.left_button = label;
    else if (name == "T_R_00") page.right_button = label;
    else if (detail != Page::detail_names.end()) page.details[size_t(detail - Page::detail_names.begin())] = label;
}

inline void append(U frame, std::vector<NativeSceneLiveSprite>& sprites) {
    if (!observing(frame)) return;
    Page page;
    {
        std::lock_guard lock(mutex);
        const auto& current = pages[frame % pages.size()];
        if (current.frame != frame || !current.background || !current.tab_bar) return;
        page = current;
    }
    constexpr Rect white{1, 1, 1, 1}, ink{.31f, .235f, .155f, 1}, warm{.95f, .71f, .31f, 1};
    const auto paint = [&](Picture pic, art::Cell cell, Rect tint = {1, 1, 1, 1}, uint32_t texture = art::texture) {
        if (!pic) return;
        const auto& box = pic.box;
        const Rect clip{std::max(box[0], 0.f), std::max(box[1], 0.f), std::min(box[2], 1.f), std::min(box[3], 1.f)};
        if (clip[0] >= clip[2] || clip[1] >= clip[3]) return;
        tint[3] *= float(pic.alpha) / 255.f;
        NativeSceneLiveSprite sprite{texture};
        const auto uv = texture == art::texture ? art::uv(cell) : Rect{0, 0, 1, 1};
        for (unsigned i = 0; i < 4; ++i) {
            const auto axis = i % 2;
            sprite.rect[i] = clip[i];
            sprite.uv[i] = std::lerp(uv[axis], uv[axis + 2], (clip[i] - box[axis]) / (box[axis + 2] - box[axis]));
            sprite.rgba[i] = tint[i];
        }
        sprites.push_back(sprite);
    };
    const auto label = [&](const Text& text, float scale, bool centered = false,
                           Rect color = {.31f, .235f, .155f, 1}, bool fit = false) {
        if (!text.size) return;
        const auto& box = text.picture.box;
        float left = std::max(box[0], 0.f) * 1280.f;
        const float right = std::min(box[2], 1.f) * 1280.f;
        if (right <= left) return;
        if (centered || fit) {
            float advance = 0;
            for (const auto code : text.view()) advance += native_dialogue::find_glyph(code).box[4];
            if (fit && advance > 0.f) scale = std::min(scale, (right - left) / advance);
            if (centered) left += std::max(0.f, (right - left - advance * scale) * .5f);
        }
        const auto y = (box[1] + box[3]) * 360.f + 9.f * scale;
        color[3] *= float(text.picture.alpha) / 255.f;
        const auto first = sprites.size();
        native_dialogue::label_sprites(sprites, text.view(), left, right + 1, y, color, scale);
        sprites.erase(std::remove_if(sprites.begin() + first, sprites.end(), [](const auto& sprite) {
            return !std::ranges::all_of(sprite.rect, [](float v) { return v >= 0.f && v <= 1.f; });
        }), sprites.end());
    };
    const auto new_badge = [&](const Card& card) {
        if (!card.new_badge) return;
        const auto [left, top, right, bottom] = card.new_badge.box;
        const auto cap = std::min((right - left) * .49f, (bottom - top) * (1080.f / 1920.f) * .5f);
        const auto alpha = card.new_badge.alpha;
        constexpr Rect red{.97f, .33f, .26f, 1.f};
        paint({{left, top, left + cap, bottom}, alpha}, art::new_left, red);
        paint({{left + cap, top, right - cap, bottom}, alpha}, art::solid, red);
        paint({{right - cap, top, right, bottom}, alpha}, art::new_right, red);
        label(card.new_label, .82f, true, white, true);
    };

    paint(page.background, art::background);
    paint(page.paper, art::paper, {1, 1, 1, .055f});
    paint(page.tab_bar, art::tab_bar);
    unsigned category_count = 0, ingredient_count = 0, card_count = 0;
    int selected = -1;
    for (size_t i = 0; i < page.categories.size(); ++i) {
        const auto& category = page.categories[i];
        if (category.artwork) {
            paint(category.icon, art::category(*category.artwork), category.label.size ? white : ink);
            ++category_count;
        }
        if (category.label.size) {
            selected = int(i);
            paint(category.label_background, art::tab_label);
            label(category.label, .85f, true);
        }
    }
    unsigned thumbnails = 0, new_cards = 0, favorites = 0, details = 0;
    for (size_t i = 0; i < page.card_count; ++i) {
        const auto& card = page.cards[i];
        paint(card.body, art::card(card.kind));
        if (card.thumbnail && card.body) {
            paint(card.thumbnail, {}, white, card.texture);
            ++thumbnails;
        }
        paint(card.ready, card.cooking ? art::can_cook : art::can_make);
        paint(card.favorite, art::favorite, {1.f, .86f, .16f, 1.f});
        new_badge(card);
        favorites += bool(card.favorite);
        new_cards += bool(card.new_badge);
        card_count += bool(card.body);
    }
    paint(page.title_rule, art::divider);
    label(page.title, 1.2f);
    for (const auto& detail : page.details) {
        label(detail, .82f, true, ink, true);
        details += detail.size != 0;
    }
    label(page.empty, 1.05f, true);
    label(page.left_button, .9f, true);
    label(page.right_button, .9f, true);
    for (const auto& ingredient : page.ingredients) {
        paint(ingredient.rule, art::divider, ink);
        paint(ingredient.gauge_background, art::solid, ink);
        paint(ingredient.gauge, art::solid, warm);
        paint(ingredient.number_background, art::solid, warm);
        if (ingredient.thumbnail) {
            paint(ingredient.thumbnail, {}, white, ingredient.texture);
            ++thumbnails;
        }
        label(ingredient.name, .83f);
        label(ingredient.available, .83f, true);
        label(ingredient.separator, .83f, true);
        label(ingredient.required, .83f);
        ingredient_count += ingredient.name.size != 0;
    }
    paint(page.cursor, page.side_cursor ? art::side_cursor : art::cursor);
    const auto before_guides = sprites.size();
    native_road_picker::append_labels(frame, 0, -1, sprites, [&](const Rect& rect, const Rect& uv, const Rect& rgba) {
        if (!std::ranges::all_of(rect, [](float value) { return value >= 0.f && value <= 1.f; })) return;
        auto& sprite = sprites.emplace_back(NativeSceneLiveSprite{native_road_picker::atlas_texture});
        std::ranges::copy(rect, sprite.rect);
        std::ranges::copy(uv, sprite.uv);
        std::ranges::copy(rgba, sprite.rgba);
    });
    uint64_t title = 14695981039346656037ull;
    for (const auto code : page.title.view()) title = (title ^ uint64_t(code)) * 1099511628211ull;
    std::fprintf(stderr, "native scene DIY Recipes: frame %llu cards %u tabs %u selected %d title %016llx ingredients %u cursor %u thumbnails %u\n",
                 static_cast<unsigned long long>(frame), card_count, category_count, selected,
                 static_cast<unsigned long long>(title), ingredient_count, unsigned(bool(page.cursor)), thumbnails);
    std::fprintf(stderr, "native scene DIY details: frame %llu new %u favorite %u facts %u guide_sprites %zu\n",
                 static_cast<unsigned long long>(frame), new_cards, favorites, details, sprites.size() - before_guides);
}
}
