#pragma once

#include "album_capture_channel.h"
#include "render_vulkan.h"

#include <future>
#include <memory>
#include <vector>

namespace native_scene {

class LiveAlbumCapture {
public:
    LiveAlbumCapture(std::wstring_view channel, VulkanDeviceContext device);
    ~LiveAlbumCapture();

    void record(VkCommandBuffer commands, VulkanSceneImage source, uint64_t frame);
    // The caller waits on the presentation transfer before collecting the pixels.
    void finish_transfer();

private:
    struct Readback;
    album_capture::Channel channel_;
    VulkanDeviceContext device_;
    std::unique_ptr<Readback> readback_;
    std::optional<album_capture::Request> request_;
    std::optional<album_capture::Request> pending_;
    std::vector<std::future<void>> writes_;
};

} // namespace native_scene
