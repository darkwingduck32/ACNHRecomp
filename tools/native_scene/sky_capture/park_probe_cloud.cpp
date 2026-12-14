#include "park_probe_cloud.h"

#include "park_cloud_asset.h"
#include "park_probe_cube.h"

#include <limits>
#include <stdexcept>
#include <string>

namespace native_scene {
namespace {

constexpr auto stages = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
constexpr auto uniform_read = VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
constexpr auto transfer = VK_PIPELINE_STAGE_TRANSFER_BIT;

void check(VkResult result, const char* what) {
    if (result != VK_SUCCESS)
        throw std::runtime_error(std::string(what) + " (" + std::to_string(result) + ")");
}

uint32_t device_local_memory(VkPhysicalDevice physical, uint32_t mask) {
    VkPhysicalDeviceMemoryProperties memory{};
    vkGetPhysicalDeviceMemoryProperties(physical, &memory);
    for (uint32_t i = 0; i < memory.memoryTypeCount; ++i)
        if ((mask & (1u << i)) && (memory.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT))
            return i;
    throw std::runtime_error("no device-local memory for probe CloudVR constants");
}

}  // namespace

ParkProbeCloud::ParkProbeCloud(VkPhysicalDevice physical, VkDevice device, VkRenderPass pass, const Sources& sources,
                               std::span<const uint32_t> vertex, std::span<const uint32_t> fragment)
    : device_(device), sources_(sources) {
    if (!physical || !device || !pass || vertex.empty() || fragment.empty() ||
        !std::ranges::all_of(sources_, [](const auto& source) {
            return source.textures && source.vertices && source.indices && source.index_count;
        }))
        throw std::invalid_argument("missing CloudVR probe resources");
    try {
        create_descriptors(physical);
        create_pipeline(pass, vertex, fragment);
    } catch (...) {
        release();
        throw;
    }
}

ParkProbeCloud::~ParkProbeCloud() { release(); }

void ParkProbeCloud::update_seed(const std::array<VkDescriptorSet, park_cloud_names.size()>& sets) const {
    constexpr auto binding = park_cloud_weather_slot + 1;
    std::array<VkCopyDescriptorSet, park_cloud_names.size()> copies{};
    for (size_t model = 0; model < copies.size(); ++model) {
        copies[model] = {.sType = VK_STRUCTURE_TYPE_COPY_DESCRIPTOR_SET, .srcSet = sets[model], .srcBinding = binding,
            .dstSet = descriptors_[model], .dstBinding = binding, .descriptorCount = 1};
    }
    vkUpdateDescriptorSets(device_, 0, nullptr, static_cast<uint32_t>(copies.size()), copies.data());
}

void ParkProbeCloud::create_descriptors(VkPhysicalDevice physical) {
    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(physical, &properties);
    const auto alignment = properties.limits.minUniformBufferOffsetAlignment;
    const auto stride = (sizeof(ParkProbeCloudDraw) + alignment - 1) & ~(alignment - 1);
    if (stride > std::numeric_limits<uint32_t>::max() / park_probe_face_count)
        throw std::runtime_error("CloudVR uniform alignment exceeds the dynamic offset range");
    uniform_stride_ = static_cast<uint32_t>(stride);
    const VkBufferCreateInfo buffer{.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
        .size = stride * park_probe_face_count,
        .usage = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE};
    check(vkCreateBuffer(device_, &buffer, nullptr, &uniform_), "vkCreateBuffer (probe CloudVR uniforms)");
    VkMemoryRequirements memory{};
    vkGetBufferMemoryRequirements(device_, uniform_, &memory);
    const VkMemoryAllocateInfo allocation{.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .allocationSize = memory.size, .memoryTypeIndex = device_local_memory(physical, memory.memoryTypeBits)};
    check(vkAllocateMemory(device_, &allocation, nullptr, &uniform_memory_), "vkAllocateMemory (probe CloudVR uniforms)");
    check(vkBindBufferMemory(device_, uniform_, uniform_memory_, 0), "vkBindBufferMemory (probe CloudVR uniforms)");

    constexpr auto models = static_cast<uint32_t>(park_cloud_names.size());
    constexpr auto textures = static_cast<uint32_t>(park_cloud_texture_names.size());
    std::array<VkDescriptorSetLayoutBinding, 1 + textures> bindings{
        VkDescriptorSetLayoutBinding{0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1, stages, nullptr}};
    for (uint32_t slot = 0; slot < textures; ++slot)
        bindings[slot + 1] = {slot + 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    const VkDescriptorSetLayoutCreateInfo descriptor{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = static_cast<uint32_t>(bindings.size()), .pBindings = bindings.data()};
    check(vkCreateDescriptorSetLayout(device_, &descriptor, nullptr, &descriptor_layout_),
          "vkCreateDescriptorSetLayout (probe CloudVR)");
    const VkDescriptorPoolSize sizes[]{
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, models}, {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, models * textures}};
    const VkDescriptorPoolCreateInfo pool{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .maxSets = models, .poolSizeCount = 2, .pPoolSizes = sizes};
    check(vkCreateDescriptorPool(device_, &pool, nullptr, &descriptor_pool_), "vkCreateDescriptorPool (probe CloudVR)");
    std::array<VkDescriptorSetLayout, models> layouts;
    layouts.fill(descriptor_layout_);
    const VkDescriptorSetAllocateInfo allocate{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .descriptorPool = descriptor_pool_, .descriptorSetCount = models, .pSetLayouts = layouts.data()};
    check(vkAllocateDescriptorSets(device_, &allocate, descriptors_.data()), "vkAllocateDescriptorSets (probe CloudVR)");
    const VkDescriptorBufferInfo uniform{uniform_, 0, sizeof(ParkProbeCloudDraw)};
    for (uint32_t i = 0; i < models; ++i) {
        const VkWriteDescriptorSet write{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = descriptors_[i],
            .dstBinding = 0, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC,
            .pBufferInfo = &uniform};
        const VkCopyDescriptorSet copy{.sType = VK_STRUCTURE_TYPE_COPY_DESCRIPTOR_SET,
            .srcSet = sources_[i].textures, .srcBinding = 1, .dstSet = descriptors_[i], .dstBinding = 1,
            .descriptorCount = textures};
        vkUpdateDescriptorSets(device_, 1, &write, 1, &copy);
    }
}

void ParkProbeCloud::create_pipeline(VkRenderPass pass, std::span<const uint32_t> vertex,
                                    std::span<const uint32_t> fragment) {
    const VkPipelineLayoutCreateInfo layout{.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .setLayoutCount = 1, .pSetLayouts = &descriptor_layout_};
    check(vkCreatePipelineLayout(device_, &layout, nullptr, &layout_), "vkCreatePipelineLayout (probe CloudVR)");
    std::array<VkShaderModule, 2> shaders{};
    try {
        const std::array sources{vertex, fragment};
        for (size_t i = 0; i < sources.size(); ++i) {
            const VkShaderModuleCreateInfo source{.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
                .codeSize = sources[i].size_bytes(), .pCode = sources[i].data()};
            check(vkCreateShaderModule(device_, &source, nullptr, &shaders[i]), "vkCreateShaderModule (probe CloudVR)");
        }
        constexpr VkBool32 linear = VK_TRUE;
        constexpr VkSpecializationMapEntry entry{0, 0, sizeof(linear)};
        const VkSpecializationInfo specialization{1, &entry, sizeof(linear), &linear};
        const VkPipelineShaderStageCreateInfo programs[]{
            {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT,
             .module = shaders[0], .pName = "main"},
            {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT,
             .module = shaders[1], .pName = "main", .pSpecializationInfo = &specialization},
        };
        constexpr VkVertexInputBindingDescription stream{0, sizeof(ParkCloudVertex), VK_VERTEX_INPUT_RATE_VERTEX};
        constexpr VkVertexInputAttributeDescription fields[]{
            {0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(ParkCloudVertex, position)},
            {1, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(ParkCloudVertex, uv0)},
            {2, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(ParkCloudVertex, uv1)},
            {3, 0, VK_FORMAT_R32_SFLOAT, offsetof(ParkCloudVertex, coverage)},
        };
        const VkPipelineVertexInputStateCreateInfo input{.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
            .vertexBindingDescriptionCount = 1, .pVertexBindingDescriptions = &stream,
            .vertexAttributeDescriptionCount = 4, .pVertexAttributeDescriptions = fields};
        const VkPipelineInputAssemblyStateCreateInfo assembly{.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
            .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
        constexpr auto extent = ParkProbeCube::face_size;
        const VkViewport viewport{0, 0, float(extent), float(extent), 0, 1};
        const VkRect2D scissor{{0, 0}, {extent, extent}};
        const VkPipelineViewportStateCreateInfo view{.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
            .viewportCount = 1, .pViewports = &viewport, .scissorCount = 1, .pScissors = &scissor};
        const VkPipelineRasterizationStateCreateInfo raster{.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
            .polygonMode = VK_POLYGON_MODE_FILL, .cullMode = VK_CULL_MODE_BACK_BIT,
            .frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE, .lineWidth = 1.f};
        const VkPipelineMultisampleStateCreateInfo samples{.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
            .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT};
        const VkPipelineDepthStencilStateCreateInfo depth{.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
            .depthTestEnable = VK_TRUE, .depthWriteEnable = VK_FALSE, .depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL};
        const VkPipelineColorBlendAttachmentState color{.blendEnable = VK_TRUE,
            .srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA, .dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
            .colorBlendOp = VK_BLEND_OP_ADD, .srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE,
            .dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO, .alphaBlendOp = VK_BLEND_OP_ADD,
            .colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT |
                              VK_COLOR_COMPONENT_A_BIT};
        const VkPipelineColorBlendStateCreateInfo blend{.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
            .attachmentCount = 1, .pAttachments = &color};
        const VkGraphicsPipelineCreateInfo pipeline{.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
            .stageCount = 2, .pStages = programs, .pVertexInputState = &input, .pInputAssemblyState = &assembly,
            .pViewportState = &view, .pRasterizationState = &raster, .pMultisampleState = &samples,
            .pDepthStencilState = &depth, .pColorBlendState = &blend, .layout = layout_, .renderPass = pass};
        check(vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &pipeline, nullptr, &pipeline_),
              "vkCreateGraphicsPipelines (probe CloudVR)");
    } catch (...) {
        for (const auto shader : shaders) if (shader) vkDestroyShaderModule(device_, shader, nullptr);
        throw;
    }
    for (const auto shader : shaders) vkDestroyShaderModule(device_, shader, nullptr);
}

void ParkProbeCloud::prepare_face(VkCommandBuffer command, uint32_t layer, const ParkProbeAtmosphereFace& face,
                                  const ParkCloudState& cloud) const {
    if (!command || layer >= park_probe_face_count || !valid_park_clouds(cloud))
        throw std::invalid_argument("invalid CloudVR probe face inputs");
    const auto draw = make_park_probe_cloud_draw(face, cloud);
    const VkDeviceSize offset = layer * uniform_stride_;
    VkBufferMemoryBarrier uniform{.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER,
        .srcAccessMask = VK_ACCESS_UNIFORM_READ_BIT, .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .buffer = uniform_, .offset = offset, .size = sizeof(draw)};
    vkCmdPipelineBarrier(command, uniform_read, transfer, 0, 0, nullptr, 1, &uniform, 0, nullptr);
    vkCmdUpdateBuffer(command, uniform_, offset, sizeof(draw), &draw);
    uniform.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    uniform.dstAccessMask = VK_ACCESS_UNIFORM_READ_BIT;
    vkCmdPipelineBarrier(command, transfer, uniform_read, 0, 0, nullptr, 1, &uniform, 0, nullptr);
}

void ParkProbeCloud::draw_face(VkCommandBuffer command, uint32_t layer, ParkCloudModel model) const {
    const auto index = static_cast<size_t>(model);
    if (!command || layer >= park_probe_face_count || index >= sources_.size())
        throw std::invalid_argument("invalid CloudVR probe draw");
    const auto& source = sources_[index];
    const uint32_t offset = layer * uniform_stride_;
    vkCmdBindPipeline(command, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_);
    vkCmdBindDescriptorSets(command, VK_PIPELINE_BIND_POINT_GRAPHICS, layout_, 0, 1, &descriptors_[index], 1, &offset);
    constexpr VkDeviceSize vertex_offset{};
    vkCmdBindVertexBuffers(command, 0, 1, &source.vertices, &vertex_offset);
    vkCmdBindIndexBuffer(command, source.indices, 0, VK_INDEX_TYPE_UINT32);
    vkCmdDrawIndexed(command, source.index_count, 1, 0, 0, 0);
}

void ParkProbeCloud::release() noexcept {
    if (pipeline_) vkDestroyPipeline(device_, pipeline_, nullptr);
    if (layout_) vkDestroyPipelineLayout(device_, layout_, nullptr);
    if (descriptor_pool_) vkDestroyDescriptorPool(device_, descriptor_pool_, nullptr);
    if (descriptor_layout_) vkDestroyDescriptorSetLayout(device_, descriptor_layout_, nullptr);
    if (uniform_) vkDestroyBuffer(device_, uniform_, nullptr);
    if (uniform_memory_) vkFreeMemory(device_, uniform_memory_, nullptr);
}

}  // namespace native_scene
