#pragma once

#include "../home_room_probe_scene.h"
#include "../sky_capture/room_probe_illuminance_source.h"
#include "room_cube_camera_source.h"

#include <mutex>
#include <optional>
#include <utility>

namespace native_scene {

struct EvaluatedHomeProbeLayout {
    uint64_t floor_owner{};
    std::array<uint16_t, 2> room_size{};
    std::vector<HomeRoomProbeAssetRef> assets;
    std::vector<HomeRoomProbePlacement> placements;
    std::vector<HomeRoomProbeMatrix> bone_palette;

    bool same_shell(const EvaluatedHomeProbeLayout& other) const {
        if (room_size != other.room_size || placements.size() != other.placements.size()) return false;
        for (size_t i = 0; i < placements.size(); ++i) {
            const auto& left = placements[i];
            const auto& right = other.placements[i];
            if (left.asset >= assets.size() || right.asset >= other.assets.size() || left.world_from_model != right.world_from_model)
                return false;
            const auto& left_asset = assets[left.asset];
            const auto& right_asset = other.assets[right.asset];
            // Slot selections and blend weights can change during a weather transition.
            if (home_room_probe_name(left_asset.model) == room_environment::archive && left_asset.model == right_asset.model)
                continue;
            if (left_asset != right_asset || left.base_uv != right.base_uv || left.ao_uv != right.ao_uv ||
                left.uv_translation != right.uv_translation || left.palette_offset != right.palette_offset) return false;
        }
        return true;
    }
};

class HomeRoomProbePublisher {
public:
    void face(uint64_t source, uint64_t owner, uint32_t ordinal, const RoomCubeCamera& camera) {
        if (!source || !owner || ordinal >= home_room_probe_face_count) return;
        const auto eye = camera.eye();
        std::lock_guard guard(mutex_);
        if (source <= camera_source_) return;
        camera_source_ = source;
        if (ordinal == 0) building_ = {.owner = owner, .eye = eye};
        if (!building_.owner || building_.owner != owner || building_.count != ordinal ||
            (ordinal && building_.frames[ordinal - 1] + 1 != source) || !same_eye(building_.eye, eye)) {
            building_ = {};
            return;
        }
        building_.frames[ordinal] = source;
        building_.banks[ordinal] = camera.clip_from_world();
        if (++building_.count == home_room_probe_face_count) complete_ = building_;
    }

    std::optional<HomeRoomProbeScene> publish(uint64_t source, std::optional<EvaluatedHomeProbeLayout> layout,
                                            const std::optional<IndoorLighting>& lighting,
                                            const std::optional<IndoorSurfaceEnvironment>& environment,
                                            const RoomProbeIlluminanceLatch& illuminance) {
        std::lock_guard guard(mutex_);
        if (!source || source < layout_source_) return {};
        if (!layout || !lighting || !environment) {
            reset_room(source);
            return {};
        }
        const std::array eye{environment->probe_eye_gain[0], environment->probe_eye_gain[1],
                             environment->probe_eye_gain[2]};
        // A brief unavailable primary camera can skip publication while the same
        // room and probe stay evaluated. Keep the previous generation across that gap.
        constexpr uint64_t max_source_step = 3;
        const auto source_step = source - layout_source_;
        const bool shell_matches = layout_ && layout_->same_shell(*layout);
        if (!layout_ || layout_->floor_owner != layout->floor_owner || !same_eye(room_eye_, eye) ||
            source_step > max_source_step || (source_step > 1 && !shell_matches)) {
            reset_room(source);
            room_identity_ = source;
            room_eye_ = eye;
        }
        if (!layout_ || !shell_matches) {
            layout_first_ = source;
            ready_.reset();
        }
        layout_ = std::move(layout);
        layout_source_ = source;
        if (!complete_ || !same_eye(complete_->eye, room_eye_) || complete_->frames.front() < layout_first_ ||
            (ready_ && ready_->revision > complete_->frames.back())) return ready_;
        const auto generation = illuminance.for_faces(source, room_identity_, complete_->frames);
        if (!generation) return ready_;
        HomeRoomProbeScene scene{room_identity_, generation->source_frame, complete_->eye, layout_->room_size,
                                 complete_->banks, *lighting, *environment, generation->lobes,
                                 layout_->assets, layout_->placements, layout_->bone_palette};
        if (valid_home_room_probe_scene(scene)) ready_ = std::move(scene);
        return ready_;
    }

    static bool same_eye(const std::array<float, 3>& left, const std::array<float, 3>& right) {
        return std::ranges::equal(left, right, [](float a, float b) { return std::abs(a - b) <= .01f; });
    }

private:
    struct CameraCycle {
        uint64_t owner{};
        std::array<float, 3> eye{};
        uint32_t count{};
        std::array<uint64_t, home_room_probe_face_count> frames{};
        std::array<HomeRoomProbeClip, home_room_probe_face_count> banks{};
    };

    void reset_room(uint64_t source) {
        layout_source_ = source;
        room_identity_ = 0;
        layout_.reset();
        ready_.reset();
    }

    std::mutex mutex_;
    CameraCycle building_{};
    std::optional<CameraCycle> complete_;
    std::optional<EvaluatedHomeProbeLayout> layout_;
    std::optional<HomeRoomProbeScene> ready_;
    uint64_t room_identity_{}, layout_source_{}, layout_first_{}, camera_source_{};
    std::array<float, 3> room_eye_{};
};

inline HomeRoomProbePublisher& home_room_probe_publisher() {
    static HomeRoomProbePublisher publisher;
    return publisher;
}

template<class Reader>
void observe_home_room_probe_camera(const Reader& read, uint64_t source, uint64_t owner, uint32_t slot,
                                    uint32_t face, uint64_t raster_camera, uint64_t module) {
    if (face >= home_room_probe_face_count) return;
    const auto camera = read_room_cube_camera(read, owner, slot, raster_camera);
    const auto environment = read_indoor_surface_environment(module, read);
    if (!camera || !environment) return;
    const std::array eye{environment->probe_eye_gain[0], environment->probe_eye_gain[1], environment->probe_eye_gain[2]};
    if (HomeRoomProbePublisher::same_eye(eye, camera->eye()))
        home_room_probe_publisher().face(source, owner, face, *camera);
}

}  // namespace native_scene
