#pragma once

#include "present_channel.h"

#include <array>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <mutex>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

namespace native_presentation {

inline bool enabled() {
    static const bool value = [] {
        const auto* setting = std::getenv("NX_NATIVE_SCENE_PRESENT");
        return setting && std::string_view(setting) == "1" && !external_scene_requested();
    }();
    return value;
}

inline bool timings_enabled() {
    static const bool value = [] {
        const auto* setting = std::getenv("NX_NATIVE_SCENE_PRESENT_TIMINGS");
        return enabled() && setting && std::string_view(setting) == "1";
    }();
    return value;
}

inline uint64_t monotonic_ns() {
    const auto elapsed = std::chrono::steady_clock::now().time_since_epoch();
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count());
}

using Frame = native_scene::TypedSceneFrame;

class FrameHandoff {
public:
    int32_t publish(Frame frame, std::string_view catalog_digest = {}) {
        std::lock_guard lock(mutex_);
        if (external_scene_requested()) return publish_external_scene(frame, catalog_digest);
        auto& slot = frames_[frame.id % frames_.size()];
        if (slot)
            return slot->id == frame.id ? NATIVE_SCENE_LIVE_FRAME_ORDER : NATIVE_SCENE_LIVE_QUEUE_FULL;
        export_scene_frame(frame, catalog_digest);
        if (timings_enabled()) frame.published_ns = monotonic_ns();
        slot.emplace(std::move(frame));
        return NATIVE_SCENE_LIVE_OK;
    }

    std::optional<Frame> take(uint64_t id) {
        std::lock_guard lock(mutex_);
        auto& slot = frames_[id % frames_.size()];
        if (!slot || slot->id != id)
            return std::nullopt;
        return std::exchange(slot, std::nullopt);
    }

private:
    std::mutex mutex_;
    std::array<std::optional<Frame>, NATIVE_SCENE_LIVE_QUEUE_CAPACITY> frames_;
};

inline FrameHandoff frames;
inline std::atomic<uint64_t> prepared_frame{0};
inline std::atomic<uint64_t> prepared_source{0};
// The presenter and synchronous replay access these only while holding the GPU lock.
inline std::array<float, 16> prepared_projection{};
inline std::optional<NativeSceneLiveDrum> prepared_deformation;

inline bool prepare_before_replay() {
    static const bool value = [] {
        const auto* setting = std::getenv("NX_NATIVE_SCENE_PRESENT_EARLY");
        return enabled() && setting && std::string_view(setting) == "1";
    }();
    return value;
}

inline bool prepare_in_background() {
    static const bool value = [] {
        const auto* setting = std::getenv("NX_NATIVE_SCENE_PRESENT_BACKGROUND");
        return prepare_before_replay() && setting && std::string_view(setting) == "1";
    }();
    return value;
}

inline bool prewarm_enabled() {
    static const bool value = [] {
        const auto* setting = std::getenv("NX_NATIVE_SCENE_PRESENT_PREWARM");
        return prepare_before_replay() && setting && std::string_view(setting) == "1";
    }();
    return value;
}

}  // namespace native_presentation
