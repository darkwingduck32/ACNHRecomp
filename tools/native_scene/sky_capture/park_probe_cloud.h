#pragma once

#include "park_clouds.h"
#include "park_probe_atmosphere.h"

#include <vulkan/vulkan.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <span>

namespace native_scene {

struct alignas(16) ParkProbeCloudDraw {
    std::array<float, 16> camera;
    std::array<ParkCloudState::Row, 3> model;
    ParkCloudState::Row eye;
    std::array<ParkCloudState::Row, 6> uv;
    std::array<ParkCloudState::Row, 7> material;
    ParkCloudState::Row sun_shift, edge_tint, edge_direction, edge_controls;
    ParkCloudState::Row light, light_direction, scatter_color, scatter_exposure;
};
static_assert(sizeof(ParkProbeCloudDraw) == 29 * 16 &&
              offsetof(ParkProbeCloudDraw, eye) == 7 * 16 &&
              offsetof(ParkProbeCloudDraw, material) == 14 * 16 &&
              offsetof(ParkProbeCloudDraw, scatter_exposure) == 28 * 16);

inline ParkProbeCloudDraw make_park_probe_cloud_draw(const ParkProbeAtmosphereFace& face, const ParkCloudState& cloud) {
    std::array<float, 16> clip{};
    for (size_t i = 0; i < face.clip_from_world.size(); ++i)
        std::ranges::copy(face.clip_from_world[i], clip.begin() + i * face.clip_from_world[i].size());
    const auto& [x, y, z, sky_gain] = face.draw.eye_gain;
    // The probe variant translates the authored geometry to the cube eye.
    const std::array<ParkCloudState::Row, 3> model{{{1.f, 0.f, 0.f, x}, {0.f, 1.f, 0.f, y}, {0.f, 0.f, 1.f, z}}};
    const auto& sky = face.draw.sky;
    return {clip, model, {x, y, z, 1.f}, cloud.uv, cloud.material, sky.scatter.sun_direction,
            cloud.edge_tint, cloud.edge_direction, cloud.edge_controls, sky.light, sky.light_direction,
            sky.lobes, sky.exposure};
}

struct ParkProbeCloudSource {
    VkDescriptorSet textures;  // Bindings 1–4 of the existing CloudVR set.
    VkBuffer vertices;
    VkBuffer indices;
    uint32_t index_count;
};

class ParkProbeCloud {
public:
    using Sources = std::array<ParkProbeCloudSource, park_cloud_names.size()>;

    // The renderer owns the loaded CloudVR textures, geometry and render pass.
    // Keep those resources and this draw alive until submitted work retires.
    ParkProbeCloud(VkPhysicalDevice physical, VkDevice device, VkRenderPass pass, const Sources& sources,
                   std::span<const uint32_t> vertex, std::span<const uint32_t> fragment);
    ~ParkProbeCloud();
    ParkProbeCloud(const ParkProbeCloud&) = delete;
    ParkProbeCloud& operator=(const ParkProbeCloud&) = delete;
    // Copy the changed weather sampler once prior draws have retired.
    void update_seed(const std::array<VkDescriptorSet, park_cloud_names.size()>& sets) const;

    // Record the upload before starting the cube's render pass. The caller
    // checks the evaluated cloud fingerprints against the borrowed assets.
    void prepare_face(VkCommandBuffer command, uint32_t layer, const ParkProbeAtmosphereFace& face,
                      const ParkCloudState& cloud) const;

    // Draw after opaque proxy depth inside the same cube face pass.
    void draw_face(VkCommandBuffer command, uint32_t layer, ParkCloudModel model) const;

private:
    void create_descriptors(VkPhysicalDevice physical);
    void create_pipeline(VkRenderPass pass, std::span<const uint32_t> vertex, std::span<const uint32_t> fragment);
    void release() noexcept;

    VkDevice device_{};
    Sources sources_{};
    VkBuffer uniform_{};
    VkDeviceMemory uniform_memory_{};
    uint32_t uniform_stride_{};
    VkDescriptorSetLayout descriptor_layout_{};
    VkDescriptorPool descriptor_pool_{};
    std::array<VkDescriptorSet, park_cloud_names.size()> descriptors_{};
    VkPipelineLayout layout_{};
    VkPipeline pipeline_{};
};

}  // namespace native_scene
