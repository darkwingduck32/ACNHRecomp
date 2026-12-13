#pragma once

#include "room_probe_illuminance_source.h"

#include <nx/runtime.h>
#include <windows.h>

namespace native_scene {

// main+0x15225b4. The original producer has selected a pending generation and
// resolved its probe manager. No per-generation command setup has happened yet.
inline void observe_room_probe_illuminance(uint64_t base, uint64_t owner, uint64_t manager) {
    const auto frame = nx::g_frame.load(std::memory_order_relaxed);
    const auto read = [](void* value, uint64_t address, size_t size) {
        SIZE_T copied{};
        return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address),
                                 value, size, &copied) && copied == size;
    };
    auto generation = read_room_probe_illuminance_generation(read, frame, base, owner, manager);
    if (generation && frame == nx::g_frame.load(std::memory_order_relaxed))
        room_probe_illuminance_latch().observe(std::move(*generation));
}

}  // namespace native_scene
