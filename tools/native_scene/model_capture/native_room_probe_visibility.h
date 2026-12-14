#pragma once

#include "../room_probe_visibility.h"
#include "room_probe_lighting_source.h"
#include "room_cube_camera_source.h"
#include "room_probe_resource_source.h"
#include "room_probe_window_source.h"

#include <mutex>

namespace native_scene {

struct EvaluatedProbeFace {
    RoomProbePoint eye{};
    RoomProbeFaceVolume face;
};

struct RoomProbeEvaluation {
    RoomProbeVolumeFrame volume;
    std::array<std::optional<RoomProbeSceneEnvironment>, room_probe_face_count> lighting;
    std::array<std::optional<uint32_t>, room_probe_face_count> resource_flags;
};

struct RoomProbeResourceEvidence {
    uint64_t first_source_frame{}, last_source_frame{};
    std::array<uint32_t, room_probe_face_count> flags;
};

inline std::optional<RoomProbeResourceEvidence> collected_room_probe_resources(const RoomProbeEvaluation& evaluation) {
    RoomProbeResourceEvidence result{evaluation.volume.first_source_frame, evaluation.volume.last_source_frame, {}};
    for (size_t face = 0; face < result.flags.size(); ++face) {
        if (!evaluation.resource_flags[face]) return {};
        result.flags[face] = *evaluation.resource_flags[face];
    }
    return result;
}

inline std::optional<std::array<RoomProbeSceneEnvironment, room_probe_face_count>>
bind_room_probe_resources(const RoomProbeEvaluation& evaluation, const RoomProbeResourceEvidence& resources) {
    if (evaluation.volume.first_source_frame != resources.first_source_frame ||
        evaluation.volume.last_source_frame != resources.last_source_frame) return {};
    constexpr uint32_t resource_flags = room_probe_neutral_pass | room_probe_black_ground;
    std::array<RoomProbeSceneEnvironment, room_probe_face_count> faces{};
    for (size_t i = 0; i < faces.size(); ++i) {
        const auto& lighting = evaluation.lighting[i];
        if (!lighting || (resources.flags[i] & ~resource_flags) != 0) return {};
        auto& face = faces[i];
        face = *lighting;
        face.flags = resources.flags[i];
        if (!valid_room_probe_scene_environment(face) || !valid_room_probe_opaque_pass(room_probe_opaque_pass(face))) return {};
    }
    return faces;
}

template<class Reader>
std::optional<RoomProbeSceneEnvironment> read_greenhouse_probe_lighting(uint64_t module, const Reader& read) {
    if (!module) return {};
    const auto scene = native_grass::outdoor_scene(module, read);
    const auto lighting = read_indoor_lighting(module, read);
    const auto surface = read_indoor_surface_environment(module, read);
    const auto fog = read_evaluated_dark_fog_strength(module, read);
    const auto controls = read_room_probe_lighting_controls(scene, read);
    if (!lighting || !surface || !fog || !controls) return {};
    // Evaluated values describe lighting. Pass-resource admission is independent.
    auto environment = room_probe_lighting(*lighting, *surface, *controls, *fog, 0);
    if (environment) {
        environment->proc_grass_wind = read_room_probe_proc_grass_wind(scene, read);
        if (const auto window = read_room_probe_window_lighting(scene, *fog, read))
            environment->window_lighting = window->controls();
    }
    return environment;
}

// The stock probe writer prepares a rigid 90-degree cube view. Its raster
// projection uses this original lens while its culling volume can use overrides.
inline std::optional<EvaluatedProbeFace> read_greenhouse_probe_face(
    const auto& read, uint64_t owner, uint32_t slot, uint64_t raster_camera) {
    uint64_t block{};
    const auto camera = read_room_cube_camera(read, owner, slot, raster_camera, &block);
    if (!camera) return {};
    EvaluatedProbeFace result{camera->eye()};
    result.face.clip_from_world = camera->clip_from_world();
    constexpr RoomProbePoint greenhouse_eye{236.f, 20.f, 244.8f};
    if (!std::ranges::equal(result.eye, greenhouse_eye, [](float a, float b) { return std::abs(a - b) < .05f; }))
        return {};

    const auto volume = block + 0x2a0;
    auto& culling = result.face.culling;
    uint32_t use_bounds{};
    if (!read(&culling.plane_count, volume + 0xe0, sizeof(culling.plane_count)) ||
        !read(&use_bounds, volume + 0xe4, sizeof(use_bounds)) || use_bounds > 1 ||
        culling.plane_count > culling.planes.size()) return {};
    for (uint32_t i = 0; i < culling.plane_count; ++i) {
        auto& plane = culling.planes[i];
        const auto row = volume + 0x20 + 0x20 * uint64_t{i};
        if (!read(plane.data(), row, sizeof(float) * 3) || !read(&plane[3], row + 0x10, sizeof(float)))
            return {};
    }
    if (use_bounds) {
        RoomProbePoint minimum{}, maximum{};
        if (!read(minimum.data(), volume, sizeof(minimum)) ||
            !read(maximum.data(), volume + 0x10, sizeof(maximum))) return {};
        RoomProbeBounds bounds;
        for (size_t axis = 0; axis < 3; ++axis) {
            bounds.center[axis] = (maximum[axis] + minimum[axis]) * .5f;
            bounds.extent[axis] = (maximum[axis] - minimum[axis]) * .5f;
        }
        culling.bounds = bounds;
    }
    return valid_probe_volume(culling) ? std::optional{result} : std::nullopt;
}

class RoomProbeVolumePublisher {
public:
    void collect(uint64_t source_frame, uint32_t face, const EvaluatedProbeFace& evaluated,
                 std::optional<RoomProbeSceneEnvironment> lighting = {}, std::optional<uint32_t> resource_flags = {}) {
        std::lock_guard guard(lock_);
        auto& volume = building_.volume;
        if (face == 0) {
            building_ = {};
            volume.first_source_frame = source_frame;
            volume.last_source_frame = source_frame;
            volume.eye = evaluated.eye;
            next_face_ = 0;
        }
        if (!volume.first_source_frame || face != next_face_ || face >= volume.faces.size() ||
            source_frame < volume.last_source_frame ||
            !std::ranges::equal(volume.eye, evaluated.eye, [](float a, float b) { return std::abs(a - b) < .01f; })) {
            building_ = {};
            return;
        }
        if (lighting) lighting->flags = 0;
        volume.last_source_frame = source_frame;
        volume.faces[face] = evaluated.face;
        volume.face_source_frames[face] = source_frame;
        building_.lighting[face] = lighting;
        building_.resource_flags[face] = resource_flags;
        if (++next_face_ == volume.faces.size()) complete_ = building_;
    }

    std::optional<RoomProbeVolumeFrame> latest(uint64_t source_frame, uint64_t earliest_room_frame) const {
        const auto evaluation = latest_evaluation(source_frame, earliest_room_frame);
        return evaluation ? std::optional{evaluation->volume} : std::nullopt;
    }

    std::optional<RoomProbeEvaluation> latest_evaluation(uint64_t source_frame, uint64_t earliest_room_frame) const {
        std::lock_guard guard(lock_);
        if (!complete_ || complete_->volume.first_source_frame < earliest_room_frame ||
            complete_->volume.last_source_frame > source_frame)
            return {};
        return complete_;
    }

private:
    mutable std::mutex lock_;
    RoomProbeEvaluation building_{};
    std::optional<RoomProbeEvaluation> complete_;
    uint32_t next_face_{};
};

inline RoomProbeVolumePublisher& room_probe_volume_publisher() {
    static RoomProbeVolumePublisher publisher;
    return publisher;
}

inline void observe_greenhouse_probe_face(
    const auto& read, uint64_t source_frame, uint64_t owner, uint32_t slot, uint32_t face, uint64_t raster_camera,
    uint64_t module = 0) {
    if (face >= 6) return;
    if (const auto inputs = read_greenhouse_probe_face(read, owner, slot, raster_camera))
        room_probe_volume_publisher().collect(source_frame, face, *inputs, read_greenhouse_probe_lighting(module, read),
                                             read_room_probe_resource_flags(module, owner, read));
}

}  // namespace native_scene
