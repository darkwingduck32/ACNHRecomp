#pragma once

#include "exclusive_source.h"

#include <array>
#include <cstring>

namespace native_scene::exclusive {

inline bool named_pane(uint64_t pane, const char* name) {
    if (!pane) return false;
    const auto label = nx::ld<std::array<char, 24>>(pane + 0xb0);
    return std::strncmp(label.data(), name, label.size()) == 0;
}

inline void observe_title(uint64_t pane, uint64_t base) {
    // Title.bflyt, after the base pane evaluator stores inherited opacity.
    if (!pane || !from_launch() ||
        nx::ld<uint64_t>(pane) != base + 0x4a85590 || !named_pane(pane, "N_TitleLogo_00") ||
        !nx::ld<uint8_t>(pane + 0x5a)) return;
    const auto transition = nx::ld<uint64_t>(pane + 0x18);
    if (!named_pane(transition, "N_InOut_00") ||
        !named_pane(nx::ld<uint64_t>(transition + 0x18), "RootPane")) return;
    const auto frame = nx::g_frame.load(std::memory_order_relaxed);
    auto previous = latest_title.load(std::memory_order_relaxed);
    while (previous < frame && !latest_title.compare_exchange_weak(previous, frame, std::memory_order_relaxed)) {}
}

}  // namespace native_scene::exclusive
