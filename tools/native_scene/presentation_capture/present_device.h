#pragma once

#include "present_feed.h"
#include "present_render.h"

#include <windows.h>

namespace native_presentation {

class DeviceRenderer {
public:
    DeviceRenderer() = default;
    ~DeviceRenderer() { close(); }
    DeviceRenderer(const DeviceRenderer&) = delete;
    DeviceRenderer& operator=(const DeviceRenderer&) = delete;

    bool prepare(const NativeScenePresentDevice& context) { return session_ || open(context); }

    int32_t render_frame(const NativeScenePresentDevice& context, const Frame& frame, NativeScenePresentImage& image) {
        if (!prepare(context))
            return NATIVE_SCENE_LIVE_ERROR;
        const auto* deformation = frame.deformation ? &*frame.deformation : nullptr;
        if (!frame.palette_offsets.empty() && frame.palette_offsets.size() != frame.instances.size())
            return NATIVE_SCENE_LIVE_INVALID_ARGUMENT;
        if (!frame.foliage_v.empty() && frame.foliage_v.size() != frame.instances.size())
            return NATIVE_SCENE_LIVE_INVALID_ARGUMENT;
        const auto count = static_cast<uint32_t>(frame.instances.size());
        const NativeSceneLivePose pose{frame.palette_offsets.data(), frame.bone_palette.data(),
                                       static_cast<uint32_t>(frame.bone_palette.size())};
        if (!frame.foliage_v.empty()) {
            if (!render_layers_) return NATIVE_SCENE_LIVE_INVALID_ARGUMENT;
            const NativeSceneLiveFrameInput input{deformation, frame.palette_offsets.empty() ? nullptr : &pose,
                                                frame.grass ? &*frame.grass : nullptr};
            const NativeScenePresentLayers layers{frame.sprites.data(), static_cast<uint32_t>(frame.sprites.size()),
                                                frame.foliage_v.data()};
            return render_layers_(session_, frame.width, frame.height, frame.camera.data(), frame.instances.data(),
                                  count, &input, &layers, &image);
        }
        if (!frame.sprites.empty()) {
            if (!render_composite_) return NATIVE_SCENE_LIVE_INVALID_ARGUMENT;
            const NativeSceneLiveFrameInput input{deformation, frame.palette_offsets.empty() ? nullptr : &pose,
                                                frame.grass ? &*frame.grass : nullptr};
            return render_composite_(session_, frame.width, frame.height, frame.camera.data(), frame.instances.data(),
                                     count, &input, frame.sprites.data(), static_cast<uint32_t>(frame.sprites.size()), &image);
        }
        if (frame.grass) {
            if (!render_parameters_) return NATIVE_SCENE_LIVE_INVALID_ARGUMENT;
            const NativeSceneLiveFrameInput input{deformation, frame.palette_offsets.empty() ? nullptr : &pose, &*frame.grass};
            return render_parameters_(session_, frame.width, frame.height, frame.camera.data(), frame.instances.data(),
                                      count, &input, &image);
        }
        if (!frame.palette_offsets.empty()) {
            if (!render_pose_) return NATIVE_SCENE_LIVE_INVALID_ARGUMENT;
            return render_pose_(session_, frame.width, frame.height, frame.camera.data(), frame.instances.data(),
                                count, deformation, &pose, &image);
        }
        return render_(session_, frame.width, frame.height, frame.camera.data(), frame.instances.data(),
                       count, deformation, &image);
    }

    void close() noexcept {
        if (session_) close_(std::exchange(session_, nullptr));
        if (library_) FreeLibrary(std::exchange(library_, nullptr));
    }

private:
    bool open(const NativeScenePresentDevice& context) {
        const auto* dll = _wgetenv(L"NX_NATIVE_SCENE_LIVE_LIBRARY");
        const auto* assets = _wgetenv(L"NX_NATIVE_SCENE_LIVE_ASSETS");
        if (!dll || !*dll || !assets || !*assets) return false;
        library_ = LoadLibraryW(dll);
        if (!library_) return false;
        auto make = reinterpret_cast<decltype(&native_scene_present_open)>(
            GetProcAddress(library_, "native_scene_present_open"));
        render_ = reinterpret_cast<decltype(render_)>(GetProcAddress(library_, "native_scene_present_frame"));
        render_pose_ = reinterpret_cast<decltype(render_pose_)>(GetProcAddress(library_, "native_scene_present_pose"));
        render_parameters_ = reinterpret_cast<decltype(render_parameters_)>(
            GetProcAddress(library_, "native_scene_present_parameters"));
        render_composite_ = reinterpret_cast<decltype(render_composite_)>(
            GetProcAddress(library_, "native_scene_present_composite"));
        render_layers_ = reinterpret_cast<decltype(render_layers_)>(GetProcAddress(library_, "native_scene_present_layers"));
        close_ = reinterpret_cast<decltype(close_)>(GetProcAddress(library_, "native_scene_present_close"));
        if (render_ && close_) {
            uint32_t flags = 0;
            if (const auto* cull = std::getenv("NX_NATIVE_SCENE_PRESENT_CULL"); cull && std::string_view(cull) == "1")
                flags |= NATIVE_SCENE_PRESENT_FRUSTUM_CULL;
            if (const auto* ordered = std::getenv("NX_NATIVE_SCENE_PRESENT_QUEUE_ORDERED"); ordered && std::string_view(ordered) == "1")
                flags |= NATIVE_SCENE_PRESENT_QUEUE_ORDERED;
            if (flags) {
                auto make_options = reinterpret_cast<decltype(&native_scene_present_open_options)>(
                    GetProcAddress(library_, "native_scene_present_open_options"));
                if (make_options) session_ = make_options(assets, &context, flags);
            } else if (make) {
                session_ = make(assets, &context);
            }
        }
        if (!session_) close();
        return session_ != nullptr;
    }

    HMODULE library_{};
    NativeScenePresent* session_{};
    decltype(&native_scene_present_frame) render_{};
    decltype(&native_scene_present_pose) render_pose_{};
    decltype(&native_scene_present_parameters) render_parameters_{};
    decltype(&native_scene_present_composite) render_composite_{};
    decltype(&native_scene_present_layers) render_layers_{};
    decltype(&native_scene_present_close) close_{};
};

}  // namespace native_presentation
