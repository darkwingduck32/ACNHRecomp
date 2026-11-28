#pragma once
#include <nx/runtime.h>

namespace nx::nvn {
struct VisibleGuestEmitter {
    uint64_t base, expected_call = 0;
    bool enabled = false;
    explicit VisibleGuestEmitter(uint64_t base);
    bool bind(CPU& c, uint64_t target);
    bool call(CPU& c, uint64_t target);
};
}
