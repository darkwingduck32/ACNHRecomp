#pragma once

#include "headless_cut_guard.h"
#include "nvn.h"

namespace nx::nvn::terminal_record_marker {

inline constexpr auto op = static_cast<Cmd::Op>(0xfc);
static_assert(Cmd::SetAlphaRef < op);
inline constexpr uint64_t site = 0x384a400;
inline bool tagged(const Cmd& command) {
    return command.a[3] == terminal_headless_cut::recording_tag && command.a[6] == site;
}

inline Cmd encode(const CPU& cpu, uint64_t frame, uint64_t epoch) {
    Cmd marker{op};
    marker.n = uint32_t(cpu.x[1]);
    marker.mask = uint32_t(cpu.x[2]);
    marker.i[0] = int32_t(cpu.x[3]);
    marker.i[3] = 1;
    marker.a[0] = cpu.x[4];
    marker.a[3] = terminal_headless_cut::recording_tag;
    marker.a[5] = epoch;
    marker.a[6] = site;
    marker.a[7] = cpu.x[0];
    marker.a[8] = frame;
    return marker;
}

inline bool qualified(const Cmd& marker, const CmdList& list, uint64_t frame, uint64_t replay_mark) {
    if (marker.op != op || !tagged(marker) || !terminal_headless_cut::in_scope(frame) ||
        marker.a[8] != frame || !marker.a[5] || !marker.a[7] || !marker.a[0] || !list.handle ||
        marker.a[5] > list.epoch || list.epoch > replay_mark || marker.n != 4 || marker.mask > 2 ||
        marker.i[0] != 6 || marker.i[1] || marker.i[2] || marker.i[3] != 1)
        return false;
    static thread_local uint64_t latest = 0;
    if (latest == frame) return false;
    latest = frame;
    return true;
}

inline Cmd stock_draw(const Cmd& marker, bool admit) {
    Cmd draw = marker;
    draw.op = Cmd::DrawElements;
    if (!admit) draw.a[3] = 0;
    return draw;
}

}  // namespace nx::nvn::terminal_record_marker
