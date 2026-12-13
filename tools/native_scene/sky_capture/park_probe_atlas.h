#pragma once

#include <vulkan/vulkan.h>

#include <array>
#include <cstdint>
#include <span>

namespace native_scene {

inline constexpr uint32_t park_probe_atlas_width = 512;
inline constexpr uint32_t park_probe_atlas_height = 256;
inline constexpr uint32_t park_probe_atlas_levels = 6;
inline constexpr VkFormat park_probe_radiance_format = VK_FORMAT_R16G16B16A16_SFLOAT;

struct ParkProbeLobe {
    std::array<float, 3> light_travel;
    float roughness;
    std::array<float, 3> color;
};

// Build the spherical reflection lookup from one complete cube. The cube view
// and sampler outlive this object. Submit draws and dispatches in queue order,
// and finish using the atlas images before destroying the builder.
class ParkProbeAtlas {
public:
    ParkProbeAtlas(VkDevice device, VkPhysicalDevice physical, const VkDescriptorImageInfo& cube,
                   VkSamplerAddressMode vertical_address = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE);
    ~ParkProbeAtlas();
    ParkProbeAtlas(const ParkProbeAtlas&) = delete;
    ParkProbeAtlas& operator=(const ParkProbeAtlas&) = delete;

    // The selected slot is overwritten while the other slot remains available
    // for material draws. Use shader_stages from the queue that consumes it.
    // reused is true only if the slot already ended in the sampled layout.
    void record(VkCommandBuffer commands, uint32_t slot, bool reused, VkPipelineStageFlags shader_stages,
                std::span<const ParkProbeLobe> base = {}, std::span<const ParkProbeLobe> diffuse = {}) const;
    VkDescriptorImageInfo sampled(uint32_t slot) const;
    VkImage image(uint32_t slot) const;

private:
    struct Slot {
        VkImage image{};
        VkDeviceMemory memory{};
        VkImageView view{};
        std::array<VkImageView, park_probe_atlas_levels> mip_views{};
        std::array<VkDescriptorSet, park_probe_atlas_levels> sets{};
    };

    void create_slots(VkSamplerAddressMode vertical_address);
    void create_descriptors(const VkDescriptorImageInfo& cube);
    VkPipeline create_pipeline(std::span<const uint32_t> shader, const VkSpecializationInfo* constants) const;
    uint32_t device_memory_type(uint32_t eligible) const;
    void destroy();

    VkDevice device_;
    VkPhysicalDeviceMemoryProperties memory_{};
    VkBuffer scratch_{};
    VkDeviceMemory scratch_memory_{};
    VkSampler sampler_{};
    VkDescriptorSetLayout descriptor_layout_{};
    VkDescriptorPool descriptor_pool_{};
    VkDescriptorSet cube_set_{};
    VkPipelineLayout pipeline_layout_{};
    VkPipeline project_{};
    std::array<VkPipeline, 3> filters_{};
    std::array<Slot, 2> slots_{};
};

}  // namespace native_scene
