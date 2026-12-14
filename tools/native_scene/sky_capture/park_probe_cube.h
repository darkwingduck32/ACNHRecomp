#pragma once

#include "park_probe_atmosphere.h"

#include <vulkan/vulkan.h>

#include <array>
#include <functional>
#include <span>

namespace native_scene {

class ParkProbeCube {
public:
    using DrawScene = std::function<void(VkCommandBuffer)>;
    enum class BackgroundClear { transparent_black, opaque_black };

    static constexpr uint32_t face_size = 256;
    static constexpr VkFormat color_format = VK_FORMAT_R16G16B16A16_SFLOAT;
    static constexpr VkFormat depth_format = VK_FORMAT_D32_SFLOAT;

    ParkProbeCube(VkPhysicalDevice physical, VkDevice device);
    ParkProbeCube(VkPhysicalDevice physical, VkDevice device, const VkDescriptorImageInfo& sky_scatter,
                  std::span<const uint32_t> vertex, std::span<const uint32_t> fragment);
    ~ParkProbeCube();
    ParkProbeCube(const ParkProbeCube&) = delete;
    ParkProbeCube& operator=(const ParkProbeCube&) = delete;

    VkRenderPass render_pass() const noexcept { return pass_; }

    // Sample after all six layers have been rendered. Keep writes and reads
    // in order on the same graphics/compute queue.
    VkDescriptorImageInfo sampled_cube() const noexcept {
        return {sampler_, cube_view_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    }

    // The caller prepares SkyScatter, supplies a draw from
    // make_park_probe_atmosphere_face, and keeps the borrowed resources and
    // this cube alive until submitted work completes.
    void record_face(VkCommandBuffer command, uint32_t layer, const ParkProbeAtmosphereDraw& atmosphere,
                     const DrawScene& draw_scene = {}) const;
    // Clear the HDR face and draw explicitly supplied room proxy geometry.
    void record_face(VkCommandBuffer command, uint32_t layer, const DrawScene& draw_scene) const;
    void record_face(VkCommandBuffer command, uint32_t layer, const DrawScene& draw_scene, BackgroundClear background) const;

private:
    struct Image {
        VkImage handle{};
        VkDeviceMemory memory{};
        std::array<VkImageView, park_probe_face_count> faces{};
    };

    void create_image(VkPhysicalDevice physical, Image& image, VkFormat format, VkImageUsageFlags usage,
                      VkImageAspectFlags aspect, VkImageCreateFlags flags);
    void create_pass();
    void create_descriptors(VkPhysicalDevice physical, const VkDescriptorImageInfo& sky_scatter);
    void create_pipeline(std::span<const uint32_t> vertex, std::span<const uint32_t> fragment);
    void release() noexcept;

    VkDevice device_{};
    Image color_, depth_;
    VkImageView cube_view_{};
    VkSampler sampler_{};
    VkRenderPass pass_{};
    std::array<VkFramebuffer, park_probe_face_count> framebuffers_{};
    VkBuffer uniform_{};
    VkDeviceMemory uniform_memory_{};
    VkDeviceSize uniform_stride_{};
    VkDescriptorSetLayout descriptor_layout_{};
    VkDescriptorPool descriptor_pool_{};
    std::array<VkDescriptorSet, park_probe_face_count> descriptors_{};
    VkPipelineLayout pipeline_layout_{};
    VkPipeline pipeline_{};
};

}  // namespace native_scene
