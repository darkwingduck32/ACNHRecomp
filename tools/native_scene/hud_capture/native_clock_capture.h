#pragma once
#include "native_capture.h"
#ifdef NX_COMPILED_NATIVE_LIVE_CLOCK
#include "native_clock_live.h"
#endif

namespace native_hud_capture {
using native_capture::U;
using native_capture::read_metadata;
using native_capture::Row;
inline constexpr U date_site = 0x2fc9c28;
inline constexpr U visibility_site = 0x2e0d5d0;
inline constexpr U clock_type = 0x49fda90;

inline bool observing(U frame) {
#ifdef NX_COMPILED_NATIVE_LIVE_CLOCK
    if (native_hud_live::observing(frame)) return true;
#endif
    return native_capture::sink().range(frame);
}

inline void forward_live(const Row& row) {
#ifdef NX_COMPILED_NATIVE_LIVE_CLOCK
    native_hud_live::publish(row);
#endif
}

template<class T>
inline T load(U pointer, U offset = 0) {
    T result{};
    return pointer && read_metadata(&result, pointer + offset, sizeof(result)) ? result : T{};
}

inline void observe(U clock, U owner, U base, U site) {
    const U frame = native_capture::frame();
    auto& sink = native_capture::sink();
    if (!observing(frame) || !clock || load<U>(clock) != base + clock_type) return;
    const auto layout = load<U>(clock, 0x210);
    if (!layout) return;
    Row row{site == date_site ? 100u : 101u, 0, frame, clock, layout, owner, site,
            load<uint32_t>(clock, 0xa8), load<uint32_t>(clock, 0x1b0)};
    uint8_t shown = 0;
    if (!read_metadata(&shown, clock + 0x2750, 1) || shown > 1 ||
        !read_metadata(row.words.data(), clock + 0x218, 8)) return;
    row.words[2] = shown;
    if (native_capture::frame() != frame || load<U>(clock, 0x210) != layout ||
        load<U>(clock) != base + clock_type || (owner && load<U>(owner, 0x238) != clock)) return;

    forward_live(row);
    if (!sink.range(frame)) return;
    std::lock_guard guard(sink.lock);
    static std::array<std::array<uint32_t, 3>, 2> counts{};
    auto& count = counts[row.type == 101][frame + 1 - sink.start];
    if (count > 16) return;
    if (count++ == 16) sink.add_locked({102, 0, frame, clock, layout, owner, site});
    else sink.add_locked(row);
}

inline void date(U clock, U base) { observe(clock, 0, base, date_site); }
inline void visibility(U owner, U base) { observe(load<U>(owner, 0x238), owner, base, visibility_site); }

inline bool name_is(const std::array<char, 25>& field, const char* name) {
    const size_t length = std::strlen(name);
    return length < field.size() && field[length] == '\0' &&
           std::memcmp(field.data(), name, length) == 0;
}

inline void solved_pane(U pane, U draw_info, U base, U text_matrix = 0) {
    const U site = text_matrix ? 0x289788 : 0x27d6e8;
    constexpr const char* names[]{
        "L_Clock_00", "P_CaptureMain_00", "P_CaptureShadow_00", "N_Time_00",
        "N_Date_00", "T_Hour_00", "T_Minute_00", "T_AmpmEnd_00",
        "T_MonthBefore_00", "T_DayAfter_00", "T_Week_00",
        "N_WeekBase_00_USenEUen", "P_WeekEnd_00", "W_WeekBase_00_USenEUen",
        "W_Line_00", "N_Pos_00", "P_Colon_00", "P_Colon_01", "N_SpaceWeekEnd_00"
    };
    const U frame = native_capture::frame();
    auto& sink = native_capture::sink();
    if (!observing(frame)) return;
    std::array<char, 25> name{};
    if (!read_metadata(name.data(), pane + 0xb0, name.size())) return;
    uint32_t role = 0;
    while (role < std::size(names) && !name_is(name, names[role])) ++role;
    if (role == std::size(names)) return;
    if (text_matrix && (role < 5 || role > 10)) return;
    U part = pane;
    for (unsigned depth = 0; part && depth < 16; ++depth) {
        const U type = load<U>(part) - base;
        if (type == 0x4a75fc8 || type == 0x4a88bd8 || type == 0x4a8f128) {
            std::array<char, 25> part_name{};
            if (read_metadata(part_name.data(), part + 0xb0, part_name.size()) &&
                name_is(part_name, names[0])) break;
        }
        part = load<U>(part, 0x18);
        if (depth == 15) return;
    }
    if (!part) return;
    Row row{text_matrix ? 105u : 103u, role, frame, pane, part, draw_info, site,
            load<U>(pane, 0x18), load<U>(pane)};
    if (!read_metadata(row.words.data(), text_matrix ? text_matrix : pane + 0x70, 48) ||
        !read_metadata(row.words.data() + 12, pane + 0x50, 8) ||
        !read_metadata(row.words.data() + 14, pane + 0x58, 8) ||
        native_capture::frame() != frame) return;
    std::memcpy(row.words.data() + 16, name.data(), name.size());
    if (text_matrix) {
        const auto size = load<uint16_t>(pane, 0x112);
        const auto text = load<U>(pane, 0xd8);
        if (!text || !size || size > 15 ||
            !read_metadata(row.words.data() + 23, text, 2 * size)) return;
        row.words[31] = size;
    }
    forward_live(row);
    if (!sink.range(frame)) return;
    std::lock_guard guard(sink.lock);
    static std::array<unsigned, 3> counts{};
    auto& count = counts[frame + 1 - sink.start];
    if (count > 96) return;
    if (count++ == 96) sink.add_locked({104, 0, frame, pane, part, draw_info, site});
    else sink.add_locked(row);
}
}
