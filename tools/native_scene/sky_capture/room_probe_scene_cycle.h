#pragma once

#include "../room_probe_scene.h"

#include <stdexcept>
#include <utility>

namespace native_scene {

inline bool room_probe_matches_receiver_eye(const RoomProbeScene& scene, const std::array<float, 4>& eye_gain) {
    return scene.eye == std::array{eye_gain[0], eye_gain[1], eye_gain[2]};
}

struct RoomProbeSceneWork {
    uint64_t room_identity, revision;
    uint32_t face, slot;
    std::optional<uint32_t> prior_slot;

    bool filtering() const { return face == room_probe_face_count; }
    bool operator==(const RoomProbeSceneWork&) const = default;
};

inline bool room_probe_greenhouse_shell(const RoomProbeScene& scene) {
    constexpr std::string_view shell = "IdrMuseumInsect_0";
    const auto model = std::ranges::find_if(scene.models, [shell](const auto& candidate) {
        return RoomProbeSceneModel::name(candidate.archive) == shell && RoomProbeSceneModel::name(candidate.model) == shell;
    });
    if (model == scene.models.end()) return false;
    const auto index = static_cast<uint32_t>(model - scene.models.begin());
    return std::ranges::any_of(scene.faces, [&](const auto& face) {
        return std::ranges::any_of(face.ranges, [&](const auto& range) { return range.model == index && range.lod == 0; });
    });
}

inline bool supported_greenhouse_atlas_controls(const RoomProbeScene& scene) {
    return std::ranges::all_of(scene.faces, [](const RoomProbeSceneFace& face) {
        const auto& environment = face.environment;
        return environment.lighting.probe_controls[2] == 1.f && environment.horizon_probe_only == 1.f &&
            environment.depth_fog == 0.f && environment.distance_scatter == 0.f && environment.rim_strength == 0.f;
    });
}

// Capture one immutable scene revision until all six faces have been recorded.
// A newer revision in the same room may arrive during that build. It is safe
// to finish the captured one, because both the resources and source inputs are
// room-scoped. Leaving the room discards the incomplete cube immediately.
class RoomProbeSceneCycle {
public:
    std::optional<RoomProbeSceneWork> next(const RoomProbeScene* scene, bool assets_ready, uint64_t source_frame) {
        const auto room = scene ? scene->room_identity : 0;
        if (room != room_identity_ || (scene && scene->eye != room_eye_)) {
            room_identity_ = room;
            room_eye_ = scene ? scene->eye : std::array<float, 3>{};
            active_revision_ = 0;
            active_slot_.reset();
            active_complete_ = false;
            greenhouse_eye_.reset();
            building_.reset();
            work_.reset();
        }
        if (!room || last_source_ == source_frame) return {};
        const bool complete = room_probe_scene_complete(*scene);
        if (active_complete_ && !complete) return {};
        if (building_ && room_probe_scene_complete(*building_) != complete) {
            work_.reset();
            building_.reset();
        }
        if (!building_) {
            if (!assets_ready || scene->revision <= active_revision_ || !valid_room_probe_scene(*scene)) return {};
            building_ = *scene;
            next_face_ = 0;
        }
        last_source_ = source_frame;
        const auto prior = active_complete_ == complete ? active_slot_ : std::nullopt;
        work_ = RoomProbeSceneWork{room, building_->revision, next_face_, next_slot_, prior};
        return work_;
    }

    const RoomProbeScene* building() const { return building_ ? &*building_ : nullptr; }

    void recorded(const RoomProbeSceneWork& work) {
        if (!work_ || *work_ != work) throw std::logic_error("recorded a different room probe scene operation");
        work_.reset();
        if (!work.filtering()) {
            ++next_face_;
            return;
        }
        active_revision_ = work.revision;
        active_slot_ = work.slot;
        initialized_[work.slot] = true;
        next_slot_ = 1u - work.slot;
        active_complete_ = room_probe_scene_complete(*building_);
        if (active_complete_ && room_probe_greenhouse_shell(*building_) && supported_greenhouse_atlas_controls(*building_))
            greenhouse_eye_ = building_->eye;
        else greenhouse_eye_.reset();
        building_.reset();
    }

    std::optional<uint32_t> active_slot(uint64_t room_identity) const {
        return room_identity == room_identity_ ? active_slot_ : std::nullopt;
    }

    // The consumer can retain a previous same-room generation while a new cube is being rendered.
    // The atlas and direct Common probe must still describe the same original static eye.
    std::optional<uint32_t> active_greenhouse_atlas(const RoomProbeScene& scene,
                                                    const std::array<float, 4>& eye_gain) const {
        if (scene.room_identity != room_identity_ || scene.revision < active_revision_ || !greenhouse_eye_ ||
            scene.eye != *greenhouse_eye_ || !room_probe_matches_receiver_eye(scene, eye_gain) ||
            !room_probe_greenhouse_shell(scene) ||
            !room_probe_scene_complete(scene) || !supported_greenhouse_atlas_controls(scene)) return {};
        return active_slot_;
    }

    bool initialized(uint32_t slot) const { return initialized_[slot]; }

private:
    std::optional<RoomProbeScene> building_;
    std::optional<RoomProbeSceneWork> work_;
    std::optional<uint64_t> last_source_;
    std::optional<std::array<float, 3>> greenhouse_eye_;
    bool active_complete_{};
    std::optional<uint32_t> active_slot_;
    std::array<bool, 2> initialized_{};
    uint64_t room_identity_{}, active_revision_{};
    std::array<float, 3> room_eye_{};
    uint32_t next_face_{}, next_slot_{};
};

} // namespace native_scene
