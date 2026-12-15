#include "park_probe_atlas.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>

namespace native_scene {
namespace {

#include "park_probe_project_spv.h"
#include "park_probe_filter_spv.h"

constexpr VkDeviceSize scratch_size = VkDeviceSize(park_probe_atlas_width) * park_probe_atlas_height * 8;

struct AtlasDraw {
    std::array<uint32_t, 4> output_state;
    std::array<std::array<float, 4>, max_park_probe_lobes> direction_roughness, light_color;
};
static_assert(sizeof(AtlasDraw) == 112);

AtlasDraw draw_parameters(uint32_t level, std::span<const ParkProbeLobe> lobes) {
    AtlasDraw result{};
    if (!valid_park_probe_lobes(lobes)) throw std::invalid_argument("invalid Park probe light lobes");
    result.output_state = {park_probe_atlas_width >> level, park_probe_atlas_height >> level,
                           static_cast<uint32_t>(lobes.size()), 0};
    for (size_t i = 0; i < lobes.size(); ++i) {
        const auto& [light_travel, roughness, color] = lobes[i];
        const auto [x, y, z] = light_travel;
        std::copy(color.begin(), color.end(), result.light_color[i].begin());
        result.direction_roughness[i] = {x, y, z, roughness};
    }
    return result;
}

void check(VkResult status, const char* operation) {
    if (status != VK_SUCCESS) throw std::runtime_error(std::string(operation) + " (" + std::to_string(status) + ")");
}

constexpr VkImageSubresourceRange all_levels{VK_IMAGE_ASPECT_COLOR_BIT, 0, park_probe_atlas_levels, 0, 1};

}  // namespace

ParkProbeAtlas::ParkProbeAtlas(VkDevice device, VkPhysicalDevice physical, const VkDescriptorImageInfo& cube,
                               VkSamplerAddressMode vertical_address)
    : device_(device) {
    if (!device_ || !physical || !cube.imageView || !cube.sampler ||
        (cube.imageLayout != VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL && cube.imageLayout != VK_IMAGE_LAYOUT_GENERAL) ||
        (vertical_address != VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE && vertical_address != VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT))
        throw std::invalid_argument("Park probe atlas requires a sampled cube and live Vulkan device");
    VkFormatProperties format{};
    vkGetPhysicalDeviceFormatProperties(physical, park_probe_radiance_format, &format);
    if (!(format.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT))
        throw std::runtime_error("linear RGBA16F probe sampling unavailable");
    vkGetPhysicalDeviceMemoryProperties(physical, &memory_);

    try {
        const VkBufferCreateInfo scratch{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, nullptr, 0, scratch_size,
                                         VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT};
        check(vkCreateBuffer(device_, &scratch, nullptr, &scratch_), "create Park probe scratch buffer");
        VkMemoryRequirements requirements{};
        vkGetBufferMemoryRequirements(device_, scratch_, &requirements);
        const VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr,
            requirements.size, device_memory_type(requirements.memoryTypeBits)};
        check(vkAllocateMemory(device_, &allocation, nullptr, &scratch_memory_), "allocate Park probe scratch");
        check(vkBindBufferMemory(device_, scratch_, scratch_memory_, 0), "bind Park probe scratch");
        create_slots(vertical_address);
        create_descriptors(cube);

        const VkPushConstantRange push_constant{VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(AtlasDraw)};
        const VkPipelineLayoutCreateInfo layout{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, nullptr,
            0, 1, &descriptor_layout_, 1, &push_constant};
        check(vkCreatePipelineLayout(device_, &layout, nullptr, &pipeline_layout_), "create Park probe pipeline layout");
        project_ = create_pipeline(park_probe_project_spv, nullptr);
        const VkSpecializationMapEntry tap_count{0, 0, sizeof(int32_t)};
        const std::array<int32_t, 3> taps{4, 12, 20};
        for (size_t filter = 0; filter < taps.size(); ++filter) {
            const VkSpecializationInfo constants{1, &tap_count, sizeof(taps[filter]), &taps[filter]};
            filters_[filter] = create_pipeline(park_probe_filter_spv, &constants);
        }
    } catch (...) {
        destroy();
        throw;
    }
}

ParkProbeAtlas::~ParkProbeAtlas() { destroy(); }

uint32_t ParkProbeAtlas::device_memory_type(uint32_t eligible) const {
    for (uint32_t i = 0; i < memory_.memoryTypeCount; ++i) {
        if ((eligible & (1u << i)) && (memory_.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT))
            return i;
    }
    throw std::runtime_error("device-local Park probe memory unavailable");
}

void ParkProbeAtlas::create_slots(VkSamplerAddressMode vertical_address) {
    const VkSamplerCreateInfo sampler{.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
        .magFilter = VK_FILTER_LINEAR, .minFilter = VK_FILTER_LINEAR, .mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR,
        .addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT, .addressModeV = vertical_address,
        .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, .maxLod = park_probe_atlas_levels - 1.f};
    check(vkCreateSampler(device_, &sampler, nullptr, &sampler_), "create Park probe atlas sampler");
    for (auto& slot : slots_) {
        const VkImageCreateInfo image{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, nullptr, 0, VK_IMAGE_TYPE_2D,
            park_probe_radiance_format, {park_probe_atlas_width, park_probe_atlas_height, 1}, park_probe_atlas_levels,
            1, VK_SAMPLE_COUNT_1_BIT, VK_IMAGE_TILING_OPTIMAL,
            VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT};
        check(vkCreateImage(device_, &image, nullptr, &slot.image), "create Park probe atlas image");
        VkMemoryRequirements requirements{};
        vkGetImageMemoryRequirements(device_, slot.image, &requirements);
        const VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr,
            requirements.size, device_memory_type(requirements.memoryTypeBits)};
        check(vkAllocateMemory(device_, &allocation, nullptr, &slot.memory), "allocate Park probe atlas image");
        check(vkBindImageMemory(device_, slot.image, slot.memory, 0), "bind Park probe atlas image");
        VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, nullptr, 0, slot.image, VK_IMAGE_VIEW_TYPE_2D,
            park_probe_radiance_format, {}, all_levels};
        check(vkCreateImageView(device_, &view, nullptr, &slot.view), "create Park probe atlas image view");
        for (uint32_t mip = 0; mip < park_probe_atlas_levels; ++mip) {
            view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, mip, 1, 0, 1};
            check(vkCreateImageView(device_, &view, nullptr, &slot.mip_views[mip]), "create Park probe atlas mip view");
        }
    }
}

void ParkProbeAtlas::create_descriptors(const VkDescriptorImageInfo& cube) {
    const VkDescriptorSetLayoutBinding bindings[]{{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT},
                                                   {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT}};
    const VkDescriptorSetLayoutCreateInfo layout{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, nullptr, 0, 2, bindings};
    check(vkCreateDescriptorSetLayout(device_, &layout, nullptr, &descriptor_layout_), "create Park probe layout");
    constexpr uint32_t set_count = 1 + 2 * park_probe_atlas_levels;
    const VkDescriptorPoolSize sizes[]{{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, set_count},
                                      {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, set_count}};
    const VkDescriptorPoolCreateInfo pool{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, nullptr, 0, set_count, 2, sizes};
    check(vkCreateDescriptorPool(device_, &pool, nullptr, &descriptor_pool_), "create Park probe descriptor pool");
    std::array<VkDescriptorSetLayout, set_count> layouts;
    layouts.fill(descriptor_layout_);
    std::array<VkDescriptorSet, set_count> sets{};
    const VkDescriptorSetAllocateInfo allocate{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr,
        descriptor_pool_, set_count, layouts.data()};
    check(vkAllocateDescriptorSets(device_, &allocate, sets.data()), "allocate Park probe descriptors");
    const VkDescriptorBufferInfo output{scratch_, 0, scratch_size};
    const auto write_source = [&](VkDescriptorSet set, const VkDescriptorImageInfo& input) {
        const VkWriteDescriptorSet writes[]{
            {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, 0, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &input},
            {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, 1, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &output}};
        vkUpdateDescriptorSets(device_, 2, writes, 0, nullptr);
    };
    cube_set_ = sets[0];
    write_source(cube_set_, cube);
    auto next_set = sets.begin() + 1;
    for (auto& slot : slots_) {
        for (size_t level = 0; level < slot.sets.size(); ++level) {
            slot.sets[level] = *next_set++;
            write_source(slot.sets[level], {sampler_, slot.mip_views[level], VK_IMAGE_LAYOUT_GENERAL});
        }
    }
}

VkPipeline ParkProbeAtlas::create_pipeline(std::span<const uint32_t> shader, const VkSpecializationInfo* constants) const {
    const VkShaderModuleCreateInfo code{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, nullptr,
        0, shader.size_bytes(), shader.data()};
    VkShaderModule module{};
    check(vkCreateShaderModule(device_, &code, nullptr, &module), "create Park probe shader module");
    const VkComputePipelineCreateInfo info{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, nullptr, 0,
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, module, "main", constants},
        pipeline_layout_};
    VkPipeline pipeline{};
    const auto status = vkCreateComputePipelines(device_, VK_NULL_HANDLE, 1, &info, nullptr, &pipeline);
    vkDestroyShaderModule(device_, module, nullptr);
    if (status != VK_SUCCESS && pipeline) vkDestroyPipeline(device_, pipeline, nullptr);
    check(status, "create Park probe compute pipeline");
    return pipeline;
}

void ParkProbeAtlas::record(VkCommandBuffer commands, uint32_t slot_index, bool reused, VkPipelineStageFlags shader_stages,
                            std::span<const ParkProbeLobe> base, std::span<const ParkProbeLobe> diffuse,
                            VkBuffer diffuse_readback) const {
    const auto& slot = slots_.at(slot_index);
    if (!shader_stages) throw std::invalid_argument("Park probe requires a sampling stage");
    const AtlasDraw project = draw_parameters(0, base);
    const AtlasDraw diffuse_blur = draw_parameters(4, diffuse);
    constexpr auto transfer = VK_PIPELINE_STAGE_TRANSFER_BIT;
    constexpr auto compute = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
    VkImageMemoryBarrier atlas_ready{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, nullptr,
        reused ? VkAccessFlags(VK_ACCESS_SHADER_READ_BIT) : 0u, VK_ACCESS_TRANSFER_WRITE_BIT,
        reused ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL,
        VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, slot.image, all_levels};
    vkCmdPipelineBarrier(commands, reused ? shader_stages : VkPipelineStageFlags(VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT),
                         transfer, 0, 0, nullptr, 0, nullptr, 1, &atlas_ready);

    const auto write_level = [&](VkPipeline pipeline, VkDescriptorSet input, uint32_t mip, const AtlasDraw& draw) {
        const auto width = draw.output_state[0], height = draw.output_state[1];
        vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
        vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline_layout_, 0, 1, &input, 0, nullptr);
        vkCmdPushConstants(commands, pipeline_layout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(draw), &draw);
        vkCmdDispatch(commands, (width + 7) / 8, (height + 7) / 8, 1);

        const VkBufferMemoryBarrier pixels_ready{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER, nullptr,
            VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT, VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED,
            scratch_, 0, scratch_size};
        vkCmdPipelineBarrier(commands, compute, transfer, 0, 0, nullptr, 1, &pixels_ready, 0, nullptr);
        // Earlier filters can still be reading this mip during the downward pass.
        const VkImageMemoryBarrier writable{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, nullptr,
            VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL,
            VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, slot.image, {VK_IMAGE_ASPECT_COLOR_BIT, mip, 1, 0, 1}};
        vkCmdPipelineBarrier(commands, compute, transfer, 0, 0, nullptr, 0, nullptr, 1, &writable);
        const VkBufferImageCopy copy{0, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, mip, 0, 1}, {}, {width, height, 1}};
        vkCmdCopyBufferToImage(commands, scratch_, slot.image, VK_IMAGE_LAYOUT_GENERAL, 1, &copy);
        const VkBufferMemoryBarrier buffer_reuse{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER, nullptr,
            VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED,
            scratch_, 0, scratch_size};
        const VkImageMemoryBarrier level_ready{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, nullptr,
            VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL,
            VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, slot.image, {VK_IMAGE_ASPECT_COLOR_BIT, mip, 1, 0, 1}};
        vkCmdPipelineBarrier(commands, transfer, compute, 0, 0, nullptr, 1, &buffer_reuse, 1, &level_ready);
    };

    write_level(project_, cube_set_, 0, project);
    write_level(filters_[0], slot.sets[0], 1, draw_parameters(1, {}));
    write_level(filters_[1], slot.sets[1], 2, draw_parameters(2, {}));
    for (uint32_t mip = 3; mip < park_probe_atlas_levels; ++mip)
        write_level(filters_[2], slot.sets[mip - 1], mip, draw_parameters(mip, {}));
    write_level(filters_[1], slot.sets[3], 2, draw_parameters(2, {}));
    write_level(filters_[1], slot.sets[4], 3, draw_parameters(3, {}));
    write_level(filters_[1], slot.sets[5], 4, diffuse_blur);
    if (diffuse_readback) {
        // The scratch buffer still holds the final diffuse level, tightly packed.
        const VkBufferCopy pixels{0, 0, VkDeviceSize(park_probe_atlas_width >> 4) * (park_probe_atlas_height >> 4) * 8};
        vkCmdCopyBuffer(commands, scratch_, diffuse_readback, 1, &pixels);
        const VkBufferMemoryBarrier to_host{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER, nullptr,
            VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT, VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED,
            diffuse_readback, 0, pixels.size};
        vkCmdPipelineBarrier(commands, transfer, VK_PIPELINE_STAGE_HOST_BIT, 0, 0, nullptr, 1, &to_host, 0, nullptr);
    }

    atlas_ready.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT;
    atlas_ready.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    atlas_ready.oldLayout = VK_IMAGE_LAYOUT_GENERAL;
    atlas_ready.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    vkCmdPipelineBarrier(commands, transfer | compute, shader_stages, 0, 0, nullptr, 0, nullptr, 1, &atlas_ready);
}

VkDescriptorImageInfo ParkProbeAtlas::sampled(uint32_t slot) const {
    return {sampler_, slots_.at(slot).view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
}

VkImage ParkProbeAtlas::image(uint32_t slot) const { return slots_.at(slot).image; }

void ParkProbeAtlas::destroy() {
    for (const auto pipeline : filters_) if (pipeline) vkDestroyPipeline(device_, pipeline, nullptr);
    if (project_) vkDestroyPipeline(device_, project_, nullptr);
    if (pipeline_layout_) vkDestroyPipelineLayout(device_, pipeline_layout_, nullptr);
    if (descriptor_pool_) vkDestroyDescriptorPool(device_, descriptor_pool_, nullptr);
    if (descriptor_layout_) vkDestroyDescriptorSetLayout(device_, descriptor_layout_, nullptr);
    if (sampler_) vkDestroySampler(device_, sampler_, nullptr);
    for (const auto& slot : slots_) {
        for (const auto view : slot.mip_views) if (view) vkDestroyImageView(device_, view, nullptr);
        if (slot.view) vkDestroyImageView(device_, slot.view, nullptr);
        if (slot.image) vkDestroyImage(device_, slot.image, nullptr);
        if (slot.memory) vkFreeMemory(device_, slot.memory, nullptr);
    }
    if (scratch_) vkDestroyBuffer(device_, scratch_, nullptr);
    if (scratch_memory_) vkFreeMemory(device_, scratch_memory_, nullptr);
}

}  // namespace native_scene
