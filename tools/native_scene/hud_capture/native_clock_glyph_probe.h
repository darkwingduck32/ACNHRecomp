#pragma once
#include "native_clock_capture.h"

namespace native_hud_capture {
inline void glyphs(U pane, U glyph_buffer, U base) {
    constexpr U site = 0x28984c;
    const U frame = native_capture::frame();
    auto& sink = native_capture::sink();
    if (!observing(frame) || !pane || !glyph_buffer) return;
    const U type = load<U>(pane) - base;
    if (type != 0x4a875b8) return;
    std::array<char, 25> name{};
    if (!read_metadata(name.data(), pane + 0xb0, name.size())) return;
    constexpr const char* text_names[]{
        "T_Hour_00", "T_Minute_00", "T_AmpmEnd_00",
        "T_MonthBefore_00", "T_DayAfter_00", "T_Week_00"
    };
    uint32_t role = 0;
    while (role < std::size(text_names) && !name_is(name, text_names[role])) ++role;
    if (role == std::size(text_names) || load<U>(pane, 0x148) != glyph_buffer) return;
    const auto count = load<uint32_t>(glyph_buffer, 0x9c);
    const auto records = load<U>(glyph_buffer, 0xa0);
    if (!count || count > 15 || !records) return;
    std::array<Row, 3> rows{};
    for (uint32_t i = 0; i < count; ++i) {
        auto& row = rows[i / 6];
        if (i % 6 == 0) row = Row{106, role + 5, frame, pane, glyph_buffer, i, site, count, base + type};
        if (!read_metadata(row.words.data() + (i % 6) * 4, records + i * 0x38, 16)) return;
    }
    for (uint32_t i = 0; i < (count + 5) / 6; ++i) {
        if (!read_metadata(rows[i].words.data() + 24, pane + 0xf8, 16)) return;
    }
    if (native_capture::frame() != frame || load<U>(pane, 0x148) != glyph_buffer ||
        load<uint32_t>(glyph_buffer, 0x9c) != count) return;
    for (uint32_t i = 0; i < (count + 5) / 6; ++i) forward_live(rows[i]);
    if (!sink.range(frame)) return;
    std::lock_guard guard(sink.lock);
    static std::array<unsigned, 3> calls{};
    auto& budget = calls[frame + 1 - sink.start];
    if (budget > 24) return;
    if (budget++ == 24) sink.add_locked({107, 0, frame, pane, glyph_buffer, 0, site});
    else for (uint32_t i = 0; i < (count + 5) / 6; ++i) sink.add_locked(rows[i]);
}
}
