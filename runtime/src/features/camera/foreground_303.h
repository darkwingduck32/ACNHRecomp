#pragma once
#include <nx/cpu.h>
#include <algorithm>

namespace nx::camera303 {
inline constexpr int foreground_capacity = 1000;

// Each native pool entry copies the item's ID and field cell from the
// foreground record. The index can still point at a slot that has been reused.
inline bool owns_foreground_slot(uint64_t record, uint64_t pool, unsigned index) {
    const uint64_t slot = pool + 0x278 + 0x120 * index;
    return ld<uint32_t>(slot + 0xfc) != 4 &&
           ld<uint16_t>(slot) == ld<uint16_t>(record) &&
           ld<uint64_t>(slot + 0xb0) == ld<uint64_t>(record + 0x18);
}
inline int find_foreground_slot(uint64_t record, uint64_t pool) {
    const int used = std::min(ld<int>(pool + 0x46790), foreground_capacity);
    for (int i = 0; i < used; ++i)
        if (owns_foreground_slot(record, pool, i)) return i;
    return -1;
}
}
