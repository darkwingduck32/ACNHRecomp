#pragma once

#include "probe_terrain_asset.h"

#include <vulkan/vulkan.h>

#include <array>
#include <memory>
#include <optional>
#include <span>

namespace native_scene {

using ParkProbeTerrainRow = std::array<float, 4>;

struct alignas(16) ParkProbeTerrainMaterialDraw {
    std::array<ParkProbeTerrainRow, 32> vertex;
    std::array<ParkProbeTerrainRow, 208> fragment;
};
static_assert(sizeof(ParkProbeTerrainMaterialDraw) == 3840);

// Cliff then grass in memory, with grass drawn first inside the cube pass.
using ParkProbeTerrainDraw = std::array<ParkProbeTerrainMaterialDraw, 2>;

class ParkProbeTerrain {
public:
    // Records immutable texture uploads outside a render pass. The caller submits
    // this and subsequent draws on the same queue, and keeps the borrowed device,
    // render pass and atlas views alive for all submitted work.
    ParkProbeTerrain(VkPhysicalDevice physical, VkDevice device, VkRenderPass cube_pass,
                     VkCommandBuffer upload, const ProbeTerrainAsset& asset,
                     const std::array<VkDescriptorImageInfo, 2>& prior_atlases,
                     std::span<const uint32_t> vertex, std::span<const uint32_t> fragment,
                     bool sampler_anisotropy);
    ~ParkProbeTerrain();
    ParkProbeTerrain(const ParkProbeTerrain&) = delete;
    ParkProbeTerrain& operator=(const ParkProbeTerrain&) = delete;

    // Optional after the submission containing the constructor's uploads completes.
    void release_uploads() noexcept;

    void record_updates(VkCommandBuffer commands, uint32_t layer, const ParkProbeTerrainDraw& draw) const;
    void record_draw(VkCommandBuffer commands, uint32_t layer, std::optional<uint32_t> prior_slot) const;

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace native_scene
