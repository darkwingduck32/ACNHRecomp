#include <vulkan/vulkan.h>

#include <array>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

#include "world_ao_frag.h"
#include "world_ao_vert.h"

namespace {

constexpr uint32_t extent = 386;
constexpr VkFormat formats[]{VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_D32_SFLOAT};
constexpr VkImageAspectFlags aspects[]{VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_ASPECT_DEPTH_BIT};
constexpr VkDeviceSize color_bytes = extent * extent * 8;
constexpr VkDeviceSize depth_bytes = extent * extent * 4;
using Path = std::filesystem::path;

void check(VkResult status, const char* operation) {
    if (status != VK_SUCCESS)
        throw std::runtime_error(std::string(operation) + " returned " + std::to_string(status));
}

std::vector<char> read(const Path& path, uintmax_t minimum, uintmax_t maximum) {
    const auto size = std::filesystem::file_size(path);
    if (size < minimum || size > maximum) throw std::runtime_error("Invalid size for " + path.string());
    std::vector<char> bytes(static_cast<size_t>(size));
    std::ifstream file(path, std::ios::binary);
    if (!file.read(bytes.data(), static_cast<std::streamsize>(size)))
        throw std::runtime_error("Cannot read " + path.string());
    return bytes;
}

struct Vulkan {
    VkInstance instance{};
    VkPhysicalDevice physical{};
    VkDevice device{};
    VkQueue queue{};
    uint32_t family{};
    std::vector<std::function<void()>> destroy;

    ~Vulkan() {
        if (device) vkDeviceWaitIdle(device);
        for (auto entry = destroy.rbegin(); entry != destroy.rend(); ++entry) (*entry)();
        if (device) vkDestroyDevice(device, nullptr);
        if (instance) vkDestroyInstance(instance, nullptr);
    }

    void start() {
        VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
        app.pApplicationName = "World AO proof";
        app.apiVersion = VK_API_VERSION_1_0;
        VkInstanceCreateInfo create{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
        create.pApplicationInfo = &app;
        check(vkCreateInstance(&create, nullptr, &instance), "vkCreateInstance");
        uint32_t count{};
        check(vkEnumeratePhysicalDevices(instance, &count, nullptr), "vkEnumeratePhysicalDevices");
        std::vector<VkPhysicalDevice> devices(count);
        check(vkEnumeratePhysicalDevices(instance, &count, devices.data()), "vkEnumeratePhysicalDevices");
        for (const auto candidate : devices) {
            vkGetPhysicalDeviceQueueFamilyProperties(candidate, &count, nullptr);
            std::vector<VkQueueFamilyProperties> queues(count);
            vkGetPhysicalDeviceQueueFamilyProperties(candidate, &count, queues.data());
            for (uint32_t index = 0; index < count; ++index) {
                if (!(queues[index].queueFlags & VK_QUEUE_GRAPHICS_BIT)) continue;
                physical = candidate;
                family = index;
                break;
            }
            if (physical) break;
        }
        if (!physical) throw std::runtime_error("No Vulkan graphics device");
        constexpr float priority = 1;
        VkDeviceQueueCreateInfo queue_info{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
        queue_info.queueFamilyIndex = family;
        queue_info.queueCount = 1;
        queue_info.pQueuePriorities = &priority;
        VkDeviceCreateInfo device_info{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
        device_info.queueCreateInfoCount = 1;
        device_info.pQueueCreateInfos = &queue_info;
        check(vkCreateDevice(physical, &device_info, nullptr, &device), "vkCreateDevice");
        vkGetDeviceQueue(device, family, 0, &queue);
    }

    VkDeviceMemory memory(VkMemoryRequirements requirements, VkMemoryPropertyFlags flags) const {
        VkPhysicalDeviceMemoryProperties properties{};
        vkGetPhysicalDeviceMemoryProperties(physical, &properties);
        for (uint32_t index = 0; index < properties.memoryTypeCount; ++index) {
            if (!(requirements.memoryTypeBits & (1u << index)) ||
                (properties.memoryTypes[index].propertyFlags & flags) != flags) continue;
            VkMemoryAllocateInfo info{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, requirements.size, index};
            VkDeviceMemory result{};
            check(vkAllocateMemory(device, &info, nullptr, &result), "vkAllocateMemory");
            return result;
        }
        throw std::runtime_error("No compatible Vulkan memory type");
    }

    template<class Handle, class Info, class Create, class Destroy>
    Handle create(Info info, Create creator, Destroy destructor, const char* name) {
        Handle handle{};
        check(creator(device, &info, nullptr, &handle), name);
        destroy.emplace_back([=, this] { destructor(device, handle, nullptr); });
        return handle;
    }

    template<class Handle, class Destroy>
    std::shared_ptr<VkDeviceMemory> retain_storage(Handle handle, Destroy destructor) {
        auto owner = std::make_shared<VkDeviceMemory>();
        destroy.emplace_back([=, this] {
            destructor(device, handle, nullptr);
            if (*owner) vkFreeMemory(device, *owner, nullptr);
        });
        return owner;
    }

    struct Buffer { VkBuffer buffer; VkDeviceMemory memory; };
    Buffer buffer(VkDeviceSize size, VkBufferUsageFlags usage, std::span<const char> initial = {}) {
        VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        info.size = size;
        info.usage = usage;
        VkBuffer result{};
        check(vkCreateBuffer(device, &info, nullptr, &result), "vkCreateBuffer");
        auto owner = retain_storage(result, vkDestroyBuffer);
        VkMemoryRequirements requirements{};
        vkGetBufferMemoryRequirements(device, result, &requirements);
        *owner = memory(requirements, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        check(vkBindBufferMemory(device, result, *owner, 0), "vkBindBufferMemory");
        if (!initial.empty()) {
            void* mapped{};
            check(vkMapMemory(device, *owner, 0, size, 0, &mapped), "vkMapMemory");
            std::memcpy(mapped, initial.data(), initial.size());
            vkUnmapMemory(device, *owner);
        }
        return {result, *owner};
    }

    struct Attachment { VkImage image; VkImageView view; };
    Attachment attachment(size_t index) {
        VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        info.imageType = VK_IMAGE_TYPE_2D;
        info.format = formats[index];
        info.extent = {extent, extent, 1};
        info.mipLevels = info.arrayLayers = 1;
        info.samples = VK_SAMPLE_COUNT_1_BIT;
        info.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                     (index ? VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT : VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);
        VkImage image{};
        check(vkCreateImage(device, &info, nullptr, &image), "vkCreateImage");
        auto owner = retain_storage(image, vkDestroyImage);
        VkMemoryRequirements requirements{};
        vkGetImageMemoryRequirements(device, image, &requirements);
        *owner = memory(requirements, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        check(vkBindImageMemory(device, image, *owner, 0), "vkBindImageMemory");
        VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        view.image = image;
        view.viewType = VK_IMAGE_VIEW_TYPE_2D;
        view.format = formats[index];
        view.subresourceRange = {aspects[index], 0, 1, 0, 1};
        return {image, create<VkImageView>(view, vkCreateImageView, vkDestroyImageView, "vkCreateImageView")};
    }

    void save(const Path& path, Buffer buffer, VkDeviceSize size) const {
        std::ofstream file(path, std::ios::binary);
        void* mapped{};
        check(vkMapMemory(device, buffer.memory, 0, size, 0, &mapped), "vkMapMemory readback");
        file.write(static_cast<const char*>(mapped), static_cast<std::streamsize>(size));
        vkUnmapMemory(device, buffer.memory);
        if (!file) throw std::runtime_error("Cannot write " + path.string());
    }
};

VkRenderPass render_pass(Vulkan& vk) {
    VkAttachmentDescription attachments[2]{};
    for (size_t index = 0; index < 2; ++index) {
        auto& plane = attachments[index];
        plane.format = formats[index];
        plane.samples = VK_SAMPLE_COUNT_1_BIT;
        plane.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        plane.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        plane.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        plane.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        plane.finalLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    }
    const VkAttachmentReference color{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    const VkAttachmentReference depth{1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    VkSubpassDescription subpass{};
    subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.colorAttachmentCount = 1;
    subpass.pColorAttachments = &color;
    subpass.pDepthStencilAttachment = &depth;
    const VkSubpassDependency copy{0, VK_SUBPASS_EXTERNAL, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
        VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
        VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
        VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT, 0};
    VkRenderPassCreateInfo info{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    info.attachmentCount = 2;
    info.pAttachments = attachments;
    info.subpassCount = 1;
    info.pSubpasses = &subpass;
    info.dependencyCount = 1;
    info.pDependencies = &copy;
    return vk.create<VkRenderPass>(info, vkCreateRenderPass, vkDestroyRenderPass, "vkCreateRenderPass");
}

VkPipeline pipeline(Vulkan& vk, VkRenderPass pass, VkPipelineLayout layout) {
    const auto shader = [&](std::span<const uint32_t> data) {
        VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        info.codeSize = data.size_bytes();
        info.pCode = data.data();
        return vk.create<VkShaderModule>(info, vkCreateShaderModule, vkDestroyShaderModule, "vkCreateShaderModule");
    };
    const VkPipelineShaderStageCreateInfo stages[]{
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT,
         shader(world_ao_vert), "main"},
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT,
         shader(world_ao_frag), "main"},
    };
    const VkVertexInputBindingDescription bindings[]{
        {0, 12, VK_VERTEX_INPUT_RATE_VERTEX}, {1, 48, VK_VERTEX_INPUT_RATE_INSTANCE}};
    const VkVertexInputAttributeDescription attributes[]{
        {0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0}, {1, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 0},
        {2, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 16}, {3, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 32}};
    const VkPipelineVertexInputStateCreateInfo input{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
        nullptr, 0, 2, bindings, 4, attributes};
    const VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
        nullptr, 0, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
    const VkViewport viewport{0, 0, extent, extent, 0, 1};
    const VkRect2D scissor{{0, 0}, {extent, extent}};
    const VkPipelineViewportStateCreateInfo framing{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
        nullptr, 0, 1, &viewport, 1, &scissor};
    VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    raster.cullMode = VK_CULL_MODE_BACK_BIT;
    raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    raster.lineWidth = 1;
    VkPipelineMultisampleStateCreateInfo samples{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    samples.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineDepthStencilStateCreateInfo depth{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    depth.depthTestEnable = depth.depthWriteEnable = VK_TRUE;
    depth.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
    VkPipelineColorBlendAttachmentState channel{};
    channel.colorWriteMask = VK_COLOR_COMPONENT_R_BIT;
    VkPipelineColorBlendStateCreateInfo output{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    output.attachmentCount = 1;
    output.pAttachments = &channel;
    VkGraphicsPipelineCreateInfo info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    info.stageCount = 2;
    info.pStages = stages;
    info.pVertexInputState = &input;
    info.pInputAssemblyState = &assembly;
    info.pViewportState = &framing;
    info.pRasterizationState = &raster;
    info.pMultisampleState = &samples;
    info.pDepthStencilState = &depth;
    info.pColorBlendState = &output;
    info.layout = layout;
    info.renderPass = pass;
    VkPipeline result{};
    check(vkCreateGraphicsPipelines(vk.device, VK_NULL_HANDLE, 1, &info, nullptr, &result), "vkCreateGraphicsPipelines");
    vk.destroy.emplace_back([device = vk.device, result] { vkDestroyPipeline(device, result, nullptr); });
    return result;
}

void run(const Path& fixture) {
    const auto positions = read(fixture / "positions.f32", 48, 48);
    const auto indices = read(fixture / "indices.u16", 12, 12);
    const auto models = read(fixture / "model.f32", 48, 48 * 4096);
    const auto parameters = read(fixture / "parameters.ubo", 144, 144);
    if (models.size() % 48) throw std::runtime_error("Invalid model matrix count");
    std::array<uint16_t, 6> index_values{};
    std::memcpy(index_values.data(), indices.data(), indices.size());
    for (auto value : index_values)
        if (value >= 4) throw std::runtime_error("Invalid Base_0 index");

    Vulkan vk;
    vk.start();
    auto position = vk.buffer(positions.size(), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, positions);
    auto index = vk.buffer(indices.size(), VK_BUFFER_USAGE_INDEX_BUFFER_BIT, indices);
    auto model = vk.buffer(models.size(), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, models);
    auto uniform = vk.buffer(parameters.size(), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, parameters);
    const auto color = vk.attachment(0);
    const auto depth = vk.attachment(1);
    const auto color_output = vk.buffer(color_bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    const auto depth_output = vk.buffer(depth_bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT);

    const VkDescriptorSetLayoutBinding binding{0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1,
        VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    const VkDescriptorSetLayoutCreateInfo set_info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        nullptr, 0, 1, &binding};
    const auto set_layout = vk.create<VkDescriptorSetLayout>(set_info, vkCreateDescriptorSetLayout,
        vkDestroyDescriptorSetLayout, "vkCreateDescriptorSetLayout");
    const VkDescriptorPoolSize pool_size{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1};
    const VkDescriptorPoolCreateInfo pool_info{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        nullptr, 0, 1, 1, &pool_size};
    const auto pool = vk.create<VkDescriptorPool>(pool_info, vkCreateDescriptorPool, vkDestroyDescriptorPool,
        "vkCreateDescriptorPool");
    const VkDescriptorSetAllocateInfo allocate_set{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        nullptr, pool, 1, &set_layout};
    VkDescriptorSet descriptor{};
    check(vkAllocateDescriptorSets(vk.device, &allocate_set, &descriptor), "vkAllocateDescriptorSets");
    const VkDescriptorBufferInfo buffer_info{uniform.buffer, 0, parameters.size()};
    VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    write.dstSet = descriptor;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    write.pBufferInfo = &buffer_info;
    vkUpdateDescriptorSets(vk.device, 1, &write, 0, nullptr);
    const VkPipelineLayoutCreateInfo layout_info{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        nullptr, 0, 1, &set_layout};
    const auto layout = vk.create<VkPipelineLayout>(layout_info, vkCreatePipelineLayout, vkDestroyPipelineLayout,
        "vkCreatePipelineLayout");
    const auto pass = render_pass(vk);
    const auto draw = pipeline(vk, pass, layout);
    const VkImageView views[]{color.view, depth.view};
    const VkFramebufferCreateInfo framebuffer_info{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
        nullptr, 0, pass, 2, views, extent, extent, 1};
    const auto framebuffer = vk.create<VkFramebuffer>(framebuffer_info, vkCreateFramebuffer,
        vkDestroyFramebuffer, "vkCreateFramebuffer");

    const VkCommandPoolCreateInfo commands{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr, 0, vk.family};
    const auto command_pool = vk.create<VkCommandPool>(commands, vkCreateCommandPool, vkDestroyCommandPool,
        "vkCreateCommandPool");
    const VkCommandBufferAllocateInfo command_info{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        nullptr, command_pool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1};
    VkCommandBuffer command{};
    check(vkAllocateCommandBuffers(vk.device, &command_info, &command), "vkAllocateCommandBuffers");
    const VkCommandBufferBeginInfo start{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    check(vkBeginCommandBuffer(command, &start), "vkBeginCommandBuffer");
    VkClearValue clear[2]{};
    clear[1].depthStencil.depth = 1;
    const VkRenderPassBeginInfo begin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, nullptr, pass, framebuffer,
        {{0, 0}, {extent, extent}}, 2, clear};
    vkCmdBeginRenderPass(command, &begin, VK_SUBPASS_CONTENTS_INLINE);
    vkCmdBindPipeline(command, VK_PIPELINE_BIND_POINT_GRAPHICS, draw);
    vkCmdBindDescriptorSets(command, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &descriptor, 0, nullptr);
    const VkBuffer data[]{position.buffer, model.buffer};
    constexpr VkDeviceSize offsets[]{0, 0};
    vkCmdBindVertexBuffers(command, 0, 2, data, offsets);
    vkCmdBindIndexBuffer(command, index.buffer, 0, VK_INDEX_TYPE_UINT16);
    vkCmdDrawIndexed(command, 6, static_cast<uint32_t>(models.size() / 48), 0, 0, 0);
    vkCmdEndRenderPass(command);
    VkBufferImageCopy copy{};
    copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    copy.imageExtent = {extent, extent, 1};
    vkCmdCopyImageToBuffer(command, color.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, color_output.buffer, 1, &copy);
    copy.imageSubresource.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
    vkCmdCopyImageToBuffer(command, depth.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, depth_output.buffer, 1, &copy);
    check(vkEndCommandBuffer(command), "vkEndCommandBuffer");
    const VkFenceCreateInfo fence_info{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    const auto fence = vk.create<VkFence>(fence_info, vkCreateFence, vkDestroyFence, "vkCreateFence");
    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &command;
    check(vkQueueSubmit(vk.queue, 1, &submit, fence), "vkQueueSubmit");
    check(vkWaitForFences(vk.device, 1, &fence, VK_TRUE, 5'000'000'000ull), "vkWaitForFences");
    vk.save(fixture / "vulkan-height.rgba16f", color_output, color_bytes);
    vk.save(fixture / "vulkan-depth.d32", depth_output, depth_bytes);
    std::cout << models.size() / 48 << " Base_0 instances in one Vulkan draw\n";
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "Usage: native_world_ao <fixture-folder>\n";
        return 1;
    }
    try {
        run(argv[1]);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
