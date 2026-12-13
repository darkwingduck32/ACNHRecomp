#pragma once

#include "room_shadow_capture.h"

#include <nx/runtime.h>
#include <windows.h>

namespace native_scene::room_shadow_guest {

inline RoomShadowCapture& capture() {
    static RoomShadowCapture value;
    return value;
}

inline uint64_t frame() { return nx::g_frame.load(std::memory_order_relaxed); }

inline bool read(void* destination, uint64_t address, size_t size) {
    SIZE_T copied{};
    return address && ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address),
                                        destination, size, &copied) && copied == size;
}

// main+0x39af5e0: normalized direction passed to the original light setter.
inline void light(uint64_t direction, uint64_t selector) {
    const auto source = frame();
    if (!source) return;
    RoomShadowDirection sample;
    uint8_t index{};
    const bool copied = selector && read(&index, selector + 8, sizeof index) &&
                        read(sample.direction.data(), direction, sizeof sample.direction);
    if (source != frame()) return;
    sample.index = index;
    capture().observe_light(source, copied ? std::optional{sample} : std::nullopt);
}

// main+0x39cd0fc: final camera banks, selected by the active worker's return site.
inline void camera(uint64_t rig, uint64_t caller) {
    if (caller != 0x39ce504) return;
    const auto source = frame();
    if (!source) return;
    std::array<float, 28> sample{};
    const bool copied = rig && read(sample.data(), rig + 0x270, sizeof sample);
    if (source != frame()) return;
    capture().observe_camera(source, copied ? std::optional{sample} : std::nullopt);
}

inline std::optional<RoomShadowCamera> finish_primary(uint64_t source, const nx::CPU& cpu, uint64_t module) {
    if (source != frame() || cpu.x[30] != module + 0x386d430 || cpu.x[2] != 0)
        return std::nullopt;
    return capture().finish_primary(source);
}

}  // namespace native_scene::room_shadow_guest
