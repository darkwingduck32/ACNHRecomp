#pragma once

#include "../home_room_probe_scene.h"

#include <optional>

namespace native_scene {

struct HomeRoomProbeWork {
    uint32_t face, slot;
    bool filtering() const { return face == home_room_probe_face_count; }
};

// Finish one immutable generation across six draws and one atlas dispatch.
// The previously completed slot remains available during a same-room refresh.
class HomeRoomProbeCycle {
public:
    std::optional<HomeRoomProbeWork> next(const HomeRoomProbeScene* scene, uint64_t source_frame,
                                          const auto& assets_ready) {
        const auto room = scene ? scene->room_identity : 0;
        if (room != room_identity_) {
            room_identity_ = room;
            active_revision_ = 0;
            active_slot_.reset();
            building_.reset();
        }
        if (!scene || last_source_ == source_frame) return {};
        if (!building_) {
            if (scene->revision <= active_revision_ || !valid_home_room_probe_scene(*scene) || !assets_ready(*scene))
                return {};
            building_ = *scene;
            next_face_ = 0;
        }
        last_source_ = source_frame;
        return HomeRoomProbeWork{next_face_, next_slot_};
    }

    const HomeRoomProbeScene& building() const { return *building_; }

    void recorded(HomeRoomProbeWork work) {
        if (!work.filtering()) {
            ++next_face_;
            return;
        }
        active_revision_ = building_->revision;
        active_eye_ = building_->eye;
        active_slot_ = work.slot;
        initialized_[work.slot] = true;
        next_slot_ = 1 - work.slot;
        building_.reset();
    }

    std::optional<uint32_t> active_slot() const { return active_slot_; }
    std::optional<uint32_t> active_slot_for(const std::array<float, 4>& eye) const {
        if (!active_slot_) return {};
        for (size_t i = 0; i < active_eye_.size(); ++i)
            if (!(std::abs(eye[i] - active_eye_[i]) < .01f)) return {};
        return active_slot_;
    }
    bool initialized(uint32_t slot) const { return initialized_[slot]; }

private:
    uint64_t room_identity_{}, active_revision_{};
    std::optional<uint64_t> last_source_;
    std::optional<HomeRoomProbeScene> building_;
    std::array<float, 3> active_eye_{};
    std::optional<uint32_t> active_slot_;
    std::array<bool, 2> initialized_{};
    uint32_t next_face_{}, next_slot_{};
};

}  // namespace native_scene
