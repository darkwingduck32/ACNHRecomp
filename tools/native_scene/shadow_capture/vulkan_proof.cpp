#include "../snapshot.h"
#include <vulkan/vulkan.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <functional>
#include <iostream>
#include <memory>
#include <span>
#include <stdexcept>
#include <vector>

namespace {

#include "opaque_shadow_spv.h"

constexpr uint32_t extent = 1536;
constexpr VkFormat depth_format = VK_FORMAT_D16_UNORM;
constexpr size_t texels = extent * extent;
constexpr size_t depth_bytes = texels * sizeof(uint16_t);
constexpr uint32_t max_casters = 1500;
using Path = std::filesystem::path;
using Model = std::array<float, 12>;

struct ShadowFrame {
    std::array<float, 12> view;
    std::array<float, 16> projection;
    std::array<float, 4> wave;
    std::array<float, 4> drum;
};
static_assert(sizeof(ShadowFrame) == 144 && sizeof(Model) == 48);

void check(VkResult status, const char* operation) {
    if (status != VK_SUCCESS)
        throw std::runtime_error(std::string(operation) + " returned " + std::to_string(status));
}

template<class T> std::vector<T> read(const Path& path, size_t minimum, size_t maximum) {
    const auto size = std::filesystem::file_size(path);
    if (size % sizeof(T) || size / sizeof(T) < minimum || size / sizeof(T) > maximum)
        throw std::invalid_argument("invalid size for " + path.string());
    std::vector<T> data(size_t(size / sizeof(T)));
    std::ifstream file(path, std::ios::binary);
    if (!file.read(reinterpret_cast<char*>(data.data()), std::streamsize(size)))
        throw std::runtime_error("could not read " + path.string());
    return data;
}

struct Buffer {
    VkBuffer handle{};
    void* data{};
    VkDeviceSize size{};
};

struct Device {
    VkInstance instance{};
    VkPhysicalDevice physical{};
    VkDevice device{};
    VkQueue queue{};
    uint32_t graphics_family{};
    VkDeviceSize uniform_alignment{1};
    std::vector<std::function<void()>> destroy;

    ~Device() {
        if (device) vkDeviceWaitIdle(device);
        for (auto action = destroy.rbegin(); action != destroy.rend(); ++action) (*action)();
        if (device) vkDestroyDevice(device, nullptr);
        if (instance) vkDestroyInstance(instance, nullptr);
    }

    void initialize() {
        VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
        app.pApplicationName = "Native directional shadow proof";
        app.apiVersion = VK_API_VERSION_1_1;
        VkInstanceCreateInfo info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
        info.pApplicationInfo = &app;
        check(vkCreateInstance(&info, nullptr, &instance), "create instance");
        uint32_t count{};
        check(vkEnumeratePhysicalDevices(instance, &count, nullptr), "count physical devices");
        std::vector<VkPhysicalDevice> adapters(count);
        check(vkEnumeratePhysicalDevices(instance, &count, adapters.data()), "enumerate physical devices");
        for (const auto adapter : adapters) {
            vkGetPhysicalDeviceQueueFamilyProperties(adapter, &count, nullptr);
            std::vector<VkQueueFamilyProperties> queues(count);
            vkGetPhysicalDeviceQueueFamilyProperties(adapter, &count, queues.data());
            for (uint32_t family = 0; family < count; ++family) {
                if (!(queues[family].queueFlags & VK_QUEUE_GRAPHICS_BIT)) continue;
                constexpr float priority = 1;
                VkDeviceQueueCreateInfo queue_info{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
                queue_info.queueFamilyIndex = family;
                queue_info.queueCount = 1;
                queue_info.pQueuePriorities = &priority;
                constexpr auto depth_clip = VK_EXT_DEPTH_CLIP_CONTROL_EXTENSION_NAME;
                VkPhysicalDeviceDepthClipControlFeaturesEXT clip{
                    VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DEPTH_CLIP_CONTROL_FEATURES_EXT, nullptr, VK_TRUE};
                VkPhysicalDeviceFeatures features{};
                features.depthClamp = VK_TRUE;
                VkDeviceCreateInfo create{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
                create.pNext = &clip;
                create.queueCreateInfoCount = 1;
                create.pQueueCreateInfos = &queue_info;
                create.enabledExtensionCount = 1;
                create.ppEnabledExtensionNames = &depth_clip;
                create.pEnabledFeatures = &features;
                if (vkCreateDevice(adapter, &create, nullptr, &device) != VK_SUCCESS) continue;
                physical = adapter;
                graphics_family = family;
                vkGetDeviceQueue(device, graphics_family, 0, &queue);
                VkPhysicalDeviceProperties properties{};
                vkGetPhysicalDeviceProperties(physical, &properties);
                uniform_alignment = properties.limits.minUniformBufferOffsetAlignment;
                std::cout << "device=" << properties.deviceName << '\n';
                return;
            }
        }
        throw std::runtime_error("no Vulkan graphics device with depthClamp and VK_EXT_depth_clip_control");
    }

    VkDeviceMemory memory(VkMemoryRequirements requirements, VkMemoryPropertyFlags flags) const {
        VkPhysicalDeviceMemoryProperties properties{};
        vkGetPhysicalDeviceMemoryProperties(physical, &properties);
        for (uint32_t index = 0; index < properties.memoryTypeCount; ++index) {
            if (!(requirements.memoryTypeBits & (1u << index)) ||
                (properties.memoryTypes[index].propertyFlags & flags) != flags) continue;
            VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, requirements.size, index};
            VkDeviceMemory result{};
            check(vkAllocateMemory(device, &allocation, nullptr, &result), "allocate memory");
            return result;
        }
        throw std::runtime_error("no compatible Vulkan memory type");
    }

    template<class Handle, class Info, class Create, class Destroy>
    Handle make(Info info, Create create, Destroy release) {
        Handle handle{};
        check(create(device, &info, nullptr, &handle), "create Vulkan resource");
        destroy.emplace_back([=, this] { release(device, handle, nullptr); });
        return handle;
    }

    Buffer buffer(VkDeviceSize size, VkBufferUsageFlags usage) {
        struct Storage { VkDeviceMemory memory{}; void* data{}; };
        auto storage = std::make_shared<Storage>();
        VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        info.size = size;
        info.usage = usage;
        VkBuffer handle{};
        check(vkCreateBuffer(device, &info, nullptr, &handle), "create buffer");
        destroy.emplace_back([=, this] {
            if (storage->data) vkUnmapMemory(device, storage->memory);
            vkDestroyBuffer(device, handle, nullptr);
            if (storage->memory) vkFreeMemory(device, storage->memory, nullptr);
        });
        VkMemoryRequirements requirements{};
        vkGetBufferMemoryRequirements(device, handle, &requirements);
        storage->memory = memory(requirements, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        check(vkBindBufferMemory(device, handle, storage->memory, 0), "bind buffer memory");
        check(vkMapMemory(device, storage->memory, 0, size, 0, &storage->data), "map buffer");
        return {handle, storage->data, size};
    }

    template<class T> Buffer upload(std::span<const T> data, VkBufferUsageFlags usage) {
        auto result = buffer(data.size_bytes(), usage);
        std::memcpy(result.data, data.data(), data.size_bytes());
        return result;
    }

    VkImage depth_image() {
        VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        info.imageType = VK_IMAGE_TYPE_2D;
        info.format = depth_format;
        info.extent = {extent, extent, 1};
        info.mipLevels = 1;
        info.arrayLayers = 1;
        info.samples = VK_SAMPLE_COUNT_1_BIT;
        info.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
        VkImage image{};
        check(vkCreateImage(device, &info, nullptr, &image), "create D16 image");
        auto storage = std::make_shared<VkDeviceMemory>();
        destroy.emplace_back([=, this] {
            vkDestroyImage(device, image, nullptr);
            if (*storage) vkFreeMemory(device, *storage, nullptr);
        });
        VkMemoryRequirements requirements{};
        vkGetImageMemoryRequirements(device, image, &requirements);
        *storage = memory(requirements, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        check(vkBindImageMemory(device, image, *storage, 0), "bind D16 image memory");
        return image;
    }
};

VkRenderPass render_pass(Device& vk) {
    VkAttachmentDescription depth{};
    depth.format = depth_format;
    depth.samples = VK_SAMPLE_COUNT_1_BIT;
    depth.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    depth.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    depth.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    depth.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    depth.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    depth.finalLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    const VkAttachmentReference reference{0, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    VkSubpassDescription subpass{};
    subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.pDepthStencilAttachment = &reference;
    constexpr auto depth_stages = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    const VkSubpassDependency dependencies[]{
        {VK_SUBPASS_EXTERNAL, 0, VK_PIPELINE_STAGE_TRANSFER_BIT, depth_stages,
         VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, 0},
        {0, VK_SUBPASS_EXTERNAL, depth_stages, VK_PIPELINE_STAGE_TRANSFER_BIT,
         VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT, 0},
    };
    VkRenderPassCreateInfo info{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    info.attachmentCount = 1;
    info.pAttachments = &depth;
    info.subpassCount = 1;
    info.pSubpasses = &subpass;
    info.dependencyCount = uint32_t(std::size(dependencies));
    info.pDependencies = dependencies;
    return vk.make<VkRenderPass>(info, vkCreateRenderPass, vkDestroyRenderPass);
}

VkShaderModule shader(Device& vk, std::span<const uint32_t> spirv) {
    if (spirv.empty() || spirv[0] != 0x07230203)
        throw std::invalid_argument("invalid SPIR-V shader");
    VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    info.codeSize = spirv.size_bytes();
    info.pCode = spirv.data();
    return vk.make<VkShaderModule>(info, vkCreateShaderModule, vkDestroyShaderModule);
}

struct ShaderBindings {
    VkPipelineLayout layout{};
    VkDescriptorSet descriptor{};
};

ShaderBindings bind_uniforms(Device& vk, std::span<const VkDescriptorSetLayoutBinding> bindings,
                             std::span<const VkDescriptorBufferInfo> data) {
    VkDescriptorSetLayoutCreateInfo set_info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    set_info.bindingCount = uint32_t(bindings.size());
    set_info.pBindings = bindings.data();
    const auto set = vk.make<VkDescriptorSetLayout>(set_info, vkCreateDescriptorSetLayout, vkDestroyDescriptorSetLayout);
    VkPipelineLayoutCreateInfo layout_info{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    layout_info.setLayoutCount = 1;
    layout_info.pSetLayouts = &set;
    const auto layout = vk.make<VkPipelineLayout>(layout_info, vkCreatePipelineLayout, vkDestroyPipelineLayout);
    const VkDescriptorPoolSize types[]{{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 4}, {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1}};
    VkDescriptorPoolCreateInfo pool_info{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pool_info.maxSets = 1;
    pool_info.poolSizeCount = uint32_t(std::size(types));
    pool_info.pPoolSizes = types;
    const auto pool = vk.make<VkDescriptorPool>(pool_info, vkCreateDescriptorPool, vkDestroyDescriptorPool);
    VkDescriptorSetAllocateInfo allocate{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    allocate.descriptorPool = pool;
    allocate.descriptorSetCount = 1;
    allocate.pSetLayouts = &set;
    VkDescriptorSet descriptor{};
    check(vkAllocateDescriptorSets(vk.device, &allocate, &descriptor), "allocate shader descriptors");
    std::vector<VkWriteDescriptorSet> writes;
    for (size_t index = 0; index < bindings.size(); ++index)
        writes.push_back({VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, descriptor, bindings[index].binding, 0,
                          1, bindings[index].descriptorType, nullptr, &data[index]});
    vkUpdateDescriptorSets(vk.device, uint32_t(writes.size()), writes.data(), 0, nullptr);
    return {layout, descriptor};
}

VkPipeline pipeline(Device& vk, VkRenderPass pass, ShaderBindings bindings, VkShaderModule vertex, VkShaderModule fragment) {
    const VkPipelineShaderStageCreateInfo stages[]{
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, vertex, "main"},
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fragment, "main"},
    };
    const VkVertexInputBindingDescription streams[]{
        {0, 12, VK_VERTEX_INPUT_RATE_VERTEX}, {1, sizeof(Model), VK_VERTEX_INPUT_RATE_INSTANCE},
    };
    const VkVertexInputAttributeDescription attributes[]{
        {0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0}, {1, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 0},
        {2, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 16}, {3, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 32},
    };
    VkPipelineVertexInputStateCreateInfo inputs{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    inputs.vertexBindingDescriptionCount = fragment ? 1 : 2;
    inputs.pVertexBindingDescriptions = streams;
    inputs.vertexAttributeDescriptionCount = fragment ? 1 : 4;
    inputs.pVertexAttributeDescriptions = attributes;
    VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    const VkViewport viewport{0, float(extent), float(extent), -float(extent), 0, 1};
    const VkRect2D scissor{{0, 0}, {extent, extent}};
    const VkPipelineViewportDepthClipControlCreateInfoEXT clip{
        VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_DEPTH_CLIP_CONTROL_CREATE_INFO_EXT, nullptr, VK_TRUE};
    VkPipelineViewportStateCreateInfo viewport_state{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, &clip};
    viewport_state.viewportCount = viewport_state.scissorCount = 1;
    viewport_state.pViewports = &viewport;
    viewport_state.pScissors = &scissor;
    VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    raster.depthClampEnable = VK_TRUE;
    raster.cullMode = VK_CULL_MODE_BACK_BIT;
    raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    raster.depthBiasEnable = VK_TRUE;
    raster.depthBiasConstantFactor = 30;
    raster.depthBiasSlopeFactor = 3;
    raster.lineWidth = 1;
    VkPipelineMultisampleStateCreateInfo samples{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    samples.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineDepthStencilStateCreateInfo depth{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    depth.depthTestEnable = depth.depthWriteEnable = VK_TRUE;
    depth.depthCompareOp = VK_COMPARE_OP_LESS;
    VkPipelineColorBlendStateCreateInfo color{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    VkGraphicsPipelineCreateInfo info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    info.stageCount = fragment ? 2 : 1;
    info.pStages = stages;
    info.pVertexInputState = &inputs;
    info.pInputAssemblyState = &assembly;
    info.pViewportState = &viewport_state;
    info.pRasterizationState = &raster;
    info.pMultisampleState = &samples;
    info.pDepthStencilState = &depth;
    info.pColorBlendState = &color;
    info.layout = bindings.layout;
    info.renderPass = pass;
    VkPipeline result{};
    check(vkCreateGraphicsPipelines(vk.device, VK_NULL_HANDLE, 1, &info, nullptr, &result), "create depth pipeline");
    vk.destroy.emplace_back([device = vk.device, result] { vkDestroyPipeline(device, result, nullptr); });
    return result;
}

void write_depth(const Path& path, std::span<const uint16_t> depth) {
    std::ofstream file(path, std::ios::binary);
    if (!file.write(reinterpret_cast<const char*>(depth.data()), std::streamsize(depth.size_bytes())))
        throw std::runtime_error("could not write " + path.string());
}

bool run(const Path& fixture, const Path& stock_vertex, const Path& stock_fragment, const Path& output) {
    const auto scene = native_scene::load_snapshot(fixture / "casters.nxs");
    const auto frame = read<ShadowFrame>(fixture / "frame.bin", 1, 1).front();
    if (scene.width != extent || scene.height != extent || scene.meshes.size() != 1 || scene.instances.empty() ||
        scene.instances.size() > max_casters || scene.meshes[0].positions.size() != 4 || scene.meshes[0].indices.size() != 6 ||
        scene.meshes[0].joint_count || !scene.textures.empty())
        throw std::invalid_argument("the proof requires one Base_0 quad and a bounded rigid caster roster");
    const auto finite = [](float value) { return std::isfinite(value); };
    if (!std::ranges::all_of(frame.view, finite) || !std::ranges::all_of(frame.projection, finite) ||
        !std::ranges::all_of(frame.wave, finite) || !std::ranges::all_of(frame.drum, finite))
        throw std::invalid_argument("nonfinite typed shadow frame");
    const auto& mesh = scene.meshes[0];
    std::vector<Model> models;
    for (const auto& instance : scene.instances) models.push_back(instance.model);

    Device vk;
    vk.initialize();
    const auto pass = render_pass(vk);
    const auto image = vk.depth_image();
    VkImageViewCreateInfo view_info{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    view_info.image = image;
    view_info.viewType = VK_IMAGE_VIEW_TYPE_2D;
    view_info.format = depth_format;
    view_info.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
    const auto view = vk.make<VkImageView>(view_info, vkCreateImageView, vkDestroyImageView);
    VkFramebufferCreateInfo framebuffer_info{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
    framebuffer_info.renderPass = pass;
    framebuffer_info.attachmentCount = 1;
    framebuffer_info.pAttachments = &view;
    framebuffer_info.width = framebuffer_info.height = extent;
    framebuffer_info.layers = 1;
    const auto framebuffer = vk.make<VkFramebuffer>(framebuffer_info, vkCreateFramebuffer, vkDestroyFramebuffer);

    const auto vertices = vk.upload(std::span<const std::array<float, 3>>(mesh.positions), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
    const auto indices = vk.upload(std::span<const uint32_t>(mesh.indices), VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
    const auto instances = vk.upload(std::span<const Model>(models), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
    const auto typed = vk.upload(std::span<const ShadowFrame>(&frame, 1), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
    const auto staging = vk.buffer(depth_bytes * 2, VK_BUFFER_USAGE_TRANSFER_DST_BIT);

    // The independent stock shader reads the witnessed Maxwell bank layouts.
    constexpr size_t projection_offset = 0x70;
    constexpr size_t wave_offset = 0x2d0;
    const auto camera_bank = vk.buffer(projection_offset + sizeof frame.projection, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
    const auto drum_bank = vk.buffer(wave_offset + sizeof frame.wave + sizeof frame.drum, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
    const auto support_bank = vk.buffer(2048, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
    const auto stride = (sizeof(Model) + vk.uniform_alignment - 1) / vk.uniform_alignment * vk.uniform_alignment;
    const auto model_bank = vk.buffer(stride * models.size(), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
    std::memset(camera_bank.data, 0, size_t(camera_bank.size));
    std::memset(drum_bank.data, 0, size_t(drum_bank.size));
    std::memset(support_bank.data, 0, size_t(support_bank.size));
    std::memcpy(camera_bank.data, frame.view.data(), sizeof frame.view);
    std::memcpy(static_cast<char*>(camera_bank.data) + projection_offset, frame.projection.data(), sizeof frame.projection);
    std::memcpy(static_cast<char*>(drum_bank.data) + wave_offset, frame.wave.data(), sizeof frame.wave);
    std::memcpy(static_cast<char*>(drum_bank.data) + wave_offset + sizeof frame.wave, frame.drum.data(), sizeof frame.drum);
    for (size_t index = 0; index < models.size(); ++index)
        std::memcpy(static_cast<char*>(model_bank.data) + stride * index, models[index].data(), sizeof(Model));

    constexpr auto ubo = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    constexpr auto dynamic_ubo = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
    constexpr auto vert = VK_SHADER_STAGE_VERTEX_BIT;
    constexpr auto frag = VK_SHADER_STAGE_FRAGMENT_BIT;
    const VkDescriptorSetLayoutBinding native_bindings[]{{0, ubo, 1, vert, nullptr}};
    const VkDescriptorBufferInfo native_uniforms[]{{typed.handle, 0, typed.size}};
    const auto native_set = bind_uniforms(vk, native_bindings, native_uniforms);
    const VkDescriptorSetLayoutBinding stock_bindings[]{
        {0, ubo, 1, vert | frag, nullptr}, {4, ubo, 1, vert, nullptr},
        {5, dynamic_ubo, 1, vert, nullptr}, {9, ubo, 1, vert, nullptr},
    };
    const VkDescriptorBufferInfo stock_uniforms[]{
        {support_bank.handle, 0, support_bank.size}, {camera_bank.handle, 0, camera_bank.size},
        {model_bank.handle, 0, sizeof(Model)}, {drum_bank.handle, 0, drum_bank.size},
    };
    const auto stock_set = bind_uniforms(vk, stock_bindings, stock_uniforms);
    const auto native = pipeline(vk, pass, native_set, shader(vk, opaque_shadow_spv), VK_NULL_HANDLE);
    const auto stock = pipeline(vk, pass, stock_set, shader(vk, read<uint32_t>(stock_vertex, 5, 32768)),
                                shader(vk, read<uint32_t>(stock_fragment, 5, 32768)));

    VkCommandPoolCreateInfo pool_info{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pool_info.queueFamilyIndex = vk.graphics_family;
    const auto pool = vk.make<VkCommandPool>(pool_info, vkCreateCommandPool, vkDestroyCommandPool);
    const VkCommandBufferAllocateInfo allocate{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr, pool,
                                               VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1};
    VkCommandBuffer commands{};
    check(vkAllocateCommandBuffers(vk.device, &allocate, &commands), "allocate command buffer");
    const VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr,
                                         VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    check(vkBeginCommandBuffer(commands, &begin), "begin shadow proof");
    const auto draw_pass = [&](VkPipeline draw, bool oracle) {
        const VkClearValue clear{.depthStencil = {1, 0}};
        const VkRenderPassBeginInfo begin_pass{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, nullptr, pass,
                                               framebuffer, {{0, 0}, {extent, extent}}, 1, &clear};
        vkCmdBeginRenderPass(commands, &begin_pass, VK_SUBPASS_CONTENTS_INLINE);
        vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, draw);
        const VkBuffer streams[]{vertices.handle, instances.handle};
        const VkDeviceSize offsets[]{0, 0};
        vkCmdBindVertexBuffers(commands, 0, oracle ? 1 : 2, streams, offsets);
        vkCmdBindIndexBuffer(commands, indices.handle, 0, VK_INDEX_TYPE_UINT32);
        const auto mesh_indices = uint32_t(mesh.indices.size());
        if (oracle) {
            for (size_t index = 0; index < models.size(); ++index) {
                const uint32_t offset = uint32_t(index * stride);
                vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, stock_set.layout,
                                        0, 1, &stock_set.descriptor, 1, &offset);
                vkCmdDrawIndexed(commands, mesh_indices, 1, 0, 0, 0);
            }
        } else {
            vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, native_set.layout,
                                    0, 1, &native_set.descriptor, 0, nullptr);
            vkCmdDrawIndexed(commands, mesh_indices, uint32_t(models.size()), 0, 0, 0);
        }
        vkCmdEndRenderPass(commands);
        VkBufferImageCopy copy{};
        copy.bufferOffset = oracle ? depth_bytes : 0;
        copy.imageSubresource = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 0, 1};
        copy.imageExtent = {extent, extent, 1};
        vkCmdCopyImageToBuffer(commands, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, staging.handle, 1, &copy);
    };
    draw_pass(native, false);
    draw_pass(stock, true);
    const VkBufferMemoryBarrier readable{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER, nullptr, VK_ACCESS_TRANSFER_WRITE_BIT,
                                          VK_ACCESS_HOST_READ_BIT, VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED,
                                          staging.handle, 0, VK_WHOLE_SIZE};
    vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0,
                         0, nullptr, 1, &readable, 0, nullptr);
    check(vkEndCommandBuffer(commands), "end shadow proof");
    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &commands;
    check(vkQueueSubmit(vk.queue, 1, &submit, VK_NULL_HANDLE), "submit shadow proof");
    check(vkDeviceWaitIdle(vk.device), "wait for D16 readback");

    const auto* pixels = static_cast<const uint16_t*>(staging.data);
    const std::span<const uint16_t> actual(pixels, texels), reference(pixels + texels, texels);
    std::filesystem::create_directories(output);
    write_depth(output / "native.d16", actual);
    write_depth(output / "stock-shader.d16", reference);
    size_t modified = 0, delta = 0, coverage_delta = 0;
    int max_depth_delta = 0;
    for (size_t i = 0; i < texels; ++i) {
        modified += reference[i] != UINT16_MAX;
        coverage_delta += (reference[i] == UINT16_MAX) != (actual[i] == UINT16_MAX);
        const auto error = std::abs(int(reference[i]) - int(actual[i]));
        delta += error != 0;
        max_depth_delta = std::max(max_depth_delta, error);
    }
    std::cout << "native_draws=1 stock_shader_draws=" << models.size() << " extent=" << extent << 'x' << extent
              << " active_texels=" << modified << " different_d16_texels=" << delta
              << " different_coverage_texels=" << coverage_delta << " max_d16_delta=" << max_depth_delta << '\n';
    return modified && !delta;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 5) {
        std::cerr << "usage: native_shadow_proof <fixture> <stock-vertex.spv> <stock-fragment.spv> <output>\n";
        return 2;
    }
    try {
        return run(argv[1], argv[2], argv[3], argv[4]) ? 0 : 1;
    } catch (const std::exception& error) {
        std::cerr << "native_shadow_proof: " << error.what() << '\n';
        return 1;
    }
}
