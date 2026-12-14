#pragma once

#include "../room_shadow_camera.h"

#include <mutex>
#include <optional>

namespace native_scene {

struct RoomShadowDirection {
    std::array<float, 3> direction{};
    uint32_t index{};
    bool operator==(const RoomShadowDirection&) const = default;
};

// Game evaluation can run on a worker. Primary publication closes the exact frame,
// including incomplete observations and frames which prove to be outdoors.
class RoomShadowCapture {
public:
    void observe_light(uint64_t source_frame, const std::optional<RoomShadowDirection>& light) {
        std::lock_guard guard(lock_);
        if (!advance(source_frame) || current_.closed || current_.invalid) return;
        if (!light || (current_.light && current_.light != light)) {
            current_.invalid = true;
            return;
        }
        current_.light = light;
    }

    void observe_camera(uint64_t source_frame, const std::optional<std::array<float, 28>>& words) {
        std::lock_guard guard(lock_);
        if (!advance(source_frame) || current_.closed || current_.invalid) return;
        if (!words || !current_.light || (current_.camera && current_.camera != words)) {
            current_.invalid = true;
            return;
        }
        current_.camera = words;
    }

    std::optional<RoomShadowCamera> finish_primary(uint64_t source_frame) {
        std::lock_guard guard(lock_);
        if (!advance(source_frame) || current_.closed) return std::nullopt;
        current_.closed = true;
        if (current_.invalid || !current_.light || !current_.camera) return std::nullopt;
        RoomShadowCamera result{source_frame};
        std::copy_n(current_.camera->begin(), result.view.size(), result.view.begin());
        std::copy_n(current_.camera->begin() + result.view.size(), result.projection.size(), result.projection.begin());
        result.light_direction = current_.light->direction;
        result.light_index = current_.light->index;
        if (!valid_room_shadow_camera(result, source_frame)) return std::nullopt;
        return result;
    }

    void reset() {
        std::lock_guard guard(lock_);
        current_ = {};
    }

private:
    bool advance(uint64_t source_frame) {
        if (!source_frame || source_frame < current_.source_frame) return false;
        if (source_frame > current_.source_frame) {
            current_ = {};
            current_.source_frame = source_frame;
        }
        return true;
    }

    struct Frame {
        uint64_t source_frame{};
        std::optional<RoomShadowDirection> light;
        std::optional<std::array<float, 28>> camera;
        bool closed{}, invalid{};
    } current_;
    std::mutex lock_;
};

}  // namespace native_scene
