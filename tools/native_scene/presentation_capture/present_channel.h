#pragma once

#include "live_channel.h"
#include "present_export.h"

namespace native_presentation {

inline const std::wstring& scene_channel_name() {
    static const std::wstring name = [] {
        const auto* requested = _wgetenv(L"NX_NATIVE_SCENE_CHANNEL");
        return requested ? std::wstring(requested) : std::wstring{};
    }();
    return name;
}

inline bool external_scene_requested() { return !scene_channel_name().empty(); }

inline int32_t publish_external_scene(const native_scene::TypedSceneFrame& frame, std::string_view digest) {
    static std::optional<native_scene::SceneChannelWriter> publisher;
    static const auto last = environment_frame_id("NX_NATIVE_SCENE_CHANNEL_LAST");
    static bool failed = false;
    if (failed || !native_scene::frame_stream::valid_digest(digest)) return NATIVE_SCENE_LIVE_INVALID_ARGUMENT;
    try {
        if (!publisher) publisher.emplace(scene_channel_name());
        const bool sent = publisher->publish(frame, digest);
        std::fprintf(stderr, "native scene channel frame %llu %s\n",
                     static_cast<unsigned long long>(frame.id), sent ? "sent" : "busy");
        if (frame.id == last) {
            publisher->finish();
            std::fprintf(stderr, "native scene channel complete %llu\n", static_cast<unsigned long long>(last));
        }
        export_scene_frame(frame, digest);
        return NATIVE_SCENE_LIVE_OK;
    } catch (const std::exception& error) {
        failed = true;
        std::fprintf(stderr, "native scene channel failed: %s\n", error.what());
        return NATIVE_SCENE_LIVE_INVALID_ARGUMENT;
    }
}

}  // namespace native_presentation
