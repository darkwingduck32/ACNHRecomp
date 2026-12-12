#pragma once

#include <atomic>
#include <cstdint>

namespace native_fence_snow {

inline std::atomic_bool visible{};

inline void observe(uint64_t climate) {
    // The stock fence material visibility compares the low byte with 2.
    visible.store((climate & 0xffu) == 2u, std::memory_order_relaxed);
}

}  // namespace native_fence_snow
