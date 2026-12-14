#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace native_bypass {

struct PassStamp {
    uint64_t sequence = 0;
    uint64_t source = 0;

    uint64_t recording_frame(uint64_t host_frame) const {
        return sequence && source ? source : host_frame;
    }
};

template<class Resources, std::size_t Capacity>
class RetainedSources {
    static_assert(Capacity > 0);

public:
    Resources* record(uint64_t source) {
        if (!source || (latest_ > source && latest_ - source >= Capacity)) return nullptr;
        auto& slot = slots_[source % Capacity];
        if (slot.source > source) return nullptr;
        if (source > latest_) latest_ = source;
        if (slot.source != source) {
            slot.source = source;
            slot.resources.clear();
        }
        return &slot.resources;
    }

    const Resources* find(uint64_t source) const {
        if (!source || (latest_ > source && latest_ - source >= Capacity)) return nullptr;
        const auto& slot = slots_[source % Capacity];
        return slot.source == source ? &slot.resources : nullptr;
    }

private:
    struct Slot {
        uint64_t source = 0;
        Resources resources;
    };
    std::array<Slot, Capacity> slots_;
    uint64_t latest_ = 0;
};

}  // namespace native_bypass
