#pragma once

#include "room_probe_cliff_fringe.h"

#include <vulkan/vulkan.h>

namespace native_scene {

inline constexpr VkPipelineColorBlendAttachmentState room_probe_straight_alpha_blending{
    .blendEnable = VK_TRUE,
    .srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA,
    .dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
    .colorBlendOp = VK_BLEND_OP_ADD,
    .srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE,
    .dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO,
    .alphaBlendOp = VK_BLEND_OP_ADD,
    .colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT,
};

inline constexpr std::array room_probe_cliff_fringe_attributes{
    VkVertexInputAttributeDescription{0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(RoomProbeCliffFringeVertex, position)},
    VkVertexInputAttributeDescription{1, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(RoomProbeCliffFringeVertex, normal)},
    VkVertexInputAttributeDescription{2, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(RoomProbeCliffFringeVertex, uv)},
    VkVertexInputAttributeDescription{3, 0, VK_FORMAT_R32_SFLOAT, offsetof(RoomProbeCliffFringeVertex, opacity)},
};

} // namespace native_scene
