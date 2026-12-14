#pragma once

#include <nx/runtime.h>

#include <charconv>
#include <cstdlib>
#include <string_view>

namespace native_water_record {

inline uint64_t center() {
    static const uint64_t selected = [] {
        const auto* mode = std::getenv("NX_NATIVE_RIVER_WAVE_ORIGIN");
        const auto* frame = std::getenv("NX_NATIVE_TERRAIN_FRAME");
        if (!mode || std::string_view(mode) != "1" || !frame) return uint64_t{0};
        const std::string_view text(frame);
        uint64_t result{};
        const auto end = text.data() + text.size();
        const auto parsed = std::from_chars(text.data(), end, result);
        return parsed.ec == std::errc{} && parsed.ptr == end && result >= 4 ? result : uint64_t{0};
    }();
    return selected;
}

inline void observe(const nx::CPU& cpu, nx::nvn::Cmd& draw) {
    const auto target = center();
    if (!target || draw.n != 5 || draw.i[0] != 4 || draw.i[1] || draw.i[2] || draw.i[3] != 1) return;
    const auto frame = nx::g_frame.load(std::memory_order_relaxed);
    if (frame <= target - 4 || frame > target + 1) return;
    const auto* module = nx::module_at(cpu.x[30]);
    if (!module || module->base != nx::kModuleBase) return;
    draw.a[6] = cpu.x[30] - module->base;
    draw.a[7] = cpu.x[0];
    draw.a[8] = frame;
}

}  // namespace native_water_record
