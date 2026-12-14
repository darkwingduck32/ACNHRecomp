#pragma once

#include "../room_probe.h"
#include "park_probe_atmosphere.h"

#include <utility>

namespace native_scene {

struct RoomProbeWork {
    uint32_t face, slot;
    bool filtering() const { return face == park_probe_face_count; }
};

class RoomProbeCycle {
public:
    std::optional<RoomProbeWork> next(const std::optional<RoomProbeFrame>& frame, bool assets_ready, uint64_t source_frame) {
        if (!frame || (complete_ && complete_->room_identity != frame->room_identity)) {
            complete_.reset();
            active_slot_.reset();
        }
        if (!frame || !assets_ready) {
            building_.reset();
            return std::nullopt;
        }
        // Freeze the light bank while this view and caster set are being recorded.
        if (building_ && (building_->room_identity != frame->room_identity ||
            building_->eye != frame->eye || building_->placements != frame->placements))
            building_.reset();
        if (!building_) {
            if (frame == complete_) return std::nullopt;
            building_ = frame;
            next_face_ = 0;
        }
        if (last_source_ == source_frame) return std::nullopt;
        last_source_ = source_frame;
        return RoomProbeWork{next_face_, next_slot_};
    }

    void recorded(RoomProbeWork work) {
        if (!work.filtering()) {
            ++next_face_;
            return;
        }
        complete_ = std::move(building_);
        building_.reset();
        active_slot_ = work.slot;
        initialized_[work.slot] = true;
        next_slot_ = 1 - work.slot;
    }

    const RoomProbeFrame& building() const { return *building_; }
    std::optional<uint32_t> active_slot() const { return active_slot_; }
    bool initialized(uint32_t slot) const { return initialized_[slot]; }

private:
    std::optional<RoomProbeFrame> complete_, building_;
    std::optional<uint64_t> last_source_;
    std::optional<uint32_t> active_slot_;
    std::array<bool, 2> initialized_{};
    uint32_t next_face_{}, next_slot_{};
};

}  // namespace native_scene
