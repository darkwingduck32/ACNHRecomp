#include "viewer_furniture.h"
#include "viewer_home_room_probe_assets.h"
#include "viewer_room_probe_assets.h"
#include "viewer_minimap.h"
#include "viewer_terrain.h"
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define VK_USE_PLATFORM_WIN32_KHR
#include <windows.h>
#include "live_channel.h"
#include "render_vulkan.h"
#include "hud_capture/bell_runtime_atlas.h"
#include "hud_capture/map_facility_atlas.h"
#include "scene_status.h"
#include "sky_capture/park_probe_terrain_state.h"
#include "viewer_clock.h"
#include "viewer_album_capture.h"
#include "viewer_passport_photo.h"
#include "viewer_diy_thumbnails.h"
#include "viewer_input.h"
#include "viewer_playback.h"
#include "viewer_texture_staging.h"
#include "viewer_status_card.h"
#include "windows_catalog.h"

#include <algorithm>
#include <cwchar>
#include <filesystem>
#include <fstream>
#include <future>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <syncstream>
#include <utility>
#include <vector>

namespace {
using namespace native_scene;
constexpr VkFormat scene_format = VK_FORMAT_R8G8B8A8_UNORM;
constexpr auto window_class = L"NativeSceneViewerWindow";
constexpr auto usage = "usage: native_scene_viewer <catalog.nxs> [--stream <frames.nxf> | --follow <channel> [--input] "
    "[--reflection-probe] [--park-surfaces] [--game-assets <romfs> [--live-minimap] [--live-shoreline] [--live-terrain <manifest>] [--live-world-models <manifest>]] "
    "[--camera-trace <file>] [--deadline-trace <file> [--present-stages <file>]]] [--frames N] [--frustum-cull] [--shadows [--material-shadows]]\n";

// The source's Windows monotonic clock uses the same system-wide QPC epoch.
uint64_t performance_counter_ns() {
    static const auto frequency = [] {
        LARGE_INTEGER result{};
        QueryPerformanceFrequency(&result);
        return uint64_t(result.QuadPart);
    }();
    LARGE_INTEGER stamp{};
    QueryPerformanceCounter(&stamp);
    const auto ticks = uint64_t(stamp.QuadPart);
    return ticks / frequency * 1'000'000'000 + ticks % frequency * 1'000'000'000 / frequency;
}

void check(VkResult result, const char* operation) {
    if (result != VK_SUCCESS)
        throw std::runtime_error(std::string(operation) + " returned " + std::to_string(result));
}

bool has_extension(const std::vector<VkExtensionProperties>& extensions, const char* name) {
    return std::ranges::any_of(extensions, [name](const auto& extension) {
        return std::string_view(extension.extensionName) == name;
    });
}

class Window {
public:
    Window(std::uint32_t width, std::uint32_t height, viewer_input::Writer* input) : input_(input) {
        WNDCLASSW wc{};
        wc.lpfnWndProc = receive;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
        wc.lpszClassName = window_class;
        if (!RegisterClassW(&wc))
            throw std::runtime_error("RegisterClassW failed");
        const double scale = std::min({1.0, 1280.0 / width, 900.0 / height});
        RECT bounds{0, 0, std::max(1L, LONG(width * scale)), std::max(1L, LONG(height * scale))};
        AdjustWindowRect(&bounds, WS_OVERLAPPEDWINDOW, FALSE);
        handle = CreateWindowExW(0, window_class, L"Native Scene Viewer", WS_OVERLAPPEDWINDOW,
                                 CW_USEDEFAULT, CW_USEDEFAULT, bounds.right - bounds.left,
                                 bounds.bottom - bounds.top, nullptr, nullptr, wc.hInstance, this);
        if (!handle)
            throw std::runtime_error("CreateWindowExW failed");
        ShowWindow(handle, SW_SHOWNORMAL);
    }
    ~Window() { DestroyWindow(handle); }
    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;

    void pump() {
        MSG message{};
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            if (message.message == WM_QUIT)
                closed = true;
            else {
                TranslateMessage(&message);
                DispatchMessageW(&message);
            }
        }
    }

    VkExtent2D client_extent() const {
        RECT bounds{};
        if (IsIconic(handle) || !GetClientRect(handle, &bounds))
            return {};
        return {std::uint32_t(bounds.right), std::uint32_t(bounds.bottom)};
    }

    HWND handle{};
    bool closed{};
    bool resized{true};

private:
    viewer_input::Writer* input_;

    static LRESULT CALLBACK receive(HWND handle, UINT message, WPARAM wparam, LPARAM lparam) {
        if (message == WM_NCCREATE) {
            const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lparam);
            SetWindowLongPtrW(handle, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
        }
        auto* window = reinterpret_cast<Window*>(GetWindowLongPtrW(handle, GWLP_USERDATA));
        if (window && (message == WM_CLOSE || (message == WM_KEYDOWN && wparam == VK_ESCAPE &&
            (!window->input_ || !window->input_->editing())))) {
            // Keep the HWND alive while the presenter drains and destroys the surface.
            if (window->input_) window->input_->clear();
            window->closed = true;
            return 0;
        }
        if (window && window->input_) {
            if (message == WM_KILLFOCUS || (message == WM_ACTIVATEAPP && !wparam)) window->input_->clear();
            const bool down = message == WM_KEYDOWN || (window->input_->editing() && message == WM_SYSKEYDOWN);
            const bool up = message == WM_KEYUP || (window->input_->editing() && message == WM_SYSKEYUP);
            if ((down || up) && window->input_->key(wparam, down, lparam))
                return 0;
        }
        if (window && message == WM_SIZE)
            window->resized = true;
        return DefWindowProcW(handle, message, wparam, lparam);
    }
};

struct SurfaceSpec {
    VkSurfaceCapabilitiesKHR capabilities;
    VkSurfaceFormatKHR format;
};

struct PresentStages {
    uint64_t begin, previous_frame_ready, image_acquired, render_submitted, transfer_submitted, present_queued;
};

class Presenter {
public:
    Presenter() = default;
    ~Presenter() {
        if (context.device) {
            vkDeviceWaitIdle(context.device);
            if (album) album->finish_transfer();
            album.reset();
            wait_presentation();
            release_swapchain();
            if (finished) vkDestroyFence(context.device, finished, nullptr);
            if (acquired) vkDestroySemaphore(context.device, acquired, nullptr);
            if (pool) vkDestroyCommandPool(context.device, pool, nullptr);
            vkDestroyDevice(context.device, nullptr);
        }
        if (surface) vkDestroySurfaceKHR(instance, surface, nullptr);
        if (instance) vkDestroyInstance(instance, nullptr);
    }
    Presenter(const Presenter&) = delete;
    Presenter& operator=(const Presenter&) = delete;

    void initialize(HWND handle, VkExtent2D render_extent, bool bc_compression);
    bool rebuild(VkExtent2D client);
    bool frame(OffscreenRenderer& renderer, const RenderFrameInput& input, bool& rebuild_needed,
               PresentStages* stages = nullptr, bool world_covered = false);
    void wait_transfer() {
        check(vkWaitForFences(context.device, 1, &finished, VK_TRUE, UINT64_MAX), "transfer wait");
        if (album) album->finish_transfer();
    }
    bool transfer_ready() const {
        return submitted && vkWaitForFences(context.device, 1, &finished, VK_TRUE, 0) == VK_SUCCESS;
    }
    void drain() {
        check(vkDeviceWaitIdle(context.device), "vkDeviceWaitIdle");
        if (album) album->finish_transfer();
        check(wait_presentation(), "present fence wait");
    }
    VulkanDeviceContext context{};
    std::optional<LiveAlbumCapture> album;
    std::uint64_t geometry_draws{};
    std::uint64_t shadow_draws{}, shadow_frames{};
    std::uint64_t material_shadow_park_draws{}, material_shadow_terrain_draws{};
    std::uint64_t shadow_only_draws{}, shadow_triangles{};
    std::uint64_t shadow_projection_refits{};
    std::uint64_t culled_shadow_casters{};
    std::uint64_t culled_instances{};

private:
    std::optional<SurfaceSpec> query_surface(VkPhysicalDevice physical) const;
    void release_swapchain();
    VkResult wait_presentation();
    void record(VulkanSceneImage image, std::uint32_t index, uint64_t source_frame);

    VkInstance instance{};
    VkSurfaceKHR surface{};
    VkSwapchainKHR swapchain{};
    VkCommandPool pool{};
    VkCommandBuffer commands{};
    VkSemaphore acquired{};
    VkFence finished{};
    VkExtent2D extent{};
    VkFormat format{};
    VkFilter filter{VK_FILTER_NEAREST};
    bool submitted{};
    bool track_present{};
    bool reported_sky_tone{};
    struct Image {
        VkImage handle{};
        VkSemaphore presentable{};
        VkFence presented{};
        bool pending_present{};
        bool initialized{};
    };
    std::vector<Image> images;
};

std::optional<SurfaceSpec> Presenter::query_surface(VkPhysicalDevice physical) const {
    SurfaceSpec spec{};
    check(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physical, surface, &spec.capabilities), "surface capabilities");
    if (!(spec.capabilities.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_DST_BIT))
        return std::nullopt;
    std::uint32_t count{};
    check(vkGetPhysicalDeviceSurfaceFormatsKHR(physical, surface, &count, nullptr), "surface format count");
    if (!count) return std::nullopt;
    std::vector<VkSurfaceFormatKHR> formats(count);
    auto result = vkGetPhysicalDeviceSurfaceFormatsKHR(physical, surface, &count, formats.data());
    if (result == VK_INCOMPLETE) return std::nullopt;
    check(result, "surface formats");
    formats.resize(count);
    // The scene image is display-encoded RGBA. Prefer UNORM with an sRGB
    // presentation colorspace to avoid a second transfer curve.
    for (auto wanted : {scene_format, VK_FORMAT_B8G8R8A8_UNORM}) {
        VkFormatProperties properties{};
        vkGetPhysicalDeviceFormatProperties(physical, wanted, &properties);
        if (!(properties.optimalTilingFeatures & VK_FORMAT_FEATURE_BLIT_DST_BIT))
            continue;
        for (const auto& candidate : formats) {
            if ((candidate.format == wanted || candidate.format == VK_FORMAT_UNDEFINED) &&
                candidate.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
                spec.format = {wanted, candidate.colorSpace};
                return spec;
            }
        }
    }
    return std::nullopt;
}

void Presenter::initialize(HWND handle, VkExtent2D render_extent, bool requires_bc5) {
    std::vector<const char*> instance_extensions{VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_WIN32_SURFACE_EXTENSION_NAME};
    constexpr std::array surface_maintenance{VK_KHR_SURFACE_MAINTENANCE_1_EXTENSION_NAME,
                                            VK_EXT_SURFACE_MAINTENANCE_1_EXTENSION_NAME};
    constexpr std::array swapchain_maintenance{VK_KHR_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME,
                                               VK_EXT_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME};
    std::array<bool, 2> enabled_surface{};
    const auto loader = GetModuleHandleW(L"vulkan-1.dll");
    const auto instance_proc = reinterpret_cast<PFN_vkGetInstanceProcAddr>(GetProcAddress(loader, "vkGetInstanceProcAddr"));
    if (instance_proc) {
        const auto enumerate = reinterpret_cast<PFN_vkEnumerateInstanceExtensionProperties>(
            instance_proc({}, "vkEnumerateInstanceExtensionProperties"));
        std::uint32_t count{};
        if (enumerate && enumerate(nullptr, &count, nullptr) == VK_SUCCESS && count) {
            std::vector<VkExtensionProperties> available(count);
            if (enumerate(nullptr, &count, available.data()) == VK_SUCCESS &&
                has_extension(available, VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME) &&
                has_extension(available, VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME)) {
                instance_extensions.push_back(VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME);
                instance_extensions.push_back(VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME);
                for (std::size_t i = 0; i < enabled_surface.size(); ++i) {
                    enabled_surface[i] = has_extension(available, surface_maintenance[i]);
                    if (enabled_surface[i]) instance_extensions.push_back(surface_maintenance[i]);
                }
            }
        }
    }
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "Native Scene Viewer";
    app.apiVersion = VK_API_VERSION_1_0;
    VkInstanceCreateInfo creation{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    creation.pApplicationInfo = &app;
    creation.enabledExtensionCount = static_cast<std::uint32_t>(instance_extensions.size());
    creation.ppEnabledExtensionNames = instance_extensions.data();
    check(vkCreateInstance(&creation, nullptr, &instance), "vkCreateInstance");
    VkWin32SurfaceCreateInfoKHR window{VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR};
    window.hinstance = GetModuleHandleW(nullptr);
    window.hwnd = handle;
    check(vkCreateWin32SurfaceKHR(instance, &window, nullptr, &surface), "vkCreateWin32SurfaceKHR");
    const bool maintenance_possible = enabled_surface[0] || enabled_surface[1];
    const auto enumerate_device = maintenance_possible ? reinterpret_cast<PFN_vkEnumerateDeviceExtensionProperties>(
        instance_proc(instance, "vkEnumerateDeviceExtensionProperties")) : nullptr;
    const auto get_features = maintenance_possible ? reinterpret_cast<PFN_vkGetPhysicalDeviceFeatures2KHR>(
        instance_proc(instance, "vkGetPhysicalDeviceFeatures2KHR")) : nullptr;
    std::uint32_t count{};
    check(vkEnumeratePhysicalDevices(instance, &count, nullptr), "physical device count");
    if (!count) throw std::runtime_error("no Vulkan physical devices");
    std::vector<VkPhysicalDevice> devices(count);
    check(vkEnumeratePhysicalDevices(instance, &count, devices.data()), "physical devices");
    for (auto physical : devices) {
        VkPhysicalDeviceFeatures features{};
        VkPhysicalDeviceFeatures supported{};
        vkGetPhysicalDeviceFeatures(physical, &supported);
        VkFormatProperties normal{};
        vkGetPhysicalDeviceFormatProperties(physical, VK_FORMAT_BC5_SNORM_BLOCK, &normal);
        const bool bc5 = supported.textureCompressionBC &&
                         (normal.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT);
        if (requires_bc5 && !bc5) continue;
        features.textureCompressionBC = bc5;
        features.samplerAnisotropy = supported.samplerAnisotropy;
        VkFormatProperties source{};
        vkGetPhysicalDeviceFormatProperties(physical, scene_format, &source);
        if (!(source.optimalTilingFeatures & VK_FORMAT_FEATURE_BLIT_SRC_BIT) || !query_surface(physical))
            continue;
        VkImageFormatProperties image{};
        if (vkGetPhysicalDeviceImageFormatProperties(physical, scene_format, VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL,
                VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, 0, &image) != VK_SUCCESS ||
            image.maxExtent.width < render_extent.width || image.maxExtent.height < render_extent.height)
            continue;
        std::vector<const char*> device_extensions{VK_KHR_SWAPCHAIN_EXTENSION_NAME};
        VkPhysicalDeviceSwapchainMaintenance1FeaturesKHR maintenance{
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SWAPCHAIN_MAINTENANCE_1_FEATURES_KHR};
        std::uint32_t extensions_count{};
        if (enumerate_device && get_features &&
            enumerate_device(physical, nullptr, &extensions_count, nullptr) == VK_SUCCESS) {
            std::vector<VkExtensionProperties> available(extensions_count);
            if (enumerate_device(physical, nullptr, &extensions_count, available.data()) == VK_SUCCESS)
                for (std::size_t i = 0; i < enabled_surface.size(); ++i)
                    if (enabled_surface[i] && has_extension(available, swapchain_maintenance[i])) {
                        VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &maintenance};
                        get_features(physical, &features);
                        if (maintenance.swapchainMaintenance1) device_extensions.push_back(swapchain_maintenance[i]);
                        break;
                    }
        }
        std::uint32_t family_count{};
        vkGetPhysicalDeviceQueueFamilyProperties(physical, &family_count, nullptr);
        std::vector<VkQueueFamilyProperties> families(family_count);
        vkGetPhysicalDeviceQueueFamilyProperties(physical, &family_count, families.data());
        for (std::uint32_t i = 0; i < family_count; ++i) {
            if (!(families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) || !families[i].queueCount) continue;
            VkBool32 present{};
            check(vkGetPhysicalDeviceSurfaceSupportKHR(physical, i, surface, &present), "surface queue support");
            if (!present) continue;
            const float priority = 1.f;
            VkDeviceQueueCreateInfo queue{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
            queue.queueFamilyIndex = i;
            queue.queueCount = 1;
            queue.pQueuePriorities = &priority;
            VkDeviceCreateInfo info{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
            info.queueCreateInfoCount = 1;
            info.pQueueCreateInfos = &queue;
            info.enabledExtensionCount = static_cast<std::uint32_t>(device_extensions.size());
            info.ppEnabledExtensionNames = device_extensions.data();
            info.pEnabledFeatures = &features;
            if (maintenance.swapchainMaintenance1) info.pNext = &maintenance;
            VkDevice device{};
            const auto status = vkCreateDevice(physical, &info, nullptr, &device);
            if (status == VK_ERROR_EXTENSION_NOT_PRESENT) break;
            check(status, "vkCreateDevice");
            context = {physical, device, {}, i, bc5, features.samplerAnisotropy != VK_FALSE};
            track_present = maintenance.swapchainMaintenance1;
            vkGetDeviceQueue(device, i, 0, &context.queue);
            if (source.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT)
                filter = VK_FILTER_LINEAR;
            break;
        }
        if (context.device) break;
    }
    if (!context.device)
        throw std::runtime_error("no Vulkan graphics/present queue with a compatible transfer swapchain");

    VkCommandPoolCreateInfo command_pool{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    command_pool.queueFamilyIndex = context.queue_family;
    check(vkCreateCommandPool(context.device, &command_pool, nullptr, &pool), "vkCreateCommandPool");
    VkCommandBufferAllocateInfo allocate{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    allocate.commandPool = pool;
    allocate.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocate.commandBufferCount = 1;
    check(vkAllocateCommandBuffers(context.device, &allocate, &commands), "vkAllocateCommandBuffers");
    VkSemaphoreCreateInfo semaphore{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    check(vkCreateSemaphore(context.device, &semaphore, nullptr, &acquired), "acquire semaphore");
    VkFenceCreateInfo fence{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    check(vkCreateFence(context.device, &fence, nullptr, &finished), "transfer fence");
    std::cout << "presentation_fences=" << (track_present ? "enabled" : "legacy_idle") << std::endl;
}

void Presenter::release_swapchain() {
    for (const auto& image : images) {
        if (image.presented) vkDestroyFence(context.device, image.presented, nullptr);
        if (image.presentable) vkDestroySemaphore(context.device, image.presentable, nullptr);
    }
    images.clear();
    if (swapchain) vkDestroySwapchainKHR(context.device, swapchain, nullptr);
    swapchain = VK_NULL_HANDLE;
}

VkResult Presenter::wait_presentation() {
    for (const auto& image : images)
        if (image.pending_present) {
            const auto result = vkWaitForFences(context.device, 1, &image.presented, VK_TRUE, UINT64_MAX);
            if (result != VK_SUCCESS) return result;
        }
    return VK_SUCCESS;
}

bool Presenter::rebuild(VkExtent2D client) {
    if (!client.width || !client.height) return false;
    const auto spec = query_surface(context.physical);
    if (!spec) throw std::runtime_error("surface lost transfer-compatible UNORM swapchain support");
    const auto& caps = spec->capabilities;
    extent = caps.currentExtent;
    if (extent.width == std::numeric_limits<std::uint32_t>::max())
        extent = {std::clamp(client.width, caps.minImageExtent.width, caps.maxImageExtent.width),
                  std::clamp(client.height, caps.minImageExtent.height, caps.maxImageExtent.height)};
    if (!extent.width || !extent.height) return false;
    drain();
    if (submitted)
        check(vkResetFences(context.device, 1, &finished), "transfer reset during rebuild");
    submitted = false;
    release_swapchain();
    format = spec->format.format;
    VkSwapchainCreateInfoKHR create{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    create.surface = surface;
    create.minImageCount = caps.minImageCount + (caps.maxImageCount != caps.minImageCount);
    create.imageFormat = format;
    create.imageColorSpace = spec->format.colorSpace;
    create.imageExtent = extent;
    create.imageArrayLayers = 1;
    create.imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    create.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    create.preTransform = caps.currentTransform;
    constexpr VkCompositeAlphaFlagBitsKHR alpha_modes[] = {
        VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR, VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR,
        VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR, VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR
    };
    for (auto next : alpha_modes)
        if (caps.supportedCompositeAlpha & next) {
            create.compositeAlpha = next;
            break;
        }
    create.presentMode = VK_PRESENT_MODE_FIFO_KHR;
    create.clipped = VK_TRUE;
    VkSwapchainKHR replacement{};
    const auto created = vkCreateSwapchainKHR(context.device, &create, nullptr, &replacement);
    if (created == VK_ERROR_OUT_OF_DATE_KHR) return false;
    check(created, "vkCreateSwapchainKHR");
    swapchain = replacement;
    std::uint32_t count{};
    check(vkGetSwapchainImagesKHR(context.device, swapchain, &count, nullptr), "swapchain image count");
    std::vector<VkImage> handles(count);
    check(vkGetSwapchainImagesKHR(context.device, swapchain, &count, handles.data()), "swapchain images");
    images.resize(count);
    VkSemaphoreCreateInfo semaphore{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    VkFenceCreateInfo fence{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    for (std::uint32_t i = 0; i < count; ++i) {
        images[i].handle = handles[i];
        check(vkCreateSemaphore(context.device, &semaphore, nullptr, &images[i].presentable), "present semaphore");
        if (track_present)
            check(vkCreateFence(context.device, &fence, nullptr, &images[i].presented), "presentation fence");
    }
    std::cout << "swapchain=" << extent.width << 'x' << extent.height << " images=" << count << std::endl;
    return true;
}

void Presenter::record(VulkanSceneImage source, std::uint32_t index, uint64_t source_frame) {
    if (source.format != scene_format || source.layout != VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL)
        throw std::runtime_error("unexpected renderer transfer image");
    const auto& target = images.at(index);
    check(vkResetCommandPool(context.device, pool, 0), "vkResetCommandPool");
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    check(vkBeginCommandBuffer(commands, &begin), "vkBeginCommandBuffer");
    if (album) album->record(commands, source, source_frame);
    VkImageMemoryBarrier transition{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    transition.image = target.handle;
    transition.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    transition.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    transition.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    transition.oldLayout = target.initialized ? VK_IMAGE_LAYOUT_PRESENT_SRC_KHR : VK_IMAGE_LAYOUT_UNDEFINED;
    transition.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    transition.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                         0, 0, nullptr, 0, nullptr, 1, &transition);
    const VkImageSubresourceLayers color{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    VkImageBlit blit{};
    blit.srcSubresource = blit.dstSubresource = color;
    blit.srcOffsets[1] = {int32_t(source.extent.width), int32_t(source.extent.height), 1};
    blit.dstOffsets[1] = {int32_t(extent.width), int32_t(extent.height), 1};
    vkCmdBlitImage(commands, source.image, source.layout, target.handle, transition.newLayout, 1, &blit, filter);
    transition.oldLayout = transition.newLayout;
    transition.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    transition.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    transition.dstAccessMask = 0;
    vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                         0, 0, nullptr, 0, nullptr, 1, &transition);
    check(vkEndCommandBuffer(commands), "vkEndCommandBuffer");
}

void log_outdoor_probe(uint64_t source, const RenderReport& report) {
    if (report.reflection_cube_face) {
        std::cout << "live reflection face=" << *report.reflection_cube_face << " source=" << source << '\n';
        std::cout << "live reflection layers source=" << source << " terrain=" << report.reflection_terrain_drawn
                  << " clouds=" << report.reflection_clouds_drawn << '\n';
    }
    if (report.reflection_atlas_updated)
        std::cout << "live reflection atlas source=" << source << '\n';
}

bool Presenter::frame(OffscreenRenderer& renderer, const RenderFrameInput& input, bool& rebuild_needed,
                      PresentStages* stages, bool world_covered) {
    if (stages) stages->begin = performance_counter_ns();
    if (submitted) {
        // The transfer fence covers the source read and the wait on the acquire semaphore.
        wait_transfer();
        check(vkResetFences(context.device, 1, &finished), "transfer reset");
        submitted = false;
    }
    if (stages) stages->previous_frame_ready = performance_counter_ns();
    std::uint32_t index{};
    const auto acquire = vkAcquireNextImageKHR(context.device, swapchain, 16'000'000, acquired, {}, &index);
    if (acquire == VK_TIMEOUT || acquire == VK_NOT_READY) return false;
    if (acquire == VK_ERROR_OUT_OF_DATE_KHR) {
        rebuild_needed = true;
        return false;
    }
    if (acquire != VK_SUBOPTIMAL_KHR) check(acquire, "vkAcquireNextImageKHR");
    rebuild_needed |= acquire == VK_SUBOPTIMAL_KHR;
    if (stages) stages->image_acquired = performance_counter_ns();
    const auto preview = input.menu_preview ? std::optional{MenuPreviewDraw{input.menu_preview->camera,
        input.menu_preview->instances, input.menu_preview->palette}} : std::nullopt;
    const auto report = world_covered && !preview
        ? renderer.render_opaque_hud(input.sprites)
        : renderer.render(input.camera, input.instances, input.deformation, input.bone_palette,
                                        input.grass, input.sprites, input.grass_edge, input.lighting,
                                        input.world_id ? input.world_id : input.id,
                                        input.surface_emission_motion, input.entrance, input.park_sky,
                                        input.park_clouds, input.scene_tone, input.moon, input.park_probe_sky,
                                        input.park_probe_surface, input.park_facade_controls, input.particle_material_motion,
                                        input.room_probe,
                                        input.indoor_lighting, input.indoor_surface,
                                        input.home_room_probe ? &*input.home_room_probe : nullptr,
                                        input.park_ground_light, input.room_shade,
                                        input.greenhouse_probe ? &*input.greenhouse_probe : nullptr,
                                        input.waterfall_flow.value_or(std::array<float, 4>{}),
                                        input.indoor_local_lights ? &*input.indoor_local_lights : nullptr,
                                        input.ocean_waves, input.plant_wind ? &*input.plant_wind : nullptr,
                                        input.field_grass_wind, input.camera_filter, preview ? &*preview : nullptr).report;
    if (report.menu_preview_draws)
        std::cout << "live menu model preview source=" << input.id << " draws=" << report.menu_preview_draws << '\n';
    if (report.camera_filter_applied)
        std::cout << "live Camera filter resolved source=" << input.id << " preset=" << input.camera_filter->preset << '\n';
    log_outdoor_probe(input.id, report);
    if (report.home_room_probe_atlas_updated)
        std::cout << "live home room probe atlas source=" << input.id
                  << " writers=" << report.home_room_probe_writer_draws << '\n';
    if (report.home_room_probe_atlas_sampled && report.indoor_surface_draws)
        std::cout << "live home room probe received source=" << input.id
                  << " draws=" << report.indoor_surface_draws << '\n';
    if (report.indoor_surface_draws)
        std::cout << "live indoor Park surface draws=" << report.indoor_surface_draws << " source=" << input.id << '\n';
    if (report.indoor_local_light_draws)
        std::cout << "live indoor local lights=" << input.indoor_local_lights->lights.size()
                  << " draws=" << report.indoor_local_light_draws << " source=" << input.id << '\n';
    if (report.river_wave_draws)
        std::cout << "live river wave draws=" << report.river_wave_draws << " source=" << input.id << '\n';
    if (report.riverbed_draws)
        std::cout << "live riverbed draws=" << report.riverbed_draws << " source=" << input.id << '\n';
    if (report.ocean_wave_draws) {
        std::cout << "live ocean wave draws=" << report.ocean_wave_draws << " source=" << input.id << '\n';
        if (report.ocean_base_wave_draws)
            std::cout << "live ocean base wave draws=" << report.ocean_base_wave_draws << " source=" << input.id << '\n';
        if (report.stock_water_draws)
            std::cout << "live stock water draws=" << report.stock_water_draws << " source=" << input.id << '\n';
        if (input.id % 15 == 0) {
            const auto& [first, second] = *input.ocean_waves;
            std::cout << "live ocean wave origin source=" << input.id << " first=" << first.origin[0] << ',' << first.origin[1]
                      << " second=" << second.origin[0] << ',' << second.origin[1] << '\n';
        }
    }
    if (input.plant_wind && !world_covered) {
        std::cout << "live plant wind source=" << input.id << " placements=" << input.plant_wind->placements.size()
                  << " active=" << report.plant_wind_instances << " color=" << report.plant_wind_draws
                  << " depth=" << report.plant_wind_shadow_draws << '\n';
    }
    if (report.field_grass_draws)
        std::cout << "live field grass wind source=" << input.id << " instances=" << report.field_grass_instances
                  << " color=" << report.field_grass_draws << " depth=" << report.field_grass_shadow_draws << '\n';
    if (report.greenhouse_grass_draws)
        std::cout << "live greenhouse grass preview draws=" << report.greenhouse_grass_draws << " source=" << input.id << '\n';
    if (report.room_probe_atlas_complete && input.greenhouse_probe)
        std::cout << "live greenhouse probe atlas source=" << input.id << '\n';
    if (report.greenhouse_probe_atlas_sampled && (report.greenhouse_grass_draws || report.museum_water_draws))
        std::cout << "live greenhouse probe receivers grass=" << report.greenhouse_grass_draws
                  << " water=" << report.museum_water_draws << " source=" << input.id << '\n';
    if (report.indoor_projected_shade_draws)
        std::cout << "live indoor projected shade draws=" << report.indoor_projected_shade_draws << " source=" << input.id << '\n';
    if (report.museum_water_draws)
        std::cout << "live museum water draws=" << report.museum_water_draws << " source=" << input.id << '\n';
    if (report.waterfall_draws)
        std::cout << "live waterfall draws=" << report.waterfall_draws << " source=" << input.id
                  << " flow=" << input.waterfall_flow.has_value() << '\n';
    if (report.waterfall_draws && input.waterfall_flow && input.id % 15 == 0) {
        const auto& offsets = *input.waterfall_flow;
        std::cout << "live waterfall offsets source=" << input.id << " uv0=" << offsets[0] << ',' << offsets[1]
                  << " uv1=" << offsets[2] << ',' << offsets[3] << '\n';
    }
    if (report.park_surface_draws)
        std::cout << "live Park surface draws=" << report.park_surface_draws << " source=" << input.id << '\n';
    if (report.park_wearable_draws[0] || report.park_wearable_draws[1] || report.park_masked_wearable_draws || report.park_tool_draws)
        std::cout << "live Park equipment rigid=" << report.park_wearable_draws[0]
                  << " skinned=" << report.park_wearable_draws[1] << " masked=" << report.park_masked_wearable_draws
                  << " tools=" << report.park_tool_draws
                  << " source=" << input.id << '\n';
    if (stages && report.mapped_particle_draws)
        std::cout << "live mapped particle draws=" << report.mapped_particle_draws << " source=" << input.id << '\n';
    if (stages && report.watering_damp_draws)
        std::cout << "live watering damp draws=" << report.watering_damp_draws << " source=" << input.id << '\n';
    if (stages && report.rain_streak_instances)
        std::cout << "live rain streaks=" << report.rain_streak_instances << " source=" << input.id << '\n';
    if (stages && report.surface_splash_instances)
        std::cout << "live surface splashes=" << report.surface_splash_instances << " source=" << input.id << '\n';
    if (stages && report.surface_ring_instances)
        std::cout << "live surface rings=" << report.surface_ring_instances << " source=" << input.id << '\n';
    if (stages && report.underwater_particle_draws)
        std::cout << "live underwater particle draws=" << report.underwater_particle_draws << " source=" << input.id << '\n';
    if (stages && report.underwater_ring_draws)
        std::cout << "live underwater ring draws=" << report.underwater_ring_draws << " source=" << input.id << '\n';
    if (stages && report.shore_contact_draws)
        std::cout << "live shore contact draws=" << report.shore_contact_draws << " source=" << input.id << '\n';
    if (stages && world_covered)
        std::cout << "live opaque HUD source=" << input.id << " world_draws=" << report.draws
                  << " shadow_draws=" << report.shadow_draws << '\n';
    if (report.room_probe_face)
        std::cout << "live room probe face=" << *report.room_probe_face << " source=" << input.id << '\n';
    if (report.room_probe_atlas_updated)
        std::cout << "live room probe atlas source=" << input.id << '\n';
    if (report.sky_tone_applied && !reported_sky_tone) {
        std::cout << "live sky tone frame=" << input.id << " exposure=" << input.scene_tone->log_exposure
                  << " saturation=" << input.scene_tone->saturation << " clouds=" << report.clouds_drawn << '\n';
        reported_sky_tone = true;
    }
    if (stages) stages->render_submitted = performance_counter_ns();
    record(renderer.gpu_image(), index, input.id);
    auto& target = images[index];
    if (target.pending_present) {
        check(vkWaitForFences(context.device, 1, &target.presented, VK_TRUE, UINT64_MAX), "present fence reuse");
        check(vkResetFences(context.device, 1, &target.presented), "present fence reset");
        target.pending_present = false;
    }
    const VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.waitSemaphoreCount = 1;
    submit.pWaitSemaphores = &acquired;
    submit.pWaitDstStageMask = &wait_stage;
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &commands;
    submit.signalSemaphoreCount = 1;
    submit.pSignalSemaphores = &target.presentable;
    check(vkQueueSubmit(context.queue, 1, &submit, finished), "present transfer submit");
    if (stages) stages->transfer_submitted = performance_counter_ns();
    submitted = true;
    target.initialized = true;
    // A present semaphore belongs to a swapchain image. Reacquisition of that
    // image proves its previous presentation wait has consumed the semaphore.
    VkPresentInfoKHR present{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
    present.waitSemaphoreCount = 1;
    present.pWaitSemaphores = &target.presentable;
    present.swapchainCount = 1;
    present.pSwapchains = &swapchain;
    present.pImageIndices = &index;
    VkSwapchainPresentFenceInfoKHR present_fence{VK_STRUCTURE_TYPE_SWAPCHAIN_PRESENT_FENCE_INFO_KHR};
    if (track_present) {
        present_fence.swapchainCount = 1;
        present_fence.pFences = &target.presented;
        present.pNext = &present_fence;
    }
    const auto result = vkQueuePresentKHR(context.queue, &present);
    if (stages) stages->present_queued = performance_counter_ns();
    target.pending_present = track_present && (result == VK_SUCCESS || result == VK_SUBOPTIMAL_KHR ||
        result == VK_ERROR_OUT_OF_DATE_KHR || result == VK_ERROR_SURFACE_LOST_KHR);
    if (result == VK_ERROR_OUT_OF_DATE_KHR || result == VK_SUBOPTIMAL_KHR)
        rebuild_needed = true;
    else
        check(result, "vkQueuePresentKHR");
    if (result == VK_ERROR_OUT_OF_DATE_KHR) return false;
    geometry_draws += report.draws;
    shadow_draws += report.shadow_draws;
    material_shadow_park_draws += report.material_shadow_park_draws;
    material_shadow_terrain_draws += report.material_shadow_terrain_draws;
    shadow_only_draws += report.shadow_only_draws;
    shadow_triangles += report.shadow_triangles;
    shadow_frames += report.shadow_draws != 0 || report.culled_shadow_casters != 0;
    shadow_projection_refits += report.shadow_projection_refitted;
    culled_shadow_casters += report.culled_shadow_casters;
    culled_instances += report.culled_instances;
    return true;
}

std::uint64_t frame_count(std::wstring_view value) {
    std::uint64_t count{};
    for (const auto digit : value) {
        if (digit < L'0' || digit > L'9' || count > (UINT64_MAX - (digit - L'0')) / 10)
            throw std::invalid_argument("--frames requires a positive integer");
        count = count * 10 + (digit - L'0');
    }
    if (!count) throw std::invalid_argument("--frames requires a positive integer");
    return count;
}

void wait_for_channel(SceneChannelReader& follow, bool waiting_for_transfer = false, HANDLE view_ready = nullptr) {
    const HANDLE changed = follow.notification();
    std::array events{changed, view_ready};
    const auto count = static_cast<DWORD>(std::remove(events.begin(), events.end(), nullptr) - events.begin());
    // Poll periodically for an older publisher, a second reader or producer exit.
    MsgWaitForMultipleObjects(count, count ? events.data() : nullptr,
                              FALSE, waiting_for_transfer ? 2 : changed ? 32 : 8, QS_ALLINPUT);
}
}

int wmain(int argc, wchar_t** argv) {
    if (argc == 2 && std::wstring_view(argv[1]) == L"--help") {
        std::cout << usage;
        return 0;
    }
    if (argc < 2) {
        std::cerr << usage;
        return 2;
    }
    try {
        std::optional<std::filesystem::path> stream_path;
        std::optional<std::filesystem::path> terrain_manifest, world_manifest;
        std::optional<std::filesystem::path> game_assets;
        std::optional<std::filesystem::path> deadline_path;
        std::optional<std::filesystem::path> stages_path;
        std::optional<std::filesystem::path> camera_path;
        std::optional<std::wstring_view> channel_name;
        std::optional<std::uint64_t> requested_count;
        bool frustum_cull = false;
        bool shadows = false;
        bool material_shadows = false;
        bool sky_tone = true;
        bool reflection_probe = false;
        bool park_surfaces = false;
        bool input_enabled = false;
        bool live_minimap = false;
        bool live_shoreline = false;
        for (int index = 2; index < argc; ++index) {
            const std::wstring_view flag(argv[index]);
            if (flag == L"--frustum-cull" && !frustum_cull)
                frustum_cull = true;
            else if (flag == L"--shadows" && !shadows)
                shadows = true;
            else if (flag == L"--material-shadows" && !material_shadows)
                material_shadows = true;
            else if (flag == L"--park-surfaces" && !park_surfaces)
                park_surfaces = true;
            else if (flag == L"--reflection-probe" && !reflection_probe)
                reflection_probe = true;
            else if (flag == L"--display-sky" && sky_tone)
                sky_tone = false;
            else if (flag == L"--sky-tone")
                sky_tone = true;
            else if (flag == L"--input" && !input_enabled)
                input_enabled = true;
            else if (flag == L"--game-assets" && !game_assets && index + 1 < argc)
                game_assets = std::filesystem::absolute(argv[++index]);
            else if (flag == L"--furniture" && !game_assets && index + 4 < argc) {
                // Older launchers still supply the three arguments used by the external decoder.
                game_assets = std::filesystem::absolute(argv[++index]);
                index += 3;
            }
            else if (flag == L"--live-minimap" && !live_minimap)
                live_minimap = true;
            else if (flag == L"--live-shoreline" && !live_shoreline)
                live_shoreline = true;
            else if (flag == L"--live-terrain" && !terrain_manifest && index + 1 < argc)
                terrain_manifest = std::filesystem::absolute(argv[++index]);
            else if (flag == L"--live-world-models" && !world_manifest && index + 1 < argc)
                world_manifest = std::filesystem::absolute(argv[++index]);
            else if (flag == L"--camera-trace" && !camera_path && index + 1 < argc)
                camera_path = argv[++index];
            else if (flag == L"--deadline-trace" && !deadline_path && index + 1 < argc)
                deadline_path = argv[++index];
            else if (flag == L"--present-stages" && !stages_path && index + 1 < argc)
                stages_path = argv[++index];
            else if (flag == L"--frames" && !requested_count && index + 1 < argc)
                requested_count = frame_count(argv[++index]);
            else if (flag == L"--stream" && !stream_path && !channel_name && index + 1 < argc)
                stream_path = argv[++index];
            else if (flag == L"--follow" && !stream_path && !channel_name && index + 1 < argc)
                channel_name = argv[++index];
            else {
                std::cerr << usage;
                return 2;
            }
        }
        reflection_probe |= park_surfaces;
        if (((input_enabled || deadline_path || camera_path || game_assets) && !channel_name) ||
            (material_shadows && !shadows) ||
            (park_surfaces && !game_assets) ||
            ((live_minimap || live_shoreline || terrain_manifest || world_manifest) && !game_assets) ||
            (reflection_probe && !channel_name && !stream_path) ||
            (camera_path && (camera_path == deadline_path || camera_path == stages_path)) ||
            (stages_path && (!deadline_path || *stages_path == *deadline_path))) {
            std::cerr << usage;
            return 2;
        }
        std::uint64_t limit = requested_count.value_or(UINT64_MAX);
        const std::filesystem::path catalog_path(argv[1]);
        std::ifstream stream_source;
        std::optional<ViewerPlayback> playback;
        std::optional<SceneChannelReader> follow;
        std::optional<scene_status::Reader> status;
        std::ofstream deadline_trace;
        std::ofstream stage_trace;
        std::ofstream camera_trace;
        if (deadline_path) {
            deadline_trace.open(*deadline_path, std::ios::binary);
            if (!deadline_trace) throw std::runtime_error("cannot open the viewer deadline trace");
        }
        if (stages_path) {
            stage_trace.open(*stages_path, std::ios::binary);
            if (!stage_trace.write("NXP2", 4)) throw std::runtime_error("cannot open the viewer presentation stage trace");
        }
        if (camera_path) {
            camera_trace.open(*camera_path, std::ios::binary);
            if (!camera_trace.write("NXC1", 4)) throw std::runtime_error("cannot open the viewer camera trace");
        }
        Scene scene;
        if (stream_path) {
            stream_source.open(*stream_path, std::ios::binary);
            if (!stream_source) throw std::runtime_error("cannot open typed scene stream");
            auto [catalog, digest] = load_hashed_catalog(catalog_path);
            playback.emplace(stream_source, digest, catalog);
            scene = std::move(catalog);
            limit = std::min<std::uint64_t>(limit, playback->count());
        } else if (channel_name) {
            auto [catalog, digest] = load_hashed_catalog(catalog_path);
            follow.emplace(*channel_name, digest);
            status.emplace(*channel_name);
            scene = std::move(catalog);
        } else {
            scene = load_snapshot(catalog_path);
        }
        constexpr size_t diy_atlas_index = 6;
        constexpr size_t runtime_phone_atlas_index = diy_atlas_index + 1;
        constexpr size_t critterpedia_atlas_index = runtime_phone_atlas_index + 1;
        constexpr size_t nook_miles_atlas_index = critterpedia_atlas_index + 1;
        constexpr size_t passport_atlas_index = nook_miles_atlas_index + 1;
        constexpr size_t software_keyboard_atlas_index = passport_atlas_index + 1;
        constexpr size_t map_facilities_atlas_index = software_keyboard_atlas_index + 1;
        constexpr size_t camera_guide_atlas_index = map_facilities_atlas_index + 1;
        constexpr size_t camera_filter_atlas_index = camera_guide_atlas_index + 1;
        constexpr size_t tool_ring_atlas_index = camera_filter_atlas_index + 1;
        constexpr size_t home_storage_atlas_index = tool_ring_atlas_index + 1;
        constexpr size_t wardrobe_atlas_index = home_storage_atlas_index + 1;
        std::array<std::optional<LiveHudAtlas>, wardrobe_atlas_index + 1> hud_atlases;
        std::optional<LivePassportPhoto> passport_photo;
        if (follow) passport_photo.emplace(*channel_name);
        const auto start_hud_atlas = [&](size_t index, std::string_view filename, LiveHudAtlas::Kind kind) {
            const auto manifest = catalog_path.parent_path() / filename;
            if (const auto slot = LiveHudAtlas::slot(manifest, scene.textures, kind)) {
                if (!follow || !game_assets)
                    throw std::invalid_argument("runtime HUD atlases require --follow with --game-assets <romfs>");
                hud_atlases[index].emplace(*game_assets, manifest, *slot, kind);
            }
        };
        start_hud_atlas(0, "live-clock-atlas-slot.txt", LiveHudAtlas::Kind::clock);
        start_hud_atlas(1, "live-dialogue-atlas.txt", LiveHudAtlas::Kind::dialogue);
        start_hud_atlas(2, "live-road-picker-atlas-slot.txt", LiveHudAtlas::Kind::road_picker);
        start_hud_atlas(3, "live-nook-phone-atlas-slot.txt", LiveHudAtlas::Kind::nook_phone);
        start_hud_atlas(4, "live-reaction-wheel-atlas-slot.txt", LiveHudAtlas::Kind::reaction_wheel);
        start_hud_atlas(5, "live-reaction-list-atlas-slot.txt", LiveHudAtlas::Kind::reaction_list);
        if (follow && game_assets && hud_atlases[1] && hud_atlases[2] && !hud_atlases[3]) {
            // Prepare the shared launcher alongside the other original HUD artwork during startup.
            hud_atlases[runtime_phone_atlas_index].emplace(*game_assets, std::filesystem::path{},
                phone_atlas::runtime_texture, LiveHudAtlas::Kind::nook_phone);
        }
        if (follow && game_assets) {
            const auto manifest = catalog_path.parent_path() / "live-bell-atlas-slot.txt";
            if (std::filesystem::is_regular_file(manifest)) {
                std::ifstream slot_file(manifest);
                std::size_t slot{};
                if (!(slot_file >> slot) || slot != scene.textures.size() ||
                    (slot_file >> std::ws).peek() != std::char_traits<char>::eof())
                    throw std::invalid_argument("Bells texture index differs from the asset catalog");
                scene.textures.push_back(load_bell_atlas(*game_assets));
                std::cout << "live Bells atlas texture=" << slot << '\n';
            }
        }
        auto live_meshes = follow ? mesh_uses(scene.meshes) : std::vector<MeshUse>{};
        const auto catalog_textures = scene.textures.size();
        const RenderFrameInput static_input{.camera = scene.view_projection, .instances = std::move(scene.instances),
                                             .deformation = scene.drum, .bone_palette = std::move(scene.bone_palette),
                                             .grass = scene.grass, .sprites = std::move(scene.sprites),
                                             .grass_edge = scene.grass_edge};
        std::array<RenderFrameInput, status_cards.size()> status_inputs{};
        if (follow) {
            scene.textures.push_back(make_viewer_status_atlas(input_enabled));
            for (size_t i = 0; i < status_cards.size(); ++i)
                status_inputs[i].sprites.push_back(viewer_status_sprite(uint32_t(catalog_textures), status_cards[i]));
        }
        std::optional<viewer_input::Writer> keyboard;
        if (input_enabled) keyboard.emplace(*channel_name);
        Window window(scene.width, scene.height, keyboard ? &*keyboard : nullptr);
        Presenter presenter;
        presenter.initialize(window.handle, {scene.width, scene.height}, std::ranges::any_of(scene.textures, &Texture::bc5_signed));
        if (follow) presenter.album.emplace(*channel_name, presenter.context);
        OffscreenRenderer renderer(presenter.context, scene.width, scene.height, scene.meshes, scene.textures,
                                   {.frustum_culling = frustum_cull, .read_pixels = false, .queue_ordered = true,
                                    .shadows = shadows, .soft_depth = game_assets.has_value(), .sky_tone = sky_tone,
                                    .reflection_probe = reflection_probe, .park_surfaces = park_surfaces,
                                    .material_shadows = material_shadows, .defer_outdoor_probe = follow.has_value(),
                                    .prepare_streamed_effects = follow && game_assets});
        std::optional<uint32_t> fishing_line_mesh;
        if (follow && game_assets) {
            const auto ribbon = fishing_line::ribbon();
            fishing_line_mesh = renderer.register_asset(ribbon);
            if (*fishing_line_mesh != live_meshes.size()) throw std::logic_error("fishing line mesh ID is misaligned");
            live_meshes.push_back(mesh_uses(ribbon.meshes).front());
        }
        LiveTextureStaging texture_staging(renderer);
        const win32_channel::Handle first_view_changed(follow ? CreateEventW(nullptr, FALSE, FALSE, nullptr) : nullptr);
        std::optional<GameArchiveCache> streamed_archives;
        // Keep the previous combined allowance for manifest and live object archives.
        if (game_assets) streamed_archives.emplace(*game_assets, 128ull << 20);
        std::optional<LiveFurniture> furniture;
        std::future<InlandRiverSurface> river_surface;
        if (follow && streamed_archives)
            river_surface = std::async(std::launch::async, [&archives = *streamed_archives] {
                return archives.open("WaterModel").inland_river_surface();
            });
        std::optional<LiveTerrain> terrain, world_models;
        const bool structure_block_albedo = renderer.supports_streamed_block_texture(
            Texture{.width = 8192, .height = 8192, .bc1 = true});
        if (world_manifest) world_models.emplace(*streamed_archives, *world_manifest, live_meshes.size(),
                                                 first_view_changed.get(), true, park_surfaces, shadows,
                                                 structure_block_albedo);
        if (terrain_manifest) terrain.emplace(*streamed_archives, *terrain_manifest, live_meshes.size(),
                                               first_view_changed.get());
        std::optional<LiveIslandLayout> island_layout;
        if (live_minimap || live_shoreline)
            island_layout.emplace(*channel_name, *game_assets, live_minimap, live_shoreline);
        if (game_assets) {
            const Texture actor_albedo{.width = 8192, .height = 8192, .bc7 = true};
            furniture.emplace(*channel_name, *game_assets, *streamed_archives, park_surfaces,
                              renderer.supports_streamed_block_texture(actor_albedo),
                              structure_block_albedo, first_view_changed.get());
        }
        const bool greenhouse_preview = furniture && furniture->uses_greenhouse_preview();
        std::future<Texture> room_projection;
        bool requested_room_projection = false;
        std::future<ProbeTerrainAsset> probe_terrain;
        if (reflection_probe && streamed_archives)
            probe_terrain = std::async(std::launch::async, [&archives = *streamed_archives] {
                return archives.open("FldEnvMap").probe_terrain(archives.open("FldUnit"));
            });
        using RoomProxySources = std::array<std::optional<RoomProbeProxySource>, max_room_probe_placements>;
        std::future<RoomProxySources> room_proxies;
        bool requested_room_proxies = false;
        std::optional<LiveHomeRoomProbeAssets> home_probe_assets;
        std::optional<LiveRoomProbeAssets> greenhouse_probe_assets;
        if (reflection_probe && game_assets) {
            home_probe_assets.emplace(*game_assets);
        }
        if (greenhouse_preview && reflection_probe && game_assets) {
            try {
                renderer.prewarm_room_probe_scene();
                greenhouse_probe_assets.emplace(*game_assets);
            } catch (const std::exception& error) {
                std::cerr << "Unavailable native greenhouse probe resources: " << error.what() << '\n';
            }
        }
        std::future<ParkCloudAsset> clouds;
        if (game_assets)
            clouds = std::async(std::launch::async, [romfs = *game_assets] {
                return GameAssetArchive(romfs, "CloudVR").park_clouds();
            });
        std::future<VrMoonAsset> moon;
        if (game_assets)
            moon = std::async(std::launch::async, [romfs = *game_assets] {
                return GameAssetArchive(romfs, vr_moon_model).vr_moon();
            });
        std::cout << "device=" << renderer.device_name() << std::endl;
        std::uint64_t frames = 0;
        std::uint64_t recovered_scene_frames = 0;
        TypedSceneFrame live_frame{};
        RenderFrameInput live_input{};
        bool live_frame_pending = false;
        bool live_world_covered = false;
        bool live_frame_held = false;
        bool live_title = false, title_over_scene = false;
        uint64_t title_source_frame = 0;
        uint64_t scene_received = 0;
        bool channel_closed = false;
        std::optional<scene_status::Phase> visible_status;
        LiveFirstViewGate first_view;
        LiveUploadLookahead lookahead;
        LiveBackgroundUploads background_uploads;
        bool loading_objects = true;
        constexpr std::array background_queues{"objects", "terrain", "world", "minimap", "shoreline", "HUD atlases", "DIY thumbnails",
                                                "reflection"};
        std::optional<LiveDiyThumbnails> diy_thumbnails;
        if (follow && game_assets) diy_thumbnails.emplace(*channel_name, *game_assets);
        LiveHudAtlas* uploading_atlas = nullptr;
        const auto upload_hud = [&](LiveUploadScope scope, size_t bytes) {
            const bool visible = scope == LiveUploadScope::visible;
            if (!uploading_atlas) {
                const auto next = std::ranges::find_if(hud_atlases, [&](const auto& atlas) {
                    return atlas && atlas->visible() == visible && atlas->ready_to_upload();
                });
                if (next == hud_atlases.end()) return false;
                uploading_atlas = &**next;
            }
            if (uploading_atlas->visible() != visible) return false;
            const bool progressed = uploading_atlas->upload(renderer, texture_staging, bytes);
            if (uploading_atlas->texture_limit()) uploading_atlas = nullptr;
            return progressed;
        };
        const auto begin_asset_transition = [&](uint64_t loading_source = 0) {
            lookahead.reset();
            if (!loading_objects) {
                loading_objects = true;
                background_uploads.pause();
                texture_staging.pause_background();
            } else if (!loading_source) return;
            if (furniture) furniture->wait_for_view_requests(loading_source);
            if (terrain) terrain->set_loading(true);
            if (world_models) world_models->set_loading(true);
        };
        const auto show_status = [&](scene_status::Phase phase, uint64_t frame) {
            const auto card = std::ranges::find(status_cards, phase);
            if (card == status_cards.end() || visible_status == phase ||
                !presenter.frame(renderer, status_inputs[size_t(card - status_cards.begin())], window.resized)) return;
            visible_status = phase;
            switch (phase) {
            case scene_status::Phase::waiting: std::cout << "live_status=waiting" << std::endl; break;
            case scene_status::Phase::starting: std::cout << "live_status=starting" << std::endl; break;
            case scene_status::Phase::title: std::cout << "live_status=title source=" << frame << std::endl; break;
            case scene_status::Phase::loading: std::cout << "live_status=loading source=" << frame << std::endl; break;
            case scene_status::Phase::saved: std::cout << "live_status=saved source=" << frame << std::endl; break;
            case scene_status::Phase::gameplay: break;
            }
        };
        try {
            while (frames < limit) {
                window.pump();
                if (window.closed) break;
                const auto client = window.client_extent();
                if (!client.width || !client.height) {
                    if (follow) {
                        if (follow->completed()) break;
                        wait_for_channel(*follow);
                    } else {
                        MsgWaitForMultipleObjects(0, nullptr, FALSE, INFINITE, QS_ALLINPUT);
                    }
                    continue;
                }
                if (window.resized) {
                    if (!presenter.rebuild(client)) {
                        MsgWaitForMultipleObjects(0, nullptr, FALSE, 16, QS_ALLINPUT);
                        continue;
                    }
                    window.resized = false;
                    visible_status.reset();
                }
                if (follow && !live_frame_pending) {
                    if (channel_closed && !live_frame_held) break;
                    if (river_surface.valid() && river_surface.wait_for(std::chrono::seconds::zero()) == std::future_status::ready) {
                        try {
                            renderer.register_river_surface(river_surface.get());
                            std::cout << "live original river material uploaded\n";
                        } catch (const std::exception& error) {
                            std::cerr << "live original river material unavailable " << error.what() << '\n';
                        }
                    }
                    if (room_projection.valid() && room_projection.wait_for(std::chrono::seconds::zero()) == std::future_status::ready) {
                        try {
                            renderer.register_room_projection_texture(room_projection.get());
                            std::cout << "live indoor projection texture uploaded\n";
                        } catch (const std::exception& error) {
                            std::cerr << "live indoor projection texture unavailable " << error.what() << '\n';
                        }
                    }
                    if (probe_terrain.valid() && probe_terrain.wait_for(std::chrono::seconds::zero()) == std::future_status::ready) {
                        try {
                            renderer.register_park_probe_terrain(probe_terrain.get());
                            std::cout << "live reflection terrain decoded\n";
                        } catch (const std::exception& error) {
                            std::cerr << "live reflection terrain unavailable " << error.what() << '\n';
                        }
                    }
                    if (clouds.valid() && clouds.wait_for(std::chrono::seconds::zero()) == std::future_status::ready) {
                        std::optional<ParkCloudAsset> result;
                        try {
                            result = clouds.get();
                        } catch (const std::exception& error) {
                            std::cerr << "live CloudVR unavailable " << error.what() << '\n';
                        }
                        if (result) {
                            renderer.register_park_clouds(*result);
                            std::cout << "live CloudVR assets uploaded\n";
                        }
                    }
                    if (moon.valid() && moon.wait_for(std::chrono::seconds::zero()) == std::future_status::ready) {
                        try {
                            renderer.register_vr_moon(moon.get());
                            std::cout << "live VRMoon assets uploaded\n";
                        } catch (const std::exception& error) {
                            std::cerr << "live VRMoon unavailable " << error.what() << '\n';
                        }
                    }
                    if (furniture) furniture->collect_view_requests();
                    const auto progress = status->sample();
                    const auto next = channel_closed ? SceneChannelRead{.closed = true} : follow->next(live_frame);
                    if ((!next.frame || !live_frame.hud_only) && progress.phase == scene_status::Phase::loading &&
                        first_view.note_loading(progress.frame))
                        begin_asset_transition(progress.frame);
                    const auto received = performance_counter_ns();
                    if (diy_thumbnails && !next.closed)
                        diy_thumbnails->collect_cues(std::max({progress.frame, live_input.id, next.frame ? live_frame.id : 0}));
                    if (island_layout) island_layout->collect_layout(texture_staging);
                    channel_closed = next.closed;
                    recovered_scene_frames += next.recovered;
                    const bool interactive = progress.phase == scene_status::Phase::title || progress.phase == scene_status::Phase::saved;
                    if (!next.frame && interactive && progress.frame > live_frame.id) live_frame_held = false;
                    const bool loading = progress.phase == scene_status::Phase::loading && progress.frame > live_input.id;
                    if (!channel_closed && loading && furniture &&
                        ((!next.frame && !live_frame_held) || first_view.source_is_superseded(live_frame.id)))
                        furniture->preload_loading_archives(progress.frame);
                    if (!next.frame && !live_frame_held) {
                        if (channel_closed) break;
                        if (!frames || loading || interactive) show_status(progress.phase, progress.frame);
                        bool waiting_for_transfer = false;
                        if (!loading_objects && progress.phase == scene_status::Phase::gameplay) {
                            const bool can_update_world = reflection_probe && !live_world_covered &&
                                                          live_input.id == live_input.world_id;
                            const bool budget_available = background_uploads.allowance(received) ||
                                (can_update_world && background_uploads.can_update_reflection(received));
                            if (budget_available && presenter.transfer_ready()) {
                                background_uploads.poll(background_queues.size(), received, performance_counter_ns,
                                    [&](size_t lane, LiveUploadScope scope, size_t bytes) {
                                        if (lane == background_queues.size() - 1) {
                                            const auto started = performance_counter_ns();
                                            if (!can_update_world || scope != LiveUploadScope::background ||
                                                !background_uploads.can_update_reflection(started))
                                                return LiveBackgroundWork::idle;
                                            const ParkProbeTerrainInputs inputs{live_input.park_sky, live_input.park_probe_sky,
                                                live_input.park_probe_surface, live_input.lighting, live_input.grass, live_input.deformation,
                                                live_input.entrance, live_input.park_ground_light};
                                            const auto report = renderer.advance_outdoor_probe(inputs, live_input.park_clouds, live_input.id);
                                            if (!report) return LiveBackgroundWork::idle;
                                            log_outdoor_probe(live_input.id, *report);
                                            if (deadline_path)
                                                std::cout << "live background reflection source=" << live_input.id
                                                          << " elapsed_ns=" << performance_counter_ns() - started << '\n';
                                            return LiveBackgroundWork::reflection;
                                        }
                                        if (!bytes) return LiveBackgroundWork::idle;
                                        bool uploaded = false;
                                        switch (lane) {
                                        case 0: uploaded = furniture && furniture->poll(renderer, live_meshes, scope, bytes, texture_staging); break;
                                        case 1: uploaded = terrain && terrain->poll(renderer, live_meshes, scope, texture_staging, bytes); break;
                                        case 2: uploaded = world_models && world_models->poll(renderer, live_meshes, scope, texture_staging, bytes); break;
                                        case 3: uploaded = scope == LiveUploadScope::background && island_layout &&
                                                           island_layout->poll_minimap(renderer, bytes); break;
                                        case 4: uploaded = scope == LiveUploadScope::background && island_layout &&
                                                           island_layout->poll_shoreline_upload(texture_staging, bytes); break;
                                        case 5: uploaded = upload_hud(scope, bytes); break;
                                        case 6: uploaded = diy_thumbnails &&
                                            (scope == LiveUploadScope::visible ? diy_thumbnails->poll(renderer, texture_staging, bytes) :
                                             scope == LiveUploadScope::background &&
                                                 diy_thumbnails->poll_prefetch(renderer, texture_staging, bytes)); break;
                                        }
                                        if (uploaded && deadline_path)
                                            std::cout << "live background upload source=" << live_input.id
                                                      << " queue=" << background_queues[lane]
                                                      << " allowance=" << bytes
                                                      << " elapsed_ns=" << performance_counter_ns() - received
                                                      << " visible=" << (scope == LiveUploadScope::visible) << '\n';
                                        return uploaded ? LiveBackgroundWork::transfer : LiveBackgroundWork::idle;
                                    });
                            } else waiting_for_transfer = budget_available;
                        } else if (loading_objects && presenter.transfer_ready()) {
                            const auto bytes = LiveBackgroundUploads::max_bytes;
                            if (upload_hud(LiveUploadScope::visible, bytes) ||
                                (diy_thumbnails && diy_thumbnails->poll(renderer, texture_staging, bytes)) ||
                                upload_hud(LiveUploadScope::background, bytes) ||
                                (diy_thumbnails && diy_thumbnails->poll_prefetch(renderer, texture_staging, bytes))) continue;
                            waiting_for_transfer = uploading_atlas || (diy_thumbnails && diy_thumbnails->pending());
                        }
                        wait_for_channel(*follow, waiting_for_transfer);
                        continue;
                    }
                    if (live_frame.width != scene.width || live_frame.height != scene.height)
                        throw std::invalid_argument("typed scene channel extent differs from the asset catalog");
                    live_world_covered = false;
                    if (live_frame.hud_only && (!live_input.world_id || title_over_scene)) {
                        live_frame_held = false;
                        continue;
                    }
                    if (live_frame.hud_only) {
                        live_title = false;
                    } else {
                        if (!requested_room_projection && greenhouse_preview && game_assets && live_frame.room_shade &&
                            live_frame.room_shade->strength > 0.f) {
                            requested_room_projection = true;
                            room_projection = std::async(std::launch::async, [romfs = *game_assets] {
                                return read_indoor_projection_texture(romfs);
                            });
                        }
                        if (live_frame.room_probe && reflection_probe && game_assets) {
                            if (!requested_room_proxies) {
                                room_proxies = std::async(std::launch::async, [romfs = *game_assets] {
                                    GameAssetArchive archive(romfs, fish2_probe_room);
                                    RoomProxySources sources;
                                    for (size_t i = 0; i < sources.size(); ++i)
                                        sources[i] = archive.room_probe_proxy(room_probe_proxies[i].id);
                                    return sources;
                                });
                                requested_room_proxies = true;
                            }
                            if (room_proxies.valid() && room_proxies.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
                                const auto sources = room_proxies.get();
                                if (std::ranges::all_of(sources, [](const auto& source) { return source.has_value(); })) {
                                    for (size_t i = 0; i < sources.size(); ++i)
                                        renderer.register_room_probe_proxy(room_probe_proxies[i].id, *sources[i]);
                                } else std::cerr << "Unavailable authored room probe geometry\n";
                            }
                        } else if (!reflection_probe) live_frame.room_probe.reset();
                        live_title = progress.phase == scene_status::Phase::title && live_frame.id >= progress.frame;
                        if (live_title) begin_asset_transition();
                        if (!reflection_probe) live_frame.home_room_probe.reset();
                        if (!greenhouse_probe_assets || live_title) live_frame.room_probe_scene.reset();
                        if (greenhouse_probe_assets) {
                            greenhouse_probe_assets->request(live_frame.room_probe_scene ? &*live_frame.room_probe_scene : nullptr);
                            if (live_frame.room_probe_scene)
                                greenhouse_probe_assets->poll(renderer);
                        }
                        if (home_probe_assets) {
                            home_probe_assets->request(!live_title && live_frame.home_room_probe ? &*live_frame.home_room_probe : nullptr);
                            home_probe_assets->poll(renderer);
                        }
                        std::optional<LiveUploadView> approaching;
                        if (furniture && !live_title) {
                            const auto scene_view = furniture->scene_view(live_frame);
                            const bool superseded = first_view.source_is_superseded(live_frame.id);
                            const bool shoreline_needed = !superseded && island_layout &&
                                                          island_layout->shoreline_transition_needed(live_frame);
                            if (shoreline_needed) first_view.require_preparation();
                            bool preparing = first_view.needs_readiness(scene_view);
                            if (preparing) begin_asset_transition();
                            if (const auto camera = lookahead.observe(live_frame.id, live_frame.camera,
                                    !preparing && !loading_objects && !superseded && !scene_view.indoors))
                                approaching.emplace(live_frame, *camera);
                            size_t waiting = 0;
                            size_t manifest_waiting = 0;
                            bool shoreline_waiting = false;
                            bool required_readiness_progress = false;
                            if (!superseded) {
                                const auto prioritize = [&] {
                                    const auto* ahead = approaching && !preparing ? &*approaching : nullptr;
                                    waiting = furniture->prioritize_view(live_frame, loading_objects, ahead);
                                    manifest_waiting = 0;
                                    if (preparing) {
                                        if (terrain) manifest_waiting += terrain->prepare_view(live_frame);
                                        if (world_models) manifest_waiting += world_models->prepare_view(live_frame);
                                    }
                                };
                                // Give the other decode workers the upcoming view before submitting coast slices.
                                prioritize();
                                if (island_layout) {
                                    if (shoreline_needed) show_status(scene_status::Phase::loading, live_frame.id);
                                    const auto shore = island_layout->prepare_shoreline(renderer, live_meshes, texture_staging, live_frame,
                                        visible_status == scene_status::Phase::loading);
                                    if (shore.attempted_upload) {
                                        // Take a fresh scene sample after synchronous transition work.
                                        live_frame_held = true;
                                        continue;
                                    }
                                    shoreline_waiting = shore.pending;
                                    if (shoreline_waiting && !preparing) {
                                        first_view.require_preparation();
                                        begin_asset_transition();
                                        preparing = true;
                                        approaching.reset();
                                        prioritize();
                                    }
                                }
                                if (preparing) {
                                    const auto required = LiveUploadScope::required;
                                    const bool furniture_uploaded = furniture->poll(renderer, live_meshes, required, SIZE_MAX,
                                                                                    texture_staging);
                                    const bool terrain_progress = terrain && terrain->poll(renderer, live_meshes, required, texture_staging);
                                    const bool world_progress = world_models && world_models->poll(renderer, live_meshes, required, texture_staging);
                                    required_readiness_progress = furniture_uploaded || terrain_progress || world_progress;
                                    if (required_readiness_progress) prioritize();
                                }
                            }
                            if (preparing && !superseded && !scene_view.indoors &&
                                live_frame.park_sky && visible_status == scene_status::Phase::loading) {
                                const auto start = performance_counter_ns();
                                std::optional<DrumParameters> drum;
                                if (const auto& source = live_frame.deformation)
                                    drum = DrumParameters{std::to_array(source->wave), std::to_array(source->drum)};
                                std::optional<GrassParameters> grass;
                                if (const auto& source = live_frame.grass)
                                    grass = GrassParameters{std::to_array(source->project_u), std::to_array(source->project_v),
                                        std::to_array(source->uv0), std::to_array(source->uv1), source->season};
                                const ParkProbeTerrainInputs probe{live_frame.park_sky, live_frame.park_probe_sky,
                                    live_frame.park_probe_surface, live_frame.lighting, grass, drum, live_frame.entrance,
                                    live_frame.park_ground_light};
                                if (const auto warmed = renderer.prewarm_outdoor_scene(live_frame.camera, probe,
                                        live_frame.park_clouds, live_frame.park_facade_controls); warmed) {
                                    std::cout << "live outdoor prewarm source=" << live_frame.id
                                              << " elapsed_ns=" << performance_counter_ns() - start
                                              << " sky=" << warmed.sky << " probe_targets=" << warmed.probe_targets
                                              << " probe_terrain=" << warmed.probe_terrain << " probe_clouds=" << warmed.probe_clouds
                                              << " park_materials=" << warmed.park_materials
                                              << " probe_atlas=" << warmed.probe_atlas << '\n';
                                    // Refresh the held source after synchronous pipeline creation.
                                    live_frame_held = true;
                                    continue;
                                }
                            }
                            const auto required_assets = waiting + manifest_waiting + shoreline_waiting;
                            const auto decision = first_view.evaluate(live_frame.id, scene_view, required_assets);
                            if (streamed_archives && (decision.started_wait || decision.finished_wait)) {
                                const auto info = streamed_archives->stats();
                                std::osyncstream(std::cout) << "live first view archives phase=" << (decision.started_wait ? "wait" : "ready")
                                          << " frame=" << live_frame.id << " opened=" << info.opens << " reused=" << info.hits
                                          << " retained_bytes=" << info.retained_bytes << '\n';
                            }
                            if (decision.started_wait)
                                std::osyncstream(std::cout) << "live first view waiting frame=" << live_frame.id
                                          << " assets=" << required_assets << " indoors=" << scene_view.indoors
                                          << " manifest=" << manifest_waiting << " shoreline=" << shoreline_waiting << std::endl;
                            if (decision.hold) {
                                if (channel_closed && decision.superseded) break;
                                live_frame_held = true;
                                show_status(scene_status::Phase::loading, live_frame.id);
                                // Recheck the latest view while draining required uploads. A worker can
                                // wake this wait before the producer publishes another camera frame.
                                if (!next.frame && !required_readiness_progress)
                                    wait_for_channel(*follow, false, first_view_changed.get());
                                continue;
                            }
                            if (decision.finished_wait)
                                std::osyncstream(std::cout) << "live first view ready frame=" << live_frame.id
                                          << " indoors=" << scene_view.indoors << std::endl;
                        }
                        if (terrain) terrain->resolve(live_frame, approaching ? &*approaching : nullptr);
                        if (world_models) world_models->resolve(live_frame, approaching ? &*approaching : nullptr);
                        if (island_layout) live_world_covered = island_layout->resolve(live_frame);
                        if (furniture) furniture->resolve(live_frame, live_meshes, fishing_line_mesh);
                    }
                    live_frame_held = false;
                    scene_received = received;
                    const auto start_streamed_atlas = [&](size_t index, uint32_t slot, LiveHudAtlas::Kind kind,
                                                          std::optional<uint32_t> warm_with = {}) {
                        if (!hud_atlases[index] && game_assets &&
                            std::ranges::any_of(live_frame.sprites, [slot, warm_with](const auto& sprite) {
                                return sprite.texture == slot || sprite.texture == warm_with;
                            })) {
                            hud_atlases[index].emplace(*game_assets, std::filesystem::path{}, slot, kind);
                        }
                    };
                    start_streamed_atlas(diy_atlas_index, diy_recipe_atlas::texture, LiveHudAtlas::Kind::diy_recipes);
                    start_streamed_atlas(runtime_phone_atlas_index, phone_atlas::runtime_texture,
                                         LiveHudAtlas::Kind::nook_phone);
                    start_streamed_atlas(critterpedia_atlas_index, critterpedia_atlas::texture,
                                         LiveHudAtlas::Kind::critterpedia);
                    start_streamed_atlas(nook_miles_atlas_index, nook_miles_atlas::texture,
                                         LiveHudAtlas::Kind::nook_miles);
                    start_streamed_atlas(passport_atlas_index, passport_atlas::texture,
                                         LiveHudAtlas::Kind::passport);
                    start_streamed_atlas(software_keyboard_atlas_index, software_keyboard_atlas::texture,
                                         LiveHudAtlas::Kind::software_keyboard);
                    if (live_minimap)
                        start_streamed_atlas(map_facilities_atlas_index, map_facility_atlas::texture,
                                             LiveHudAtlas::Kind::map_facilities, phone_atlas::runtime_texture);
                    start_streamed_atlas(camera_guide_atlas_index, camera_guide_atlas::texture,
                                         LiveHudAtlas::Kind::camera_guide, phone_atlas::runtime_texture);
                    const auto grade = std::ranges::find_if(live_frame.sprites, [](const auto& sprite) {
                        return camera_filter_atlas::is_marker(sprite.texture);
                    });
                    const auto grade_marker = grade == live_frame.sprites.end() ? camera_filter_atlas::marker_base : grade->texture;
                    start_streamed_atlas(camera_filter_atlas_index, grade_marker,
                                         LiveHudAtlas::Kind::camera_filter, phone_atlas::runtime_texture);
                    std::erase_if(live_frame.sprites, [](const auto& sprite) { return camera_filter_atlas::is_marker(sprite.texture); });
                    start_streamed_atlas(tool_ring_atlas_index, tool_ring_atlas::texture, LiveHudAtlas::Kind::tool_ring);
                    start_streamed_atlas(home_storage_atlas_index, home_storage_atlas::texture, LiveHudAtlas::Kind::home_storage);
                    start_streamed_atlas(wardrobe_atlas_index, wardrobe_atlas::texture, LiveHudAtlas::Kind::wardrobe);
                    if (keyboard)
                        keyboard->editing(std::ranges::any_of(live_frame.sprites, [](const auto& sprite) {
                            return sprite.texture == software_keyboard_atlas::texture;
                        }));
                    auto texture_limit = std::max(catalog_textures, island_layout ? island_layout->texture_limit() : 0);
                    if (uploading_atlas && uploading_atlas->publish(renderer, texture_staging))
                        uploading_atlas = nullptr;
                    for (auto& atlas : hud_atlases) {
                        if (!atlas) continue;
                        atlas->resolve(live_frame);
                        texture_limit = std::max(texture_limit, atlas->texture_limit());
                    }
                    if (passport_photo) {
                        passport_photo->resolve(live_frame, renderer);
                        texture_limit = std::max(texture_limit, passport_photo->texture_limit());
                    }
                    if (diy_thumbnails) {
                        diy_thumbnails->publish(renderer, texture_staging);
                        diy_thumbnails->resolve(live_frame);
                        texture_limit = std::max(texture_limit, diy_thumbnails->texture_limit());
                    }
                    if (furniture) furniture->resolve_menu_preview(live_frame, live_meshes);
                    else live_frame.menu_preview.reset();
                    copy_viewer_frame(live_input, live_frame, live_meshes, texture_limit);
                    const auto& filter = hud_atlases[camera_filter_atlas_index];
                    live_input.camera_filter.reset();
                    if (const auto texture = filter ? filter->texture() : std::nullopt;
                        texture && camera_filter_atlas::is_marker(grade_marker))
                        live_input.camera_filter = CameraFilter{*texture, grade_marker - camera_filter_atlas::marker_base};
                    if (live_title) {
                        title_source_frame = progress.frame;
                        live_input.sprites.push_back(viewer_status_sprite(uint32_t(catalog_textures), progress.phase));
                    }
                    live_frame_pending = true;
                }
                const auto& input = live_frame_pending ? live_input : (playback ? playback->current() : static_input);
                PresentStages stages{};
                if (presenter.frame(renderer, input, window.resized, live_frame_pending && stages_path ? &stages : nullptr,
                                    live_frame_pending && live_world_covered)) {
                    ++frames;
                    if (playback) std::cout << "stream_frame=" << playback->presented() << '\n';
                    if (live_frame_pending) {
                        if (!live_title) {
                            if (loading_objects && !live_frame.hud_only) {
                                loading_objects = false;
                                if (furniture) furniture->finish_view_loading();
                                if (terrain) terrain->set_loading(false);
                                if (world_models) world_models->set_loading(false);
                            }
                            background_uploads.presented(scene_received);
                        }
                        if (camera_path) {
                            // Preserve the NXC1 layout for existing trace readers.
                            const uint64_t row[]{input.id, performance_counter_ns(), 0, 0};
                            if (!camera_trace.write(reinterpret_cast<const char*>(row), sizeof row) ||
                                !camera_trace.write(reinterpret_cast<const char*>(input.camera.data()), sizeof input.camera))
                                throw std::runtime_error("cannot write the viewer camera trace");
                        }
                        if (deadline_path) {
                            presenter.wait_transfer();
                            const uint64_t complete = performance_counter_ns();
                            const uint64_t row[]{live_input.id, scene_received, complete};
                            if (!deadline_trace.write(reinterpret_cast<const char*>(row), sizeof row))
                                throw std::runtime_error("cannot write the viewer deadline trace");
                            if (stages_path) {
                                const auto gpu = renderer.completed_gpu_timing();
                                const auto nanoseconds = [](std::optional<double> ms) {
                                    return ms ? static_cast<uint64_t>(*ms * 1'000'000) : UINT64_MAX;
                                };
                                const uint64_t row[]{live_input.id, scene_received, stages.begin, stages.previous_frame_ready,
                                                     stages.image_acquired, stages.render_submitted, stages.transfer_submitted,
                                                     stages.present_queued, complete,
                                                     nanoseconds(gpu ? std::optional{gpu->frame_ms} : std::nullopt),
                                                     nanoseconds(gpu ? gpu->shadow_casters_ms : std::nullopt)};
                                if (!stage_trace.write(reinterpret_cast<const char*>(row), sizeof row))
                                    throw std::runtime_error("cannot write the viewer presentation stage trace");
                            }
                        }
                        std::osyncstream(std::cout) << "live_frame=" << live_input.id << '\n';
                        if (live_title && !title_over_scene) {
                            if (visible_status != scene_status::Phase::title)
                                std::cout << "live_status=title source=" << title_source_frame << '\n';
                            std::cout << "live_title_frame=" << live_input.id << std::endl;
                        }
                        live_frame_pending = false;
                        title_over_scene = live_title;
                        if (live_title) visible_status = scene_status::Phase::title;
                        else visible_status.reset();
                    }
                }
            }
        } catch (...) {
            vkDeviceWaitIdle(presenter.context.device);
            throw;
        }
        presenter.drain();
        if (frustum_cull)
            std::cout << "geometry_draws=" << presenter.geometry_draws << " culled_instances="
                      << presenter.culled_instances << '\n';
        if (shadows) {
            std::cout << "shadow_frames=" << presenter.shadow_frames << " shadow_draws=" << presenter.shadow_draws << '\n';
            if (material_shadows)
                std::cout << "material_shadow_park_draws=" << presenter.material_shadow_park_draws
                          << " material_shadow_terrain_draws=" << presenter.material_shadow_terrain_draws << '\n';
            std::cout << "shadow_only_draws=" << presenter.shadow_only_draws << " shadow_triangles=" << presenter.shadow_triangles << '\n';
            std::cout << "shadow_projection_refits=" << presenter.shadow_projection_refits << '\n';
            std::cout << "culled_shadow_casters=" << presenter.culled_shadow_casters << '\n';
        }
        if (follow) {
            std::cout << "scene_channel_version=" << follow->transport_version() << '\n';
            std::cout << "recovered_scene_frames=" << recovered_scene_frames << '\n';
            const auto usage = renderer.streamed_asset_usage();
            std::cout << "streamed_asset_bytes=" << usage.bytes
                      << " reused_texture_images=" << usage.reused_textures << '\n';
        }
        std::cout << "presented_frames=" << frames << '\n';
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "native_scene_viewer: " << error.what() << '\n';
        return 1;
    }
}
