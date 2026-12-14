#pragma once

#include "native_nook_miles.h"
#include "software_keyboard_atlas.h"
#include "../viewer_keyboard.h"

#include <nx/keyboard_input.h>

#include <atomic>

namespace native_software_keyboard {

using namespace native_road_picker;
using native_nook_miles::Label;
using native_nook_miles::Picture;
using native_nook_miles::picture;
namespace art = native_scene::software_keyboard_atlas;

enum class KeyType { character, control, enter, erase, shift, layout };

struct Key {
    U part{};
    Picture base, focus, icon;
    Label label;
    KeyType type{};
    bool disabled{}, shift_active{};
};

struct Page {
    U frame{};
    Picture board, header, field, underline, caret, profile;
    Label heading, entry, counter;
    U text_key{};
    std::array<Key, 64> keys;
};

inline std::mutex mutex;
inline std::array<Page, 4> pages;
inline std::atomic<U> published_frame{};

inline bool read_viewer_keyboard(U caller, uint32_t& modifiers, std::array<uint8_t, 32>& keys) {
    // The supported main's software keyboard poll, distinct from the general input-device poll.
    if (caller != nx::kModuleBase + 0x31e668c) return false;
    const auto frame = native_capture::frame();
    const auto published = published_frame.load(std::memory_order_acquire);
    if (!published || frame < published || frame - published > 3) return false;
    static auto reader = []() -> std::optional<native_scene::viewer_keyboard::Reader> {
        const auto* name = _wgetenv(L"NX_NATIVE_SCENE_CHANNEL");
        const auto* enabled = std::getenv("NX_NATIVE_SCENE_INPUT");
        if (!name || !enabled || std::string_view(enabled) != "1") return {};
        return std::optional<native_scene::viewer_keyboard::Reader>{std::in_place, name};
    }();
    if (!reader) return false;
    const auto state = reader->sample();
    if (!state.editing) return false;
    modifiers = state.modifiers;
    keys = state.keys;
    return true;
}

struct KeyPath { U part{}; KeyType type{}; };

inline KeyPath find_key(U pane) {
    for (U ancestor = parent(pane), depth = 18; ancestor && depth; ancestor = parent(ancestor), --depth) {
        if (!(read<uint8_t>(ancestor + 0x58) & 1)) return {};
        const auto field = pane_name(ancestor);
        const auto name = field.name();
        if (name.starts_with("L_BtnNml_")) return {ancestor, KeyType::character};
        if (name.starts_with("L_BtnEnter_")) return {ancestor, KeyType::enter};
        if (name == "L_BtnBS") return {ancestor, KeyType::erase};
        if (name == "L_BtnShift") return {ancestor, KeyType::shift};
        if (name == "L_BtnArray") return {ancestor, KeyType::layout};
        if (name.starts_with("L_BtnSpace_") || name.starts_with("L_InputMode_") ||
            name == "L_BtnSymbol" || name == "L_BtnLineBreak") return {ancestor, KeyType::control};
    }
    return {};
}

inline void observe(U frame, U pane, std::string_view name) {
    constexpr std::array key_names{"P_BtnBase", "P_BtnBase_00", "P_BtnBaseInv", "P_BtnCursor", "P_BtnCursor_00",
                                    "P_BtnFocus", "P_BtnFocus_00", "P_BtnForcusKey", "T_00", "P_00",
                                    "P_ShiftOn", "P_ShiftOff"};
    constexpr std::array panel_names{"P_Base", "P_Base_00", "W_TextAreaBase_00", "P_Line_00", "P_Cursor",
                                      "P_Icon_00", "T_Header_00", "T_Header", "T_Text_00", "T_TextBox_Short",
                                      "T_TextBox_Long", "T_TextLimit"};
    const bool key_pane = std::ranges::find(key_names, name) != key_names.end();
    if (!key_pane && std::ranges::find(panel_names, name) == panel_names.end()) return;
    const auto key = key_pane ? find_key(pane) : KeyPath{};
    if (key_pane && !key.part) return;
    const auto size = name == "P_Base" ? read<std::array<float, 2>>(pane + 0x50) : std::array<float, 2>{};
    const bool board = name == "P_Base" && ancestor(pane, {"N_Root", "RootPane"}) &&
        size[0] == 1870.f && size[1] >= 440.f && size[1] <= 600.f;
    const auto layout_pane = pane_name(parent(pane)).name() == "LazyFontPane" ? parent(pane) : pane;
    const bool dialog = (name == "P_Base_00" || name == "T_Header_00") &&
        ancestor(layout_pane, {"N_Dialog_00", "N_InOut_01", "RootPane"});
    const bool profile = name == "P_Icon_00" && ancestor(pane, {"N_Icon_00", "N_Dialog_00", "N_InOut_01"});
    const bool field = name == "W_TextAreaBase_00" && ancestor(pane, {"N_InOut_00", "N_Err", "N_TextArea"});
    const bool under = name == "P_Line_00" && ancestor(pane, {"W_TextAreaBase_00", "N_InOut_00", "N_Err", "N_TextArea"});
    const bool text_input = (name == "T_Text_00" && ancestor(layout_pane, {"N_Text_00", "N_InOut_00", "N_Err", "N_TextArea"})) ||
        (name == "T_TextBox_Short" && ancestor(layout_pane, {"N_TextShort", "N_TextArea", "N_Root"})) ||
        (name == "T_TextBox_Long" && ancestor(layout_pane, {"N_TextLong", "N_TextArea", "N_Root"}));
    const bool generic_heading = name == "T_Header" && ancestor(layout_pane, {"N_ScissorHeader", "N_Root", "RootPane"});
    const bool counter = name == "T_TextLimit" && ancestor(layout_pane, {"N_Root", "L_Count", "N_TextArea"});
    const bool caret = name == "P_Cursor" && read<std::array<float, 2>>(pane + 0x50) == std::array{6.f, 62.f};
    if (!key.part && !board && !dialog && !profile && !field && !under && !text_input &&
        !generic_heading && !counter && !caret) return;
    const auto region = picture(pane);
    if (!region) return;
    const auto text = [&] { return Label{*region, read_text(pane, region->bounds)}; };
    std::lock_guard lock(mutex);
    auto& page = pages[frame % pages.size()];
    if (page.frame > frame) return;
    if (page.frame != frame) page = Page{frame};
    if (key.part) {
        auto* item = native_nook_miles::entry(page.keys, key.part);
        if (!item) return;
        item->type = key.type;
        if (name == "P_BtnBase" || name == "P_BtnBase_00" || name == "P_BtnBaseInv") {
            item->base = *region;
            item->disabled = name != "P_BtnBase";
        } else if (name == "P_BtnCursor" || name == "P_BtnCursor_00" || name == "P_BtnFocus" ||
                   name == "P_BtnFocus_00" || name == "P_BtnForcusKey") {
            if (region->alpha > item->focus.alpha) item->focus = *region;
        } else if (name == "T_00") item->label = text();
        else {
            item->icon = *region;
            item->shift_active = name == "P_ShiftOn";
        }
    } else if (board) page.board = *region;
    else if (field) page.field = *region;
    else if (under) page.underline = *region;
    else if (profile) page.profile = *region;
    else if (caret) page.caret = *region;
    else if (counter) page.counter = text();
    else if (text_input) {
        page.entry = text();
        if (page.entry.text.size && page.entry.text.units[page.entry.text.size - 1] == u'\n')
            --page.entry.text.size;
        if (auto caption = native_dialogue::read_page(pane); caption && caption->size) {
            if (caption->text[caption->size - 1] == u'\n') --caption->size;
            if (caption->size) page.text_key = native_dialogue::page_key(*caption);
        }
    } else if (name == "P_Base_00") page.header = *region;
    else page.heading = text();
}

inline std::optional<Page> sample(U frame) {
    std::lock_guard lock(mutex);
    const auto& page = pages[frame % pages.size()];
    if (page.frame != frame || !page.board ||
        std::ranges::none_of(page.keys, [](const Key& key) { return bool(key.base); })) return {};
    static const bool registered = (nx::plat::set_keyboard_input_reader(read_viewer_keyboard), true);
    if (registered) published_frame.store(frame, std::memory_order_release);
    return page;
}

struct State { unsigned keys{}, units{}, focus{}; U text_key{}; };

template<class Draw, class DrawLabel, class DrawPanel>
State append(const Page& page, const Draw& draw, const DrawLabel& label, const DrawPanel& panel) {
    constexpr Bounds ink{.28f, .24f, .15f, 1.f}, warm{.91f, .77f, .57f, 1.f}, aqua{.00f, .70f, .66f, 1.f};
    const auto alpha = page.board.alpha;
    draw(Picture{{0, 0, 1, 1}, alpha}, art::white, {.62f, .78f, .60f, .62f});
    draw(page.header, art::white, {.58f, .79f, .59f, 1});
    panel(page.board, art::board, {.68f, .53f, .39f, 1}, .024f, .031f);
    panel(page.field, art::key, {.99f, .98f, .86f, 1}, .039f, .055f);
    draw(page.underline, art::underline, {.59f, .54f, .36f, 1});
    draw(page.profile, art::profile, {1, 1, 1, 1});
    label(page.heading, .96f, ink, 0.f);
    label(page.entry, 1.04f, ink, 0.f);
    label(page.counter, .66f, ink, 1.f);
    draw(page.caret, art::white, aqua);
    State state{.units = unsigned(page.entry.text.size), .text_key = page.text_key};
    for (const auto& key : page.keys) {
        auto area = key.base ? key.base : key.focus;
        if (!area) continue;
        ++state.keys;
        auto tint = warm;
        if (key.type == KeyType::enter) tint = key.disabled ? Bounds{.68f, .78f, .78f, 1} : aqua;
        if (key.type == KeyType::erase) tint = {.42f, .38f, .32f, 1};
        if (key.type == KeyType::control || key.type == KeyType::shift || key.type == KeyType::layout)
            tint = {.98f, .75f, .31f, 1};
        if (key.focus.alpha > 40) {
            panel(key.focus, art::key, aqua, .011f, .018f);
            area.bounds[0] = std::max(area.bounds[0], key.focus.bounds[0] + .0025f);
            area.bounds[1] = std::max(area.bounds[1], key.focus.bounds[1] + .0035f);
            area.bounds[2] = std::min(area.bounds[2], key.focus.bounds[2] - .0025f);
            area.bounds[3] = std::min(area.bounds[3], key.focus.bounds[3] - .0035f);
            tint = {1.f, .93f, .74f, 1};
            ++state.focus;
        }
        panel(area, art::key, tint, .010f, .016f);
        const auto key_ink = key.type == KeyType::enter || key.type == KeyType::erase ? Bounds{1, 1, 1, 1} : ink;
        label(key.label, key.type == KeyType::character ? .97f : .74f, key_ink, .5f);
        if (key.type == KeyType::erase) draw(key.icon, art::erase, key_ink);
        else if (key.type == KeyType::shift) draw(key.icon, key.shift_active ? art::shift_active : art::shift, ink);
        else if (key.type == KeyType::layout) draw(key.icon, art::switch_keys, ink);
    }
    return state;
}

} // namespace native_software_keyboard
