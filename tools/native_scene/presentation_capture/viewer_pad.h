#pragma once

#include "exclusive_source.h"
#include "../viewer_input.h"

namespace native_scene::exclusive {

// Called under the HID script lock, before scripted stick overrides and synthesized stick buttons.
inline void sample_viewer_pad(nx::plat::PadState& pad, bool trace) {
    namespace input = viewer_input;
    using namespace nx::plat;
    static const bool enabled = from_launch() && setting("NX_NATIVE_SCENE_INPUT", "1");
    if (!enabled) return;
    static auto reader = []() -> std::optional<input::Reader> {
        const std::string_view name(std::getenv("NX_NATIVE_SCENE_CHANNEL"));
        try {
            return std::optional<input::Reader>(std::in_place, std::wstring(name.begin(), name.end()));
        } catch (const std::invalid_argument&) {
            nx::log("hid: invalid native viewer input channel name");
            return std::nullopt;
        }
    }();
    if (!reader) return;

    const uint32_t state = reader->sample();
    const int lx = input::axis(state, input::left_x), ly = input::axis(state, input::left_y);
    const int rx = input::axis(state, input::right_x), ry = input::axis(state, input::right_y);
    const auto held = state & input::buttons;
    pad.buttons |= held;
    if (lx || ly) {
        pad.lx = lx * kStickMax;
        pad.ly = ly * kStickMax;
    }
    if (rx || ry) {
        pad.rx = rx * kStickMax;
        pad.ry = ry * kStickMax;
    }

    static uint32_t previous = 0;
    if (trace && state != previous)
        nx::log("hid: native viewer buttons %x sticks %d %d %d %d at frame %llu", held, lx, ly, rx, ry,
                Word(nx::g_frame.load(std::memory_order_relaxed)));
    previous = state;
}

}  // namespace native_scene::exclusive
