#pragma once

#include "room_probe_grass_xlu.h"

#include <vulkan/vulkan.h>

namespace native_scene {

inline constexpr std::array room_probe_grass_xlu_attributes{
    VkVertexInputAttributeDescription{0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(RoomProbeGrassXluVertex, position)},
    VkVertexInputAttributeDescription{1, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(RoomProbeGrassXluVertex, normal)},
    VkVertexInputAttributeDescription{2, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(RoomProbeGrassXluVertex, uv)},
    VkVertexInputAttributeDescription{3, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(RoomProbeGrassXluVertex, tint)},
};

} // namespace native_scene
