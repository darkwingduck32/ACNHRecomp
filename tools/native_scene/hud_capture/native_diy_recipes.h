#pragma once

#include "native_dialogue.h"
#include "diy_recipe_atlas.h"
#include "native_menu_art.h"
#include "native_road_picker.h"

#include <atomic>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <span>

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
    return {native_dialogue::SolvedPaneReads::name(pane)};
}

inline U parent(U pane) { return native_dialogue::SolvedPaneReads::parent(pane); }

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

inline Name<80> texture_binding(U pane, uint32_t format, unsigned maps = 1) {
    const U info = native_menu_art::picture_texture(pane, maps);
    const U record = info ? read<U>(info + 0x10) : 0;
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

inline Picture picture(U pane, bool rotated = false, bool reflected = false) {
    const auto flags = read<uint32_t>(pane + 0x58);
    const auto opacity = uint8_t(flags >> 16);
    if (!(flags & 1) || !opacity) return {};
    const auto transform = read<std::array<float, 12>>(pane + 0x70);
    const auto size = read<std::array<float, 2>>(pane + 0x50);
    const float scale_x = reflected ? std::abs(transform[0]) : transform[0];
    const float scale_y = reflected ? std::abs(transform[5]) : transform[5];
    if (!(size[0] > 0.f && size[1] > 0.f && size[0] <= 1920 && size[1] <= 1080 &&
          scale_x > 0.f && scale_y > 0.f)) return {};
    if (!rotated && (std::abs(transform[1]) >= .001f || std::abs(transform[4]) >= .001f)) return {};
    const auto origin = flags >> 24;
    const float xy = rotated ? transform[1] : 0.f, yx = rotated ? transform[4] : 0.f;
    const float half_w = (size[0] * scale_x + size[1] * std::abs(xy)) * .5f;
    const float half_h = (size[1] * scale_y + size[0] * std::abs(yx)) * .5f;
    const float local_x = (origin & 3) == 1 ? size[0] * .5f : (origin & 3) == 2 ? -size[0] * .5f : 0.f;
    const float local_y = (origin & 12) == 4 ? -size[1] * .5f : (origin & 12) == 8 ? size[1] * .5f : 0.f;
    const float x = transform[3] + local_x * transform[0] + local_y * xy;
    const float y = transform[7] + local_y * transform[5] + local_x * yx;
    const Rect box{.5f + (x - half_w) / 1920.f, .5f - (y + half_h) / 1080.f,
                   .5f + (x + half_w) / 1920.f, .5f - (y - half_h) / 1080.f};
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

inline unsigned decimal(const Text& label) {
    unsigned number = 0;
    if (label.size > 5) return 0;
    for (const auto c : label.view()) {
        if (c < u'0' || c > u'9') return 0;
        number = number * 10 + unsigned(c - u'0');
    }
    return number;
}

struct Category {
    Picture icon, label_background;
    Text label;
    std::optional<unsigned> artwork;
};
struct Card {
    U part{};
    Picture body, ready, ready_background, thumbnail, new_badge, favorite;
    Text new_label, ready_label;
    uint32_t texture{};
    uint32_t color{};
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
    bool side_cursor{}, workbench{};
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

struct CraftConfirmation {
    Picture panel;
    Text message;
    std::array<Text, 2> options{};
    std::array<Picture, 2> buttons{};
    int focus = -1;
};

struct WorkbenchQuantity {
    Picture panel, picker, action_button, cursor;
    std::array<Picture, 2> arrows{};
    std::array<Text, 12> digits{};
    size_t digit_count{};
    Text title, heading, hint, materials, action;
    std::array<Ingredient, 6> ingredients{};

    explicit operator bool() const { return panel && picker; }
};

struct Workbench {
    U frame{};
    Picture background, panel, preview, preview_capture, action_button;
    Text title, materials, action, quantity_control, made;
    std::array<Ingredient, 6> ingredients{};
    CraftConfirmation confirm;
    WorkbenchQuantity quantity;
};

struct WorkbenchChoice {
    U frame{};
    Text title;
    uint32_t texture{};
};

inline std::array<Page, 4> pages;
inline std::array<Workbench, 4> workbenches;
inline WorkbenchChoice workbench_choice;
inline std::atomic<U> quantity_observed{};
inline std::mutex mutex;

inline bool workbench_grid(const Page& page) {
    return page.workbench && page.card_count != 0;
}

inline bool workbench_active(U frame) {
    std::lock_guard lock(mutex);
    const auto& bench = workbenches[frame % workbenches.size()];
    const auto& page = pages[frame % pages.size()];
    return (bench.frame == frame && (bench.background || (bench.panel && bench.preview) || bench.quantity)) ||
           (page.frame == frame && workbench_grid(page));
}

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

inline bool observe_quantity(U frame, U pane, std::string_view name, U picker, U material, bool button) {
    const auto region = picture(pane, true, picker && name == "W_Frame_00");
    if (!region) return true;
    const auto caption = name.starts_with("T_") ? text(pane, region) : Text{};
    const auto texture = material && name == "P_Icon_00" ?
        native_menu_art::dynamic_icon(native_menu_art::picture_texture(pane)) : 0;
    const bool previous = picker && ancestor(pane, "L_Prev_00");
    const bool next = picker && ancestor(pane, "L_Next_00");
    const bool roll = picker && decimal(caption) && part(pane, "L_Btn_");

    std::lock_guard lock(mutex);
    if (native_capture::frame() != frame) return true;
    auto& bench = workbenches[frame % workbenches.size()];
    if (bench.frame != frame) bench = Workbench{.frame = frame};
    auto& quantity = bench.quantity;
    if (picker) {
        if (name == "W_WorkBenchBase_00") {
            quantity.picker = region;
            quantity_observed.store(frame, std::memory_order_relaxed);
        }
        else if (name == "W_Frame_00" && (previous || next)) quantity.arrows[next ? 1 : 0] = region;
        else if (roll) {
            // The title repositions a digit pane for several entries in the same frame.
            const auto digits = std::span(quantity.digits).first(quantity.digit_count);
            const bool duplicate = std::ranges::any_of(digits, [&](const Text& value) {
                return value.view() == caption.view() && value.picture.box == caption.picture.box;
            });
            if (!duplicate && quantity.digit_count < quantity.digits.size())
                quantity.digits[quantity.digit_count++] = caption;
        }
    } else if (material) {
        const auto at = index(material);
        if (at >= quantity.ingredients.size()) return true;
        auto& ingredient = quantity.ingredients[at];
        if (texture) { ingredient.texture = texture; ingredient.thumbnail = region; }
        else if (name == "T_Name_00") ingredient.name = caption;
        else if (name == "T_Num_00") ingredient.available = caption;
        else if (name == "T_NeedNum_00") ingredient.required = caption;
        else if (name == "T_Slash_00") ingredient.separator = caption;
        else if (name == "P_NameLine_01") ingredient.rule = region;
        else if (name == "P_NumBase_00") ingredient.number_background = region;
    } else if (button) {
        if (name == "T_Text_01" || name == "T_TextInv_01") quantity.action = caption;
        else if (name == "P_Capture_00") quantity.action_button = region;
    } else if (name == "P_Change_01" && read<std::array<float, 2>>(pane + 0x50) == std::array{1814.f, 984.f}) {
        quantity.panel = region;
        quantity_observed.store(frame, std::memory_order_relaxed);
    } else if (name == "P_Cursor_00") quantity.cursor = region;
    else if (name == "T_Name_00") quantity.title = caption;
    else if (name == "T_Material_00") quantity.materials = caption;
    else if (name == "T_Num_00") quantity.heading = caption;
    else if (name == "T_SetNum_00") quantity.hint = caption;
    return true;
}

inline bool observe_workbench(U frame, U pane, std::string_view name) {
    constexpr std::array names{"P_BG_00", "P_Change_01", "P_pict_00", "P_Capture_00", "P_Icon_00", "P_NameLine_01",
                               "T_Name_00", "T_Material_00", "T_Num_00", "T_NeedNum_00", "T_Slash_00", "T_Made_00",
                               "T_More_01", "T_SetNum_00", "T_Text_00", "T_Text_01", "T_Text_02", "T_Text_03",
                               "T_TextInv_01", "W_BaseLoop_00", "W_WorkBenchBase_00", "W_Frame_00", "P_NumBase_00",
                               "P_Cursor_00"};
    if (std::ranges::find(names, name) == names.end()) return false;
    const bool background = (name == "P_BG_00" || name == "P_Change_01" || name == "P_pict_00") &&
        ancestor(pane, "N_InOutBG_00", 4);
    const auto information = ancestor(pane, "N_ChangeInfo_00");
    const auto info_parent = parent(information);
    const bool info = pane_name(info_parent).view() == "N_InOut_00" &&
        pane_name(parent(info_parent)).view() == "N_Rotate_00";
    const bool quantity_control = !info && name == "T_More_01" && ancestor(pane, "N_Align_01", 4);
    const auto recent_quantity = quantity_observed.load(std::memory_order_relaxed);
    const bool quantity_marker = name == "W_WorkBenchBase_00" || (name == "P_Change_01" &&
        read<std::array<float, 2>>(pane + 0x50) == std::array{1814.f, 984.f});
    if (!info && !background && !quantity_control &&
        (quantity_marker || (recent_quantity && recent_quantity <= frame && frame - recent_quantity <= 1))) {
        const auto picker = ancestor(pane, "L_NumSelectBtn_00");
        const auto body = ancestor(pane, "N_InOut_00");
        const auto rotate = parent(body);
        if (picker || (pane_name(rotate).view() == "N_Rotate_00" && pane_name(parent(rotate)).view() == "RootPane"))
            return observe_quantity(frame, pane, name, picker, part(pane, "L_Material_"), ancestor(pane, "L_CraftBtn_00") != 0);
    }
    const bool modal = ancestor(pane, "N_Normal_00") &&
        (ancestor(pane, "N_Loop_00", 8) || ancestor(pane, "N_Loop_01", 10) ||
         (name == "P_Capture_00" && ancestor(pane, "N_Scale_00", 2)));
    if (!background && !info && !quantity_control && !modal) return false;
    const auto region = picture(pane, true);
    if (!region) return true;

    const auto material = info ? part(pane, "L_Material_") : 0;
    const auto caption = name.starts_with("T_") ? text(pane, region) : Text{};
    const auto texture = material && name == "P_Icon_00" ?
        native_menu_art::dynamic_icon(native_menu_art::picture_texture(pane)) : 0;
    const auto button = ancestor(pane, "L_CraftBtn_00") != 0;
    const auto left = modal && ancestor(pane, "L_BtnL_00");
    const auto right = modal && ancestor(pane, "L_BtnR_00");
    if (modal && !left && !right && name != "T_Text_00" && name != "P_Capture_00") return false;

    std::lock_guard lock(mutex);
    if (native_capture::frame() != frame) return true;
    auto& bench = workbenches[frame % workbenches.size()];
    if (bench.frame != frame) bench = Workbench{.frame = frame};
    if (background) {
        if (name == "P_BG_00" && texture_binding(pane, 0x3a06, 3).view() == "WorkBenchBG^_J") bench.background = region;
        else if (name == "P_Change_01" && texture_binding(pane, 0x1d01).view() == "White_00^r") bench.panel = region;
        else if (name == "P_pict_00" && texture_binding(pane, 0x2d06).view() == "WorkBenchInfoBG2^w") bench.preview = region;
    } else if (material) {
        const auto at = index(material);
        if (at >= bench.ingredients.size()) return true;
        auto& ingredient = bench.ingredients[at];
        if (texture) { ingredient.texture = texture; ingredient.thumbnail = region; }
        else if (name == "T_Name_00") ingredient.name = caption;
        else if (name == "T_Num_00") ingredient.available = caption;
        else if (name == "T_NeedNum_00") ingredient.required = caption;
        else if (name == "T_Slash_00") ingredient.separator = caption;
        else if (name == "P_NameLine_01") ingredient.rule = region;
    } else if (modal) {
        auto& confirm = bench.confirm;
        if (left || right) {
            const size_t at = right ? 1 : 0;
            if (name == "T_Text_01") confirm.options[at] = caption;
            else if (name == "P_Capture_00") confirm.buttons[at] = region;
            else if (name == "W_BaseLoop_00" && ancestor(pane, "N_Select_00", 4)) confirm.focus = int(at);
        } else if (name == "P_Capture_00" && ancestor(pane, "N_InOut_00", 4)) confirm.panel = region;
        else if (name == "T_Text_00") confirm.message = caption;
    } else if (button) {
        if (name == "T_Text_01" || name == "T_TextInv_01") bench.action = caption;
        else if (name == "P_Capture_00") bench.action_button = region;
    } else if (name == "T_Name_00") bench.title = caption;
    else if (name == "T_Material_00") bench.materials = caption;
    else if (name == "T_More_01") bench.quantity_control = caption;
    else if (name == "T_Made_00") bench.made = caption;
    else if (name == "P_Capture_00" && info) bench.preview_capture = region;
    return true;
}

inline void observe(U pane) {
    const U frame = native_capture::frame();
    if (!pane || !observing(frame)) return;
    const auto flags = read<uint32_t>(pane + 0x58);
    if (!(flags & 1) || !uint8_t(flags >> 16)) return;
    const auto field = pane_name(pane);
    const auto name = field.view();
    if ((name.starts_with("P_") || name.starts_with("T_") || name.starts_with("W_")) &&
        observe_workbench(frame, pane, name)) return;
    constexpr std::array card_panes{"P_CardDIY_00", "P_CardCook_00", "P_CardTapa_00", "P_CardNook_00"};
    const auto card_kind = std::ranges::find(card_panes, name);
    const auto detail = std::ranges::find(Page::detail_names, name);
    const bool card_badge = name == "W_NewBase_00" || name == "T_New_00" || name == "P_Star_02";
    const bool ready = name == "P_CanMakeIcon_00" || name == "P_CanMakeIconCook_00";
    const bool cursor = name == "P_Cursor_00" || name == "P_Side_00";
    U card = 0, category = 0, ingredient = 0;
    const bool ready_content = name == "W_CanMake_00" || name == "T_CanMake_00";
    bool requires_workbench = ready_content;
    if (card_kind != card_panes.end() || ready || card_badge || ready_content) {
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
        if (!ingredient && !ancestor(pane, "N_ItemName_00", 2)) {
            if (name != "T_Name_00" || !ancestor(pane, "L_ItemName_00")) return;
            requires_workbench = true;
        }
    } else if (cursor) {
        if (!ancestor(pane, "L_Cursor_00")) return;
    } else if (name == "P_Base_00") {
        if (read<std::array<float, 2>>(pane + 0x50) != std::array{1920.f, 1080.f} ||
            pane_name(parent(pane)).view() != "N_InOut_00" || read<uint8_t>(pane + 0x5b) != 8) return;
    } else if (name != "P_Tex_00" && name != "W_CategoryBase_00" && name != "T_Empty_00" &&
               name != "T_L_00" && name != "T_R_00") return;

    const auto root = page_root(pane);
    if (!root) return;
    const bool workbench = ancestor(pane, "N_ChangeList_00", 16) != 0;
    if (requires_workbench && !workbench) return;
    const auto draw = picture(pane, workbench);
    if (!draw) return;
    const auto label = name.starts_with("T_") ? text(pane, draw) : Text{};
    const auto icon = category && name.starts_with("P_Icon_") ? category_art(pane) : std::nullopt;
    const auto thumbnail = (card || ingredient) && name == "P_Icon_00"
        ? native_menu_art::dynamic_icon(native_menu_art::picture_texture(pane, card && workbench ? 2 : 1)) : 0;
    std::lock_guard lock(mutex);
    if (native_capture::frame() != frame) return;
    auto& page = pages[frame % pages.size()];
    if (page.frame != frame) page = Page{.frame = frame, .root = root};
    if (page.root != root) {
        if (name != "P_Base_00") return;
        page = Page{.frame = frame, .root = root};
    }
    page.workbench |= workbench;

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
            if (workbench) value->color = read<uint32_t>(read<U>(pane + 0xd8) + 0xc) & 0xffffff;
        } else if (name == "W_NewBase_00") value->new_badge = draw;
        else if (name == "T_New_00") value->new_label = label;
        else if (name == "P_Star_02") value->favorite = draw;
        else if (name == "W_CanMake_00") value->ready_background = draw;
        else if (name == "T_CanMake_00") value->ready_label = label;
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
    Workbench bench;
    WorkbenchChoice choice;
    {
        std::lock_guard lock(mutex);
        const auto& current = pages[frame % pages.size()];
        const auto& workshop = workbenches[frame % workbenches.size()];
        if (current.frame == frame) page = current;
        if (workshop.frame == frame) bench = workshop;
        if (workbench_grid(page) && page.cursor && page.title.size && frame >= workbench_choice.frame) {
            const auto& cursor = page.cursor.box;
            const auto cards = std::span(page.cards).first(page.card_count);
            const auto active = std::ranges::find_if(cards, [&](const Card& card) {
                const auto& box = card.body.box;
                return card.texture && card.body && box[0] <= cursor[0] && cursor[0] <= box[2] &&
                    box[1] <= cursor[1] && cursor[1] <= box[3];
            });
            if (active != cards.end()) workbench_choice = {frame, page.title, active->texture};
        }
        if (workbench_choice.frame <= frame && frame - workbench_choice.frame <= 600) choice = workbench_choice;
    }
    const bool quantity = bool(bench.quantity);
    const bool detail = quantity || (bench.panel && bench.preview);
    const bool workbench = bench.background || detail || workbench_grid(page);
    if (!workbench && (!page.background || !page.tab_bar)) return;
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
    const auto guides = [&] {
        native_road_picker::append_labels(frame, 0, -1, sprites, [&](const Rect& rect, const Rect& uv, const Rect& rgba) {
            if (!std::ranges::all_of(rect, [](float value) { return value >= 0.f && value <= 1.f; })) return;
            auto& sprite = sprites.emplace_back(NativeSceneLiveSprite{native_road_picker::atlas_texture});
            std::ranges::copy(rect, sprite.rect);
            std::ranges::copy(uv, sprite.uv);
            std::ranges::copy(rgba, sprite.rgba);
        });
    };
    const auto ingredient_row = [&](const Ingredient& ingredient) {
        paint(ingredient.rule, art::divider, ink);
        paint(ingredient.gauge_background, art::solid, ink);
        paint(ingredient.gauge, art::solid, warm);
        paint(ingredient.number_background, art::solid, warm);
        if (ingredient.thumbnail) paint(ingredient.thumbnail, {}, white, ingredient.texture);
        label(ingredient.name, .83f);
        label(ingredient.available, .83f, true, ink, true);
        label(ingredient.separator, .83f, true);
        label(ingredient.required, .83f, false, ink, true);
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

    if (workbench) {
        auto opacity = std::max({bench.panel.alpha, bench.quantity.panel.alpha, page.background.alpha, page.cursor.alpha});
        for (const auto& card : std::span(page.cards).first(page.card_count))
            opacity = std::max({opacity, card.body.alpha, card.thumbnail.alpha});
        const auto background = bench.background ? bench.background : Picture{{0, 0, 1, 1}, opacity};
        paint(background, art::workbench_wood);
    }
    else paint(page.background, art::background);
    if (detail) {
        constexpr Rect cream{.98f, .94f, .80f, 1}, teal{.03f, .70f, .63f, 1};
        const auto& selected = bench.quantity;
        const auto& ingredients = quantity ? selected.ingredients : bench.ingredients;
        const auto& name = quantity ? selected.title : bench.title;
        constexpr Rect quantity_paper{.96f, .83f, .58f, 1};
        paint(quantity ? selected.panel : bench.panel, art::craft_detail, quantity ? quantity_paper : cream);
        if (!quantity) paint(bench.preview, art::craft_preview, {.26f, .24f, .18f, 1.f});
        const bool recipe_texture = !quantity && bench.preview_capture && choice.texture && choice.title.view() == name.view();
        if (recipe_texture) {
            auto artwork = bench.preview_capture;
            auto& box = artwork.box;
            const float x = (box[0] + box[2]) * .5f, y = (box[1] + box[3]) * .5f;
            const float side = std::min(box[3] - box[1], (box[2] - box[0]) * (16.f / 9.f)) * .7f;
            box = {x - side * (9.f / 32.f), y - side * .5f, x + side * (9.f / 32.f), y + side * .5f};
            paint(artwork, {}, white, choice.texture);
        }
        auto title = name;
        if (!quantity && bench.preview) {
            title.picture.box[0] = std::max(title.picture.box[0], bench.preview.box[0] + .035f);
            title.picture.box[2] = std::max(title.picture.box[2], bench.preview.box[2]);
        }
        label(title, 1.2f);
        label(quantity ? selected.materials : bench.materials, .92f);
        for (const auto& ingredient : ingredients) ingredient_row(ingredient);
        paint(quantity ? selected.action_button : bench.action_button, art::craft_button, teal);
        label(quantity ? selected.action : bench.action, 1.02f, true, white, true);
        if (!quantity) label(bench.made, .72f, true);
        if (!quantity && bench.quantity_control.size) {
            paint(bench.quantity_control.picture, art::craft_quantity, warm);
            label(bench.quantity_control, .81f, true, ink, true);
        }
        if (quantity) {
            constexpr Rect picker_color{1.f, .94f, .73f, 1};
            paint(selected.picker, art::quantity_picker, picker_color);
            label(selected.heading, 1.18f, false, ink, true);
            label(selected.hint, .85f);
            const auto& box = selected.picker.box;
            const auto center = (box[1] + box[3]) * .5f;
            const Text* value = nullptr;
            float distance = (box[3] - box[1]) * .5f;
            for (const auto& digit : std::span(selected.digits).first(selected.digit_count)) {
                if (!digit.picture || !decimal(digit)) continue;
                const auto& digit_box = digit.picture.box;
                const auto offset = std::abs((digit_box[1] + digit_box[3]) * .5f - center);
                if (offset >= distance) continue;
                distance = offset;
                value = &digit;
            }
            if (value) label(*value, 2.02f, true, ink, true);
            for (size_t i = 0; i < selected.arrows.size(); ++i) {
                auto arrow = selected.arrows[i];
                if (!arrow) continue;
                auto& area = arrow.box;
                const auto x = (area[0] + area[2]) * .5f, y = i ? area[3] : area[1];
                const auto w = (area[2] - area[0]) * .17f, h = w * (8.f / 9.f);
                area = {x - w, y - h, x + w, y + h};
                paint(arrow, i ? art::quantity_down : art::quantity_up, teal);
            }
            paint(selected.cursor, art::cursor);
            std::fprintf(stderr,
                "native scene workbench quantity frame=%llu count=%u first=%u/%u second=%u/%u arrows=%u\n",
                static_cast<unsigned long long>(frame), value ? decimal(*value) : 0,
                decimal(ingredients[0].available), decimal(ingredients[0].required),
                decimal(ingredients[1].available), decimal(ingredients[1].required),
                unsigned(bool(selected.arrows[0])) + unsigned(bool(selected.arrows[1])));
        }
        const bool confirm_open = bench.confirm.panel && bench.confirm.message.size;
        if (confirm_open) {
            const auto& confirm = bench.confirm;
            paint(confirm.panel, art::craft_confirm, {1.f, .985f, .875f, 1.f});
            auto line = confirm.message;
            const auto message = confirm.message.view();
            const auto rows = 1 + std::ranges::count(message, u'\n');
            const auto height = .044f;
            const auto middle = (line.picture.box[1] + line.picture.box[3]) * .5f;
            size_t start = 0;
            for (size_t row = 0; start < message.size(); ++row) {
                const auto end = message.find(u'\n', start);
                const auto piece = message.substr(start, end == std::u16string_view::npos ? end : end - start);
                std::ranges::copy(piece, line.units.begin());
                line.size = uint16_t(piece.size());
                line.picture.box[1] = middle - float(rows) * height * .5f + float(row) * height;
                line.picture.box[3] = line.picture.box[1] + height;
                label(line, 1.f, true, ink, true);
                if (end == std::u16string_view::npos) break;
                start = end + 1;
            }
            for (size_t i = 0; i < confirm.options.size(); ++i) {
                const auto color = confirm.focus == int(i) ? Rect{.02f, .59f, .54f, 1} : teal;
                paint(confirm.buttons[i], art::craft_button, color);
                label(confirm.options[i], .88f, true, white, true);
            }
            if (confirm.focus >= 0 && confirm.buttons[size_t(confirm.focus)]) {
                const auto& button = confirm.buttons[size_t(confirm.focus)];
                const auto right = button.box[2];
                const auto bottom = button.box[3];
                paint({{right - .014f, bottom - .030f, right + .021f, bottom + .032f}, button.alpha}, art::cursor);
            }
        }
        const auto count = std::ranges::count_if(ingredients, [](const Ingredient& item) { return item.name.size; });
        uint64_t title_key = 14695981039346656037ull;
        for (const auto code : name.view()) title_key = (title_key ^ code) * 1099511628211ull;
        std::fprintf(stderr, "native scene workbench detail frame=%llu title=%016llx ingredients=%zu art=%08x confirm=%u focus=%d\n",
                     static_cast<unsigned long long>(frame), static_cast<unsigned long long>(title_key),
                     size_t(count), recipe_texture ? choice.texture : 0, unsigned(confirm_open), bench.confirm.focus);
        guides();
        return;
    }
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
        auto card_tint = white;
        if (workbench && card.color) {
            for (unsigned i = 0; i < 3; ++i) {
                const auto value = float(card.color >> (8 * i) & 255) / 255.f;
                card_tint[i] = value <= .0031308f ? value * 12.92f : 1.055f * std::pow(value, 1.f / 2.4f) - .055f;
            }
        }
        paint(card.body, workbench ? art::workbench_card : art::card(card.kind), card_tint);
        if (card.thumbnail && card.body) {
            paint(card.thumbnail, {}, white, card.texture);
            ++thumbnails;
        }
        if (workbench) paint(card.ready_background, art::solid, {1.f, .79f, .13f, 1.f});
        paint(card.ready, card.cooking ? art::can_cook : art::can_make);
        label(card.ready_label, .64f, true, ink, true);
        paint(card.favorite, art::favorite, {1.f, .86f, .16f, 1.f});
        new_badge(card);
        favorites += bool(card.favorite);
        new_cards += bool(card.new_badge);
        card_count += bool(card.body);
    }
    paint(page.title_rule, art::divider);
    auto title_label = page.title;
    if (workbench && page.cursor && title_label.size && choice.texture && choice.title.view() == title_label.view()) {
        const float x = std::clamp(page.cursor.box[0] - .04f, .15f, .85f);
        const float y = std::max(.05f, page.cursor.box[1] - .23f);
        title_label.picture.box = {x - .145f, y, x + .145f, y + .055f};
    }
    label(title_label, 1.2f, workbench, ink, workbench);
    for (const auto& detail : page.details) {
        label(detail, .82f, true, ink, true);
        details += detail.size != 0;
    }
    label(page.empty, 1.05f, true);
    label(page.left_button, .9f, true);
    label(page.right_button, .9f, true);
    for (const auto& ingredient : page.ingredients) {
        ingredient_row(ingredient);
        thumbnails += bool(ingredient.thumbnail);
        ingredient_count += ingredient.name.size != 0;
    }
    paint(page.cursor, page.side_cursor ? art::side_cursor : art::cursor);
    const auto before_guides = sprites.size();
    guides();
    uint64_t title = 14695981039346656037ull;
    for (const auto code : page.title.view()) title = (title ^ uint64_t(code)) * 1099511628211ull;
    std::fprintf(stderr, "native scene DIY Recipes: frame %llu cards %u tabs %u selected %d title %016llx ingredients %u cursor %u thumbnails %u\n",
                 static_cast<unsigned long long>(frame), card_count, category_count, selected,
                 static_cast<unsigned long long>(title), ingredient_count, unsigned(bool(page.cursor)), thumbnails);
    std::fprintf(stderr, "native scene DIY details: frame %llu new %u favorite %u facts %u guide_sprites %zu\n",
                 static_cast<unsigned long long>(frame), new_cards, favorites, details, sprites.size() - before_guides);
    if (workbench)
        std::fprintf(stderr, "native scene workbench grid frame=%llu title=%016llx cards=%u thumbnails=%u focus_art=%08x\n",
                     static_cast<unsigned long long>(frame), static_cast<unsigned long long>(title),
                     card_count, thumbnails, choice.texture);
}
}
