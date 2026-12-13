#pragma once

#include "render.h"

#include <vulkan/vulkan.h>

namespace native_scene {

struct VulkanDeviceContext {
    VkPhysicalDevice physical;
    VkDevice device;
    VkQueue queue;
    std::uint32_t queue_family;
    bool bc_compression{};  // textureCompressionBC was enabled on this logical device.
    bool sampler_anisotropy{};  // samplerAnisotropy was enabled on this logical device.
};

struct VulkanSceneImage {
    VkImage image;
    VkExtent2D extent;
    VkFormat format;
    VkImageLayout layout;
};

}  // namespace native_scene
