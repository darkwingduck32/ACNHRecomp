#pragma once

#include "../room_probe_scene.h"

namespace native_scene {

// Retain original inputs only inside the verified active room visit and material eye.
class GreenhouseProbeRetention {
public:
    const RoomProbeScene* current(uint64_t room, uint64_t source_frame,
                                  const std::array<float, 3>& receiver_eye) {
        if (scene_ && (scene_->room_identity != room || scene_->eye != receiver_eye ||
            source_frame < scene_->revision))
            scene_.reset();
        return scene_ ? &*scene_ : nullptr;
    }

    void remember(const RoomProbeScene& scene) {
        if (!scene_ || scene_->room_identity != scene.room_identity || scene_->revision < scene.revision)
            scene_ = scene;
    }

    void clear() { scene_.reset(); }

private:
    std::optional<RoomProbeScene> scene_;
};

}  // namespace native_scene
