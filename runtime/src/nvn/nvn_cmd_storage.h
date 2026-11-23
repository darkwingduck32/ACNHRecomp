#pragma once
#include "nvn.h"

namespace nx::nvn {

// ACNH rebuilds large command buffers at the same guest address every frame.
// Keep one empty allocation per recording thread after the handle owns its snapshot.
class CommandStorage {
    uint64_t guest_ = 0;
    std::vector<Cmd> spare_;

public:
    void retain(uint64_t guest, std::vector<Cmd>& commands) {
        const size_t slots = commands.capacity();
        if (commands.empty() && slots >= 4096 && slots <= 131072 && slots > spare_.capacity()) {
            guest_ = guest;
            spare_.swap(commands);
        }
    }

    void restore(uint64_t guest, std::vector<Cmd>& commands) {
        if (guest == guest_ && !commands.capacity()) commands.swap(spare_);
    }
};

}  // namespace nx::nvn
