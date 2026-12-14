#pragma once

#include "nvn.h"

#include <charconv>
#include <cstdlib>
#include <string_view>

namespace nx::nvn::wave_command_marker {

// A private opcode in the pinned byte-wide Cmd list format.
constexpr auto op = static_cast<Cmd::Op>(0xfd);
static_assert(Cmd::SetAlphaRef < op);
constexpr uint64_t marker_tag = 0x776176655f717561ull;
constexpr uint64_t height_site = 0x14ca198;
constexpr uint64_t normal_site = 0x14ca5ac;

inline uint64_t center() {
    static const auto frame = [] {
        const auto* enabled = std::getenv("NX_NATIVE_RIVER_WAVE_MARKER");
        const auto* native = std::getenv("NX_NATIVE_RIVER_WAVE_NATIVE");
        const auto* merge = std::getenv("NX_DRAW_MERGE");
        const auto* text = std::getenv("NX_NATIVE_TERRAIN_FRAME");
        if (!enabled || std::string_view(enabled) != "1" || !native ||
            (std::string_view(native) != "1" && std::string_view(native) != "stock") ||
            !merge || std::string_view(merge) != "0" || !text) return uint64_t{0};
        const std::string_view value(text);
        uint64_t parsed = 0;
        const auto end = value.data() + value.size();
        const auto result = std::from_chars(value.data(), end, parsed);
        return result.ec == std::errc{} && result.ptr == end && parsed >= 4 && parsed < UINT64_MAX ? parsed : 0;
    }();
    return frame;
}

inline bool known_site(uint64_t site) { return site == height_site || site == normal_site; }
inline bool tagged(const Cmd& command) { return command.a[3] == marker_tag && known_site(command.a[6]); }

inline Cmd encode(const CPU& cpu, uint64_t site, uint64_t frame, uint64_t epoch) {
    Cmd command{op};
    command.n = uint32_t(cpu.x[1]);
    command.mask = uint32_t(cpu.x[2]);
    command.i[0] = int32_t(cpu.x[3]);
    command.i[3] = 1;
    command.a[0] = cpu.x[4];
    command.a[3] = marker_tag;
    command.a[5] = epoch;
    command.a[6] = site;
    command.a[7] = cpu.x[0];
    command.a[8] = frame;
    return command;
}

inline Cmd stock_draw(const Cmd& marker) {
    Cmd draw = marker;
    draw.op = Cmd::DrawElements;
    return draw;
}

inline bool qualified(const Cmd& command, const CmdList& list, uint64_t frame, uint64_t mark) {
    return command.op == op && tagged(command) && center() && command.a[8] == center() && frame == center() + 1 &&
        command.a[7] && command.a[0] && command.a[5] && list.handle && list.epoch &&
        command.a[5] <= list.epoch && list.epoch <= mark && command.n == 5 && command.mask <= 2 &&
        command.i[0] == 4 && !command.i[1] && !command.i[2] && command.i[3] == 1;
}

inline bool first_issue(const Cmd& command, uint64_t frame) {
    struct ReplayPair { uint64_t frame = 0, buffer = 0; bool normal = false; };
    static thread_local ReplayPair pair;
    if (command.a[6] == height_site) {
        if (pair.frame == frame) return false;
        pair = {frame, command.a[7], false};
        return true;
    }
    if (pair.frame != frame || pair.buffer != command.a[7] || pair.normal) return false;
    pair.normal = true;
    return true;
}

inline void issue(const Cmd& command, bool native) {
    log("river-wave marker issue %llu %llu %llx %s", static_cast<unsigned long long>(command.a[8]),
        static_cast<unsigned long long>(g_frame.load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(command.a[6]), native ? "native" : "stock");
}

}  // namespace nx::nvn::wave_command_marker
