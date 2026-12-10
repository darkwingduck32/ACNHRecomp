#pragma once

#include <charconv>
#include <cstdint>
#include <cstdlib>
#include <string_view>

namespace native_capture::live {

inline constexpr uint64_t max_live_frame_id = (uint64_t{1} << 48) - 1;

struct FrameWindow {
    uint64_t first = 0, last = 0;
    bool contains(uint64_t frame_id) const noexcept { return first && first <= frame_id && frame_id <= last; }
};

inline uint64_t configured_frame_number(const char* name, uint64_t fallback) {
    const auto* value = std::getenv(name);
    if (!value) return fallback;
    const std::string_view text(value);
    uint64_t number = 0;
    const auto result = std::from_chars(text.data(), text.data() + text.size(), number);
    return result.ec == std::errc{} && result.ptr == text.data() + text.size() ? number : 0;
}

inline const FrameWindow& frame_window() {
    static const auto window = [] {
        const auto* dll = _wgetenv(L"NX_NATIVE_SCENE_LIVE_LIBRARY");
        const auto* channel = _wgetenv(L"NX_NATIVE_SCENE_CHANNEL");
        if ((!dll || !*dll) && (!channel || !*channel)) return FrameWindow{};
        const uint64_t start = configured_frame_number("NX_NATIVE_TERRAIN_FRAME", 1680);
        if (start < 2 || start > max_live_frame_id) return FrameWindow{};
        if (!std::getenv("NX_NATIVE_SCENE_LIVE_FRAMES"))
            return start < max_live_frame_id ? FrameWindow{start - 1, start + 1} : FrameWindow{};
        const uint64_t count = configured_frame_number("NX_NATIVE_SCENE_LIVE_FRAMES", 0);
        return count && count - 1 <= max_live_frame_id - start ? FrameWindow{start, start + count - 1} : FrameWindow{};
    }();
    return window;
}

}  // namespace native_capture::live
