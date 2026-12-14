#pragma once
#include "native_capture.h"
#ifdef NX_COMPILED_NATIVE_LIVE_MINIMAP
#include "native_minimap_live.h"
#include "native_full_map.h"
#include <cmath>
#endif

namespace native_minimap_capture {
using native_capture::Row;
using native_capture::U;
using native_capture::read_metadata;

inline constexpr U page_type = 0x49e1dd8;
inline constexpr U selector_site = 0x2e2703c;
inline constexpr U pane_site = 0x27d6e8;
inline constexpr const char* pane_names[] = {
    "W_Base_00", "L_MapMini_00", "N_InOut_01", "P_Capture_00", "P_Map_00"
};

template<class T>
inline T load(U object, U offset = 0) {
    T value{};
    return object && read_metadata(&value, object + offset, sizeof(value)) ? value : T{};
}

struct Selection {
    U page{}, layout{}, object{}, controller{}, frame{};
    uint32_t key{};
};
inline Selection latest;

inline bool capture_enabled() {
    const auto& sink = native_capture::sink();
    return sink.path && *sink.path && !sink.done.load(std::memory_order_relaxed);
}

inline bool tracking_selection() {
#ifdef NX_COMPILED_NATIVE_LIVE_MINIMAP
    if (native_minimap_live::enabled()) return true;
#endif
    return capture_enabled();
}

inline bool observing(U id) {
#ifdef NX_COMPILED_NATIVE_LIVE_MINIMAP
    if (native_minimap_live::observing(id)) return true;
#endif
    return native_capture::sink().range(id);
}

inline void reset(U page) {
    if (!tracking_selection()) return;
    auto& sink = native_capture::sink();
    std::lock_guard guard(sink.lock);
    if (latest.page == page) latest = {};
}

inline U layout_object(U layout) { return load<U>(load<U>(layout, 0x3f8)); }

inline void selection(U page, U controller, uint32_t bits, U base) {
    if (!tracking_selection() || load<U>(page) != base + page_type || !controller) return;
    auto& sink = native_capture::sink();
    uint32_t key = 0;
    if (bits == 0x3f800000) key = 1;
    else if (bits == 0x40000000) key = 2;
    else if (bits != 0) return;
    const U frame = native_capture::frame(), layout = load<U>(page, 0x210);
    const U object = layout_object(layout);
    if (!object || load<U>(load<U>(object, 0x228)) != controller) return;
    std::lock_guard guard(sink.lock);
    latest = {page, layout, object, controller, frame, key};
}

inline void record(Row row, unsigned category) {
    if (native_capture::frame() != row.frame) return;
#ifdef NX_COMPILED_NATIVE_LIVE_MINIMAP
    native_minimap_live::publish(row);
#endif
    auto& sink = native_capture::sink();
    if (!sink.range(row.frame)) return;
    std::lock_guard guard(sink.lock);
    static std::array<std::array<unsigned, 3>, 3> counts{};
    auto& count = counts[category][row.frame + 1 - sink.start];
    if (count > 32) return;
    if (count++ == 32) sink.add_locked({110, category, row.frame});
    else sink.add_locked(row);
}

inline void page(U page, U base, uint32_t query, U site) {
    const U frame = native_capture::frame();
    if (!observing(frame) || load<U>(page) != base + page_type) return;
    auto& sink = native_capture::sink();
    const U layout = load<U>(page, 0x210), object = layout_object(layout);
    if (!object) return;
    const U controller = load<U>(load<U>(object, 0x228));
    const U part = load<U>(layout, 0x570);
    const U visibility = load<U>(object, 0x1b0);
    Row row{108, query, frame, page, layout, object, site, part, visibility};
    {
        std::lock_guard guard(sink.lock);
        if (latest.page != page || latest.layout != layout || latest.object != object ||
            !controller || latest.controller != controller || latest.frame > frame) {
            row.words[0] = UINT32_MAX;
        } else {
            row.words[0] = latest.key;
            row.words[1] = static_cast<uint32_t>(latest.frame);
        }
    }
    if (!read_metadata(row.words.data() + 2, page + 0x1b0, 4) ||
        !read_metadata(row.words.data() + 3, layout + 0x48, 4) ||
        !read_metadata(row.words.data() + 4, page + 0x238, 8) ||
        load<U>(page, 0x210) != layout || layout_object(layout) != object ||
        load<U>(page) != base + page_type) return;
    record(row, query == 2 ? 0 : 1);
}

inline void hiding(U page, U base, U site) {
    const U frame = native_capture::frame();
    if (!observing(frame) || load<U>(page) != base + page_type) return;
    record({108, 3, frame, page, load<U>(page, 0x210), 0, site}, 1);
}

inline bool named(U pane, const char* name) {
    std::array<char, 25> text{};
    if (!pane || !read_metadata(text.data(), pane + 0xb0, text.size())) return false;
    const size_t length = std::strlen(name);
    return length < text.size() && text[length] == '\0' &&
           std::memcmp(text.data(), name, length) == 0;
}

#ifdef NX_COMPILED_NATIVE_LIVE_MINIMAP
inline std::optional<native_minimap_live::Icon> icon_part(std::string_view name) {
    using native_minimap_live::Icon;
    if (name == "L_MapIconPlayer_00") return Icon::player;
    if (name == "L_IconInfoTent_00") return Icon::information_tent;
    if (name == "L_IconOffice_00") return Icon::office;
    if (name == "L_IconAirport_00") return Icon::airport;
    if (name == "L_IconMuseum_00") return Icon::museum;
    if (name == "L_IconMarket_00") return Icon::market;
    if (name == "L_IconCamp_00") return Icon::campsite;
    if (name == "L_IconTailor_00") return Icon::tailor;
    if (name == "L_IconHotel_00") return Icon::hotel;
    if (name.starts_with("L_IconNPCHouse_0") && name.size() == 17) return Icon::villager_house;
    if (name.starts_with("L_IconPlayerHouse_0") && name.size() == 20) return Icon::player_house;
    return {};
}

inline native_scene::minimap::Structure structure_part(std::string_view parent, std::string_view picture) {
    using enum native_scene::minimap::Structure;
    if (parent == "N_IconOpenSpace_00" && picture == "P_pict_00") return plaza;
    const bool border = picture == "P_IconFrame_00";
    if (picture == "P_Icon_00" || border) {
        if (parent == "N_IconSlope_00") return border ? incline_frame : incline;
        if (parent == "N_IconBridge_00") return border ? bridge_frame : bridge;
    }
    return empty;
}

inline std::optional<uint32_t> solved_marker_type(native_scene::minimap::Icon icon, U pane, bool large = false) {
    using native_scene::minimap::Icon;
    if (icon == Icon::player) return 0;

    // The Type animation changes the picture's material texture map before the
    // pane transform is solved. The bound TextureInfo refers to its live BRTI.
    const U material = load<U>(pane, 0xd8);
    if ((load<uint32_t>(material, 0x14) & 3) != 1) return std::nullopt;
    const U texture_info = load<U>(load<U>(material, 0x18), 8);
    const U texture = load<U>(texture_info, 0x10);
    if (load<uint32_t>(texture) != 0x49545242 || load<uint32_t>(texture, 0x1c) != 0x1e01)
        return std::nullopt;
    const U name = load<U>(texture, 0x60);
    const auto size = load<uint16_t>(name);
    std::array<char, 32> text{};
    if (!size || size >= text.size() || !read_metadata(text.data(), name + 2, size + 1) || text[size] != '\0')
        return std::nullopt;
    return native_scene::minimap::marker_type(icon, {text.data(), size}, large);
}

inline void solved_sea_pattern(U frame, U pane, U draw_info) {
    using namespace native_scene::minimap;
    const auto flags = load<uint32_t>(pane, 0x58);
    const uint32_t alpha = (flags >> 16) & 255;
    if (!(flags & 1) || !alpha || (flags >> 24) != 8) return;
    const U sea = load<U>(pane, 0x18), inner = load<U>(sea, 0x18), outer = load<U>(inner, 0x18);
    if (!named(sea, "N_Sea_00") || !named(inner, "N_InOut_00") || !named(outer, "N_InOut_01") ||
        !named(load<U>(outer, 0x18), "RootPane") || !(load<uint8_t>(sea, 0x58) & 1) ||
        !(load<uint8_t>(inner, 0x58) & 1)) return;
    const auto size = load<std::array<float, 2>>(pane, 0x50);
    const auto repeats = sea_pattern_repeats(size);
    if (!repeats) return;
    const auto rectangle = picture_rectangle(load<std::array<float, 12>>(pane, 0x70), size, flags >> 24);
    if (!rectangle) return;
    native_minimap_live::publish_marker(frame, {pane, outer, draw_info,
        {Icon::sea_pattern, *rectangle, {1, 1, 1, float(alpha) / 255}, repeats}});
}

inline void solved_marker(U frame, U pane, U draw_info, std::string_view picture) {
    using native_minimap_live::Icon;
    using native_scene::minimap::Structure;
    const auto flags = load<uint32_t>(pane, 0x58);
    const uint32_t alpha = (flags >> 16) & 255;
    if (!(flags & 1) || !alpha) return;
    std::optional<Icon> icon;
    auto structure = Structure::empty;
    U outer{}, capture{}, full_map{};
    U parent = load<U>(pane, 0x18);
    for (unsigned depth = 0; parent && depth < 12; ++depth, parent = load<U>(parent, 0x18)) {
        std::array<char, 25> name{};
        if (!read_metadata(name.data(), parent + 0xb0, 24) || !(load<uint8_t>(parent, 0x58) & 1)) return;
        std::string_view label(name.data());
        if (label == "L_MapMini_00") {
            const U inner = load<U>(parent, 0x18);
            outer = load<U>(inner, 0x18);
            if (!named(inner, "N_InOut_00") || !named(outer, "N_InOut_01") ||
                !named(load<U>(outer, 0x18), "RootPane")) return;
            break;
        }
        if (label == "L_Map_00") {
            full_map = native_full_map::map_root(parent);
            break;
        }
        if (label == "N_Capture_00") {
            if (structure == Structure::empty) return;
            capture = parent;
        }
        if (label == "RootPane" && !native_full_map::named(load<U>(parent, 0x18), "L_Map_00")) return;
        if (!capture) {
            if (!icon) icon = icon_part(label);
            if (structure == Structure::empty) structure = structure_part(label, picture);
        }
    }
    if (!outer && !full_map) return;

    const auto size = load<std::array<float, 2>>(pane, 0x50);
    const auto position = load<std::array<float, 12>>(pane, 0x70);
    if (capture) {
        if (full_map) return;
        // The offscreen capture evaluates in map coordinates about the capture center.
        // A second evaluation in screen coordinates can visit the same pane.
        if ((flags >> 24) != 0 || !(std::abs(position[3]) < 200) || !(std::abs(position[7]) < 170) ||
            !(1 <= size[0] && size[0] <= 96 && 1 <= size[1] && size[1] <= 96)) return;
        const std::array transform{position[0], position[1], position[4], position[5]};
        for (float value : transform) if (!(std::abs(value) <= 2)) return;
        if (std::abs(transform[0] * transform[3] - transform[1] * transform[2]) < 0.01f) return;
        native_minimap_live::publish_decoration(frame, {pane, outer, capture,
            {structure, size, {position[3], position[7]}, transform, float(alpha) / 255}});
        return;
    }
    if (!icon || (picture == "P_Player_00") != (*icon == Icon::player)) return;
    const auto rectangle = full_map ? native_full_map::bounds(pane, flags >> 24) :
        native_scene::minimap::picture_rectangle(position, size, flags >> 24);
    if (!rectangle) return;
    const auto type = solved_marker_type(*icon, pane, full_map != 0);
    if (!type) return;
    if (full_map) native_full_map::marker(frame, full_map, {pane, *icon, *rectangle, float(alpha) / 255, *type});
    else native_minimap_live::publish_marker(frame, {pane, outer, draw_info,
        {*icon, *rectangle, {1, 1, 1, float(alpha) / 255}, 1, *type}});
}
#endif

inline void solved(U pane, U draw_info) {
    const U frame = native_capture::frame();
    if (!observing(frame) || !pane || !draw_info) return;
    std::array<char, 25> name{};
    if (!read_metadata(name.data(), pane + 0xb0, name.size())) return;
#ifdef NX_COMPILED_NATIVE_LIVE_MINIMAP
    if (native_minimap_live::observing(frame)) {
        const std::string_view picture(name.data(), std::find(name.begin(), name.end(), '\0') - name.begin());
        native_full_map::observe(frame, pane, picture);
        if (native_scene::minimap::sea_pattern_pane(picture)) solved_sea_pattern(frame, pane, draw_info);
        else if (picture == "P_Player_00" || picture == "P_Icon_00" || picture == "P_IconFrame_00" ||
                 picture == "P_pict_00") solved_marker(frame, pane, draw_info, picture);
    }
#endif
    uint32_t role = 0;
    while (role < std::size(pane_names) &&
           std::strncmp(name.data(), pane_names[role], name.size()) != 0) ++role;
    if (role == std::size(pane_names)) return;
    const U parent = load<U>(pane, 0x18);
    U outer = pane;
    if (role < 2) {
        if (!named(parent, "N_InOut_00")) return;
        outer = load<U>(parent, 0x18);
    } else if (role > 2) {
        // Nested parts reach the unique L_MapMini_00, or a detached capture root.
        if (!named(parent, role == 3 ? "N_Scissor_00" : "N_Capture_00")) return;
        for (unsigned depth = 0; depth < 12 && outer && !named(outer, "L_MapMini_00"); ++depth)
            outer = load<U>(outer, 0x18);
        if (!named(outer, "L_MapMini_00")) outer = 0;
        else {
            outer = load<U>(outer, 0x18);
            if (!named(outer, "N_InOut_00")) return;
            outer = load<U>(outer, 0x18);
        }
    }
    const U root = load<U>(outer, 0x18);
    if (outer && (!named(outer, "N_InOut_01") || !named(root, "RootPane"))) return;
    Row row{109, role, frame, pane, outer, draw_info, pane_site, parent, root};
    if (!read_metadata(row.words.data(), pane + 0x70, 48) ||
        !read_metadata(row.words.data() + 12, pane + 0x50, 16)) return;
    std::memcpy(row.words.data() + 16, name.data(), name.size());
    record(row, 2);
}
}
