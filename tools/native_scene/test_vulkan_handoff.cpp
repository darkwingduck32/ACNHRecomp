#include "render_vulkan.h"

#include <array>
#include <cstring>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {

void require(bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

void check(VkResult result, const char* operation) {
    require(result == VK_SUCCESS, operation);
}

struct Host {
    VkInstance instance{};
    native_scene::VulkanDeviceContext context{};
    VkCommandPool commands{};
    VkCommandBuffer copy{};
    VkFence fence{};
    VkBuffer pixels{};
    VkDeviceMemory memory{};

    ~Host() {
        if (context.device) {
            vkDeviceWaitIdle(context.device);
            vkDestroyFence(context.device, fence, nullptr);
            vkDestroyCommandPool(context.device, commands, nullptr);
            vkDestroyBuffer(context.device, pixels, nullptr);
            vkFreeMemory(context.device, memory, nullptr);
            vkDestroyDevice(context.device, nullptr);
        }
        if (instance) vkDestroyInstance(instance, nullptr);
    }

    void open();
    std::array<std::uint8_t, 4> read_center(native_scene::VulkanSceneImage source);
};

constexpr VkExtent2D extent{32, 32};

void Host::open() {
    VkInstanceCreateInfo instance_info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    check(vkCreateInstance(&instance_info, nullptr, &instance), "create host instance");
    std::uint32_t count = 0;
    check(vkEnumeratePhysicalDevices(instance, &count, nullptr), "count host GPUs");
    std::vector<VkPhysicalDevice> devices(count);
    check(vkEnumeratePhysicalDevices(instance, &count, devices.data()), "enumerate host GPUs");
    for (const auto candidate : devices) {
        std::uint32_t size = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(candidate, &size, nullptr);
        std::vector<VkQueueFamilyProperties> families(size);
        vkGetPhysicalDeviceQueueFamilyProperties(candidate, &size, families.data());
        for (std::uint32_t i = 0; i < size; ++i) {
            if (!families[i].queueCount || !(families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT))
                continue;
            context.physical = candidate;
            context.queue_family = i;
            break;
        }
        if (context.physical)
            break;
    }
    require(context.physical != VK_NULL_HANDLE, "no host graphics queue");
    const float priority = 1.0f;
    VkDeviceQueueCreateInfo queue_info{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    queue_info.queueFamilyIndex = context.queue_family;
    queue_info.queueCount = 1;
    queue_info.pQueuePriorities = &priority;
    VkDeviceCreateInfo device_info{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    device_info.queueCreateInfoCount = 1;
    device_info.pQueueCreateInfos = &queue_info;
    check(vkCreateDevice(context.physical, &device_info, nullptr, &context.device), "create host device");
    vkGetDeviceQueue(context.device, context.queue_family, 0, &context.queue);

    VkCommandPoolCreateInfo pool_info{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pool_info.queueFamilyIndex = context.queue_family;
    check(vkCreateCommandPool(context.device, &pool_info, nullptr, &commands), "create host command pool");
    VkCommandBufferAllocateInfo alloc_info{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    alloc_info.commandPool = commands;
    alloc_info.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    alloc_info.commandBufferCount = 1;
    check(vkAllocateCommandBuffers(context.device, &alloc_info, &copy), "allocate host command buffer");
    VkFenceCreateInfo fence_info{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    check(vkCreateFence(context.device, &fence_info, nullptr, &fence), "create host fence");

    VkBufferCreateInfo buffer_info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    buffer_info.size = extent.width * extent.height * 4;
    buffer_info.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    check(vkCreateBuffer(context.device, &buffer_info, nullptr, &pixels), "create host pixel buffer");
    VkMemoryRequirements requirements{};
    vkGetBufferMemoryRequirements(context.device, pixels, &requirements);
    VkPhysicalDeviceMemoryProperties types{};
    vkGetPhysicalDeviceMemoryProperties(context.physical, &types);
    constexpr auto flags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    for (std::uint32_t i = 0; i < types.memoryTypeCount; ++i) {
        if ((requirements.memoryTypeBits & (1u << i)) && (types.memoryTypes[i].propertyFlags & flags) == flags) {
            VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
            alloc.allocationSize = requirements.size;
            alloc.memoryTypeIndex = i;
            check(vkAllocateMemory(context.device, &alloc, nullptr, &memory), "allocate host pixel memory");
            break;
        }
    }
    require(memory != VK_NULL_HANDLE, "no coherent host pixel memory");
    check(vkBindBufferMemory(context.device, pixels, memory, 0), "bind host pixel memory");
}

std::array<std::uint8_t, 4> Host::read_center(native_scene::VulkanSceneImage source) {
    require(source.image != VK_NULL_HANDLE && source.extent.width == extent.width &&
                source.extent.height == extent.height && source.format == VK_FORMAT_R8G8B8A8_UNORM &&
                source.layout == VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            "unexpected native image handoff");
    check(vkResetCommandPool(context.device, commands, 0), "reset caller command pool");
    check(vkResetFences(context.device, 1, &fence), "reset caller fence");
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    check(vkBeginCommandBuffer(copy, &begin), "begin caller copy");
    VkBufferImageCopy region{};
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageExtent = {extent.width, extent.height, 1};
    vkCmdCopyImageToBuffer(copy, source.image, source.layout, pixels, 1, &region);
    VkBufferMemoryBarrier host_visibility{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};
    host_visibility.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    host_visibility.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    host_visibility.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    host_visibility.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    host_visibility.buffer = pixels;
    host_visibility.size = VK_WHOLE_SIZE;
    vkCmdPipelineBarrier(copy, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
                         0, 0, nullptr, 1, &host_visibility, 0, nullptr);
    check(vkEndCommandBuffer(copy), "finish caller copy");
    VkSubmitInfo submission{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submission.commandBufferCount = 1;
    submission.pCommandBuffers = &copy;
    check(vkQueueSubmit(context.queue, 1, &submission, fence), "submit caller copy");
    check(vkWaitForFences(context.device, 1, &fence, VK_TRUE, UINT64_MAX), "wait for caller copy");

    void* mapped = nullptr;
    check(vkMapMemory(context.device, memory, 0, VK_WHOLE_SIZE, 0, &mapped), "map caller pixels");
    constexpr std::size_t center = (extent.width * (extent.height / 2) + extent.width / 2) * 4;
    std::array<std::uint8_t, 4> result{};
    std::memcpy(result.data(), static_cast<const std::uint8_t*>(mapped) + center, result.size());
    vkUnmapMemory(context.device, memory);
    return result;
}

void run() {
    Host host;
    host.open();
    const std::array<native_scene::Mesh, 1> meshes{{
        {{{-.75f, -.75f, 0}, {.75f, -.75f, 0}, {0, .75f, 0}}, {0, 1, 2}},
    }};
    constexpr std::array<float, 16> camera{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    const std::array<native_scene::Instance, 1> instances{{
        {0, {1, 0, 0, 1}, {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, .5f}},
    }};
    const std::array textures{native_scene::Texture{1, 1, {0, 255, 0, 255}}};
    const std::array hud{native_scene::Sprite{0, {0, 0, 1, 1}, {0, 0, 1, 1}, {1, 1, 1, 1}}};
    bool timestamp_available = false;
    for (bool queue_ordered : {false, true}) {
        native_scene::OffscreenRenderer renderer(host.context, extent.width, extent.height, meshes, textures,
                                                 {.read_pixels = false, .queue_ordered = queue_ordered,
                                                  .shadows = queue_ordered});
        require(!renderer.completed_gpu_render_ms(), "renderer reported a GPU timestamp before drawing");
        const auto first = renderer.render(camera, instances);
        if (!queue_ordered) timestamp_available = first.report.gpu_render_ms.has_value();
        require(first.rgba.empty() && first.report.draws == 1, "handoff read pixels on the renderer");
        require(!queue_ordered || !first.report.gpu_render_ms, "handoff measured an unfinished GPU timestamp");
        require(host.read_center(renderer.gpu_image()) == std::array<std::uint8_t, 4>{255, 0, 0, 255},
                "caller could not read native geometry");
        const auto gpu = renderer.completed_gpu_render_ms();
        require(gpu.has_value() == timestamp_available && (!gpu || *gpu >= 0),
                "completed GPU timestamps differ between synchronous and queue-ordered rendering");
        renderer.render(camera, instances, std::nullopt, {}, std::nullopt, hud);
        const auto full = host.read_center(renderer.gpu_image());
        const auto covered = renderer.render_opaque_hud(hud);
        require(covered.draws == 0 && covered.shadow_draws == 0 && covered.sprite_draws == 1 &&
                    full == std::array<std::uint8_t, 4>{0, 255, 0, 255} && host.read_center(renderer.gpu_image()) == full,
                "covered viewer changed its image or submitted world draws");
        renderer.render(camera, instances);
        require(host.read_center(renderer.gpu_image()) == std::array<std::uint8_t, 4>{255, 0, 0, 255},
                "world did not resume after the opaque HUD");
        const auto clear = renderer.render(camera, {});
        require(clear.rgba.empty() && clear.report.draws == 0 &&
                    host.read_center(renderer.gpu_image()) == std::array<std::uint8_t, 4>{0, 0, 0, 255},
                "caller could not read the next native frame");
    }
    check(vkResetFences(host.context.device, 1, &host.fence), "renderer freed the caller device");
}

}  // namespace

int main() {
    try {
        run();
        std::cout << "Caller Vulkan device received world and opaque HUD color images\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
