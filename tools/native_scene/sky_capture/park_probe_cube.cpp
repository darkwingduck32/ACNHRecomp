#include "park_probe_cube.h"

#include <stdexcept>
#include <string>

namespace native_scene {
namespace {

constexpr VkExtent2D face_extent{ParkProbeCube::face_size, ParkProbeCube::face_size};
constexpr VkPipelineStageFlags probe_read = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT |
                                            VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
constexpr VkPipelineStageFlags depth_tests = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                                             VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;

void check(VkResult result, const char* operation) {
    if (result != VK_SUCCESS)
        throw std::runtime_error(std::string(operation) + " (" + std::to_string(result) + ")");
}

uint32_t device_local_memory(VkPhysicalDevice physical, uint32_t mask) {
    VkPhysicalDeviceMemoryProperties properties{};
    vkGetPhysicalDeviceMemoryProperties(physical, &properties);
    for (uint32_t i = 0; i < properties.memoryTypeCount; ++i)
        if ((mask & (1u << i)) && (properties.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT))
            return i;
    throw std::runtime_error("no device-local memory for Park probe");
}

VkImageView make_view(VkDevice device, VkImage image, VkFormat format, VkImageViewType type,
                      VkImageAspectFlags aspect, uint32_t base_layer, uint32_t layers) {
    const VkImageViewCreateInfo info{.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
        .image = image, .viewType = type, .format = format, .subresourceRange = {aspect, 0, 1, base_layer, layers}};
    VkImageView view{};
    check(vkCreateImageView(device, &info, nullptr, &view), "vkCreateImageView (Park probe)");
    return view;
}

}  // namespace

ParkProbeCube::ParkProbeCube(VkPhysicalDevice physical, VkDevice device)
    : device_(device) {
    if (!physical || !device) throw std::invalid_argument("invalid Park probe cube device");
    VkFormatProperties color_support{};
    vkGetPhysicalDeviceFormatProperties(physical, color_format, &color_support);
    constexpr auto required = VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT |
                              VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT | VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT;
    if ((color_support.optimalTilingFeatures & required) != required)
        throw std::runtime_error("no Vulkan support for the linear Park probe color target");

    try {
        create_image(physical, color_, color_format, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                     VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT);
        create_image(physical, depth_, depth_format, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
                     VK_IMAGE_ASPECT_DEPTH_BIT, 0);
        cube_view_ = make_view(device_, color_.handle, color_format, VK_IMAGE_VIEW_TYPE_CUBE,
                               VK_IMAGE_ASPECT_COLOR_BIT, 0, park_probe_face_count);
        const VkSamplerCreateInfo sampler{.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
            .magFilter = VK_FILTER_LINEAR, .minFilter = VK_FILTER_LINEAR, .mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST,
            .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
            .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE};
        check(vkCreateSampler(device_, &sampler, nullptr, &sampler_), "vkCreateSampler (Park probe cube)");
        create_pass();
    } catch (...) {
        release();
        throw;
    }
}

ParkProbeCube::ParkProbeCube(VkPhysicalDevice physical, VkDevice device, const VkDescriptorImageInfo& sky_scatter,
                             std::span<const uint32_t> vertex, std::span<const uint32_t> fragment)
    : ParkProbeCube(physical, device) {
    if (!sky_scatter.sampler || !sky_scatter.imageView || vertex.empty() || fragment.empty() ||
        (sky_scatter.imageLayout != VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL &&
         sky_scatter.imageLayout != VK_IMAGE_LAYOUT_GENERAL))
        throw std::invalid_argument("invalid Park probe atmosphere inputs");
    create_descriptors(physical, sky_scatter);
    create_pipeline(vertex, fragment);
}

ParkProbeCube::~ParkProbeCube() { release(); }

void ParkProbeCube::create_image(VkPhysicalDevice physical, Image& image, VkFormat format, VkImageUsageFlags usage,
                                 VkImageAspectFlags aspect, VkImageCreateFlags flags) {
    const VkImageCreateInfo info{.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .flags = flags,
        .imageType = VK_IMAGE_TYPE_2D, .format = format, .extent = {face_size, face_size, 1},
        .mipLevels = 1, .arrayLayers = park_probe_face_count, .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL, .usage = usage, .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED};
    check(vkCreateImage(device_, &info, nullptr, &image.handle), "vkCreateImage (Park probe)");
    VkMemoryRequirements memory{};
    vkGetImageMemoryRequirements(device_, image.handle, &memory);
    const VkMemoryAllocateInfo allocation{.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .allocationSize = memory.size, .memoryTypeIndex = device_local_memory(physical, memory.memoryTypeBits)};
    check(vkAllocateMemory(device_, &allocation, nullptr, &image.memory), "vkAllocateMemory (Park probe image)");
    check(vkBindImageMemory(device_, image.handle, image.memory, 0), "vkBindImageMemory (Park probe)");
    for (uint32_t layer = 0; layer < park_probe_face_count; ++layer)
        image.faces[layer] = make_view(device_, image.handle, format, VK_IMAGE_VIEW_TYPE_2D, aspect, layer, 1);
}

void ParkProbeCube::create_pass() {
    const VkAttachmentDescription descriptors[]{
        {0, color_format, VK_SAMPLE_COUNT_1_BIT, VK_ATTACHMENT_LOAD_OP_CLEAR, VK_ATTACHMENT_STORE_OP_STORE,
         VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_DONT_CARE,
         VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
        {0, depth_format, VK_SAMPLE_COUNT_1_BIT, VK_ATTACHMENT_LOAD_OP_CLEAR, VK_ATTACHMENT_STORE_OP_DONT_CARE,
         VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_DONT_CARE,
         VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL},
    };
    const VkAttachmentReference color{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    const VkAttachmentReference depth{1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    const VkSubpassDescription subpass{.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS,
        .colorAttachmentCount = 1, .pColorAttachments = &color, .pDepthStencilAttachment = &depth};
    constexpr auto color_output = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    constexpr auto attachment_write = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    const VkSubpassDependency dependencies[]{
        {VK_SUBPASS_EXTERNAL, 0, probe_read | color_output | depth_tests, color_output | depth_tests,
            VK_ACCESS_SHADER_READ_BIT | attachment_write, attachment_write | VK_ACCESS_COLOR_ATTACHMENT_READ_BIT |
                VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT, 0},
        {0, VK_SUBPASS_EXTERNAL, color_output, probe_read,
            VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT, 0},
    };
    const VkRenderPassCreateInfo info{.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
        .attachmentCount = 2, .pAttachments = descriptors, .subpassCount = 1, .pSubpasses = &subpass,
        .dependencyCount = 2, .pDependencies = dependencies};
    check(vkCreateRenderPass(device_, &info, nullptr, &pass_), "vkCreateRenderPass (Park probe)");
    for (uint32_t layer = 0; layer < park_probe_face_count; ++layer) {
        const VkImageView faces[]{color_.faces[layer], depth_.faces[layer]};
        const VkFramebufferCreateInfo framebuffer{.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
            .renderPass = pass_, .attachmentCount = 2, .pAttachments = faces,
            .width = face_size, .height = face_size, .layers = 1};
        check(vkCreateFramebuffer(device_, &framebuffer, nullptr, &framebuffers_[layer]), "vkCreateFramebuffer (Park probe)");
    }
}

void ParkProbeCube::create_descriptors(VkPhysicalDevice physical, const VkDescriptorImageInfo& sky_scatter) {
    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(physical, &properties);
    const auto alignment = properties.limits.minUniformBufferOffsetAlignment;
    uniform_stride_ = (sizeof(ParkProbeAtmosphereDraw) + alignment - 1) & ~(alignment - 1);
    const VkBufferCreateInfo buffer{.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
        .size = uniform_stride_ * park_probe_face_count, .usage = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE};
    check(vkCreateBuffer(device_, &buffer, nullptr, &uniform_), "vkCreateBuffer (Park probe constants)");
    VkMemoryRequirements memory{};
    vkGetBufferMemoryRequirements(device_, uniform_, &memory);
    const VkMemoryAllocateInfo allocation{.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .allocationSize = memory.size, .memoryTypeIndex = device_local_memory(physical, memory.memoryTypeBits)};
    check(vkAllocateMemory(device_, &allocation, nullptr, &uniform_memory_), "vkAllocateMemory (Park probe constants)");
    check(vkBindBufferMemory(device_, uniform_, uniform_memory_, 0), "vkBindBufferMemory (Park probe constants)");

    const VkDescriptorSetLayoutBinding bindings[]{
        {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT},
        {2, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT},
    };
    const VkDescriptorSetLayoutCreateInfo layout{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = 2, .pBindings = bindings};
    check(vkCreateDescriptorSetLayout(device_, &layout, nullptr, &descriptor_layout_), "vkCreateDescriptorSetLayout (Park probe)");
    const VkDescriptorPoolSize sizes[]{
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, park_probe_face_count},
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, park_probe_face_count},
    };
    const VkDescriptorPoolCreateInfo pool{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .maxSets = park_probe_face_count, .poolSizeCount = 2, .pPoolSizes = sizes};
    check(vkCreateDescriptorPool(device_, &pool, nullptr, &descriptor_pool_), "vkCreateDescriptorPool (Park probe)");
    std::array<VkDescriptorSetLayout, park_probe_face_count> layouts;
    layouts.fill(descriptor_layout_);
    const VkDescriptorSetAllocateInfo allocate{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .descriptorPool = descriptor_pool_, .descriptorSetCount = park_probe_face_count, .pSetLayouts = layouts.data()};
    check(vkAllocateDescriptorSets(device_, &allocate, descriptors_.data()), "vkAllocateDescriptorSets (Park probe)");
    for (uint32_t layer = 0; layer < park_probe_face_count; ++layer) {
        const VkDescriptorBufferInfo constants{uniform_, uniform_stride_ * layer, sizeof(ParkProbeAtmosphereDraw)};
        const VkWriteDescriptorSet writes[]{
            {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = descriptors_[layer], .dstBinding = 1,
             .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &sky_scatter},
            {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = descriptors_[layer], .dstBinding = 2,
             .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, .pBufferInfo = &constants},
        };
        vkUpdateDescriptorSets(device_, 2, writes, 0, nullptr);
    }
}

void ParkProbeCube::create_pipeline(std::span<const uint32_t> vertex, std::span<const uint32_t> fragment) {
    const VkPipelineLayoutCreateInfo layout{.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .setLayoutCount = 1, .pSetLayouts = &descriptor_layout_};
    check(vkCreatePipelineLayout(device_, &layout, nullptr, &pipeline_layout_), "vkCreatePipelineLayout (Park probe)");
    std::array<VkShaderModule, 2> shaders{};
    try {
        const std::array sources{vertex, fragment};
        for (size_t i = 0; i < sources.size(); ++i) {
            const VkShaderModuleCreateInfo source{.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
                .codeSize = sources[i].size_bytes(), .pCode = sources[i].data()};
            check(vkCreateShaderModule(device_, &source, nullptr, &shaders[i]), "vkCreateShaderModule (Park probe)");
        }
        const VkPipelineShaderStageCreateInfo programs[]{
            {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
             .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = shaders[0], .pName = "main"},
            {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
             .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = shaders[1], .pName = "main"},
        };
        const VkPipelineVertexInputStateCreateInfo vertex_input{.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        const VkPipelineInputAssemblyStateCreateInfo assembly{.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
            .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
        const VkViewport viewport{0, 0, float(face_size), float(face_size), 0, 1};
        const VkRect2D scissor{{0, 0}, face_extent};
        const VkPipelineViewportStateCreateInfo view{.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
            .viewportCount = 1, .pViewports = &viewport, .scissorCount = 1, .pScissors = &scissor};
        const VkPipelineRasterizationStateCreateInfo raster{.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
            .polygonMode = VK_POLYGON_MODE_FILL, .cullMode = VK_CULL_MODE_NONE, .lineWidth = 1.f};
        const VkPipelineMultisampleStateCreateInfo samples{.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
            .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT};
        const VkPipelineDepthStencilStateCreateInfo depth{.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
        const VkPipelineColorBlendAttachmentState attachment{.colorWriteMask = VK_COLOR_COMPONENT_R_BIT |
            VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT};
        const VkPipelineColorBlendStateCreateInfo blend{.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
            .attachmentCount = 1, .pAttachments = &attachment};
        const VkGraphicsPipelineCreateInfo info{.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
            .stageCount = 2, .pStages = programs, .pVertexInputState = &vertex_input, .pInputAssemblyState = &assembly,
            .pViewportState = &view, .pRasterizationState = &raster, .pMultisampleState = &samples, .pDepthStencilState = &depth,
            .pColorBlendState = &blend, .layout = pipeline_layout_, .renderPass = pass_};
        check(vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &info, nullptr, &pipeline_),
              "vkCreateGraphicsPipelines (Park probe atmosphere)");
    } catch (...) {
        for (const auto shader : shaders) if (shader) vkDestroyShaderModule(device_, shader, nullptr);
        throw;
    }
    for (const auto shader : shaders) vkDestroyShaderModule(device_, shader, nullptr);
}

void ParkProbeCube::record_face(VkCommandBuffer command, uint32_t layer, const ParkProbeAtmosphereDraw& atmosphere,
                                const DrawScene& draw_scene) const {
    if (!command || layer >= park_probe_face_count || !pipeline_)
        throw std::invalid_argument("invalid Park probe face");
    const auto offset = uniform_stride_ * layer;
    VkBufferMemoryBarrier uniform{.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER,
        .srcAccessMask = VK_ACCESS_UNIFORM_READ_BIT, .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .buffer = uniform_, .offset = offset, .size = sizeof(atmosphere)};
    vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                         0, 0, nullptr, 1, &uniform, 0, nullptr);
    vkCmdUpdateBuffer(command, uniform_, offset, sizeof(atmosphere), &atmosphere);
    uniform.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    uniform.dstAccessMask = VK_ACCESS_UNIFORM_READ_BIT;
    vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                         0, 0, nullptr, 1, &uniform, 0, nullptr);

    record_face(command, layer, [&](VkCommandBuffer face) {
        vkCmdBindPipeline(face, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_);
        vkCmdBindDescriptorSets(face, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_layout_, 0, 1, &descriptors_[layer], 0, nullptr);
        vkCmdDraw(face, 3, 1, 0, 0);
        if (draw_scene) draw_scene(face);
    });
}

void ParkProbeCube::record_face(VkCommandBuffer command, uint32_t layer, const DrawScene& draw_scene) const {
    record_face(command, layer, draw_scene, BackgroundClear::transparent_black);
}

void ParkProbeCube::record_face(VkCommandBuffer command, uint32_t layer, const DrawScene& draw_scene,
                                BackgroundClear background) const {
    if (!command || layer >= park_probe_face_count || !draw_scene)
        throw std::invalid_argument("invalid Park probe face");
    const float background_alpha = background == BackgroundClear::opaque_black ? 1.f : 0.f;
    const VkClearValue clear[]{VkClearValue{.color = {.float32 = {0.f, 0.f, 0.f, background_alpha}}},
                               {.depthStencil = {1.f, 0}}};
    const VkRenderPassBeginInfo begin{.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
        .renderPass = pass_, .framebuffer = framebuffers_[layer], .renderArea = {{0, 0}, face_extent},
        .clearValueCount = 2, .pClearValues = clear};
    vkCmdBeginRenderPass(command, &begin, VK_SUBPASS_CONTENTS_INLINE);
    try {
        draw_scene(command);
    } catch (...) {
        vkCmdEndRenderPass(command);
        throw;
    }
    vkCmdEndRenderPass(command);
}

void ParkProbeCube::release() noexcept {
    if (pipeline_) vkDestroyPipeline(device_, pipeline_, nullptr);
    if (pipeline_layout_) vkDestroyPipelineLayout(device_, pipeline_layout_, nullptr);
    if (descriptor_pool_) vkDestroyDescriptorPool(device_, descriptor_pool_, nullptr);
    if (descriptor_layout_) vkDestroyDescriptorSetLayout(device_, descriptor_layout_, nullptr);
    if (uniform_) vkDestroyBuffer(device_, uniform_, nullptr);
    if (uniform_memory_) vkFreeMemory(device_, uniform_memory_, nullptr);
    for (const auto framebuffer : framebuffers_)
        if (framebuffer) vkDestroyFramebuffer(device_, framebuffer, nullptr);
    if (pass_) vkDestroyRenderPass(device_, pass_, nullptr);
    if (sampler_) vkDestroySampler(device_, sampler_, nullptr);
    if (cube_view_) vkDestroyImageView(device_, cube_view_, nullptr);
    for (const auto* image : {&color_, &depth_}) {
        for (const auto face : image->faces)
            if (face) vkDestroyImageView(device_, face, nullptr);
        if (image->handle) vkDestroyImage(device_, image->handle, nullptr);
        if (image->memory) vkFreeMemory(device_, image->memory, nullptr);
    }
}

}  // namespace native_scene
