#pragma once

#include "exclusive_source.h"

namespace native_scene::exclusive {

inline bool managed_session() {
    static const bool enabled = account_only() && setting("NX_NATIVE_SCENE_MANAGED", "1");
    return enabled;
}

inline bool managed_exit_requested() {
    static const win32_channel::Handle stop([]() -> HANDLE {
        if (!managed_session()) return nullptr;
        const auto* channel = _wgetenv(L"NX_NATIVE_SCENE_CHANNEL");
        if (!channel) return nullptr;
        try {
            const auto name = win32_channel::prefix(channel);
            const win32_channel::Handle ready(OpenEventW(EVENT_MODIFY_STATE, FALSE, (name + L".ready").c_str()));
            const auto requested = OpenEventW(SYNCHRONIZE, FALSE, (name + L".stop").c_str());
            if (ready.get() && requested && SetEvent(ready.get())) {
                nx::log("native scene managed session attached");
                return requested;
            }
            if (requested) CloseHandle(requested);
            nx::log("native scene managed session events unavailable");
        } catch (const std::invalid_argument& error) {
            nx::log("native scene managed session: %s", error.what());
        }
        return nullptr;
    }());
    return stop.get() && WaitForSingleObject(stop.get(), 0) == WAIT_OBJECT_0;
}

}  // namespace native_scene::exclusive
