#include "viewer_album_capture.h"

#include <wincodec.h>
#include <wrl/client.h>

#include <chrono>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <syncstream>

namespace native_scene {
namespace {

struct ComApartment {
    ComApartment() {
        if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) throw std::runtime_error("cannot start PNG writer");
    }
    ~ComApartment() { CoUninitialize(); }
};

void check_write(HRESULT result) {
    if (FAILED(result)) throw std::runtime_error("PNG encoder failed, HRESULT " + std::to_string(uint32_t(result)));
}

void save_photo(const album_capture::Request& request, VkExtent2D extent, std::vector<uint8_t> pixels) {
    std::filesystem::path temporary;
    try {
        const auto end = std::ranges::find(request.path, '\0');
        if (end == request.path.begin() || end == request.path.end()) throw std::runtime_error("invalid album filename");
        const auto output = std::filesystem::u8path(request.path.begin(), end);
        if (!output.is_absolute() || output.parent_path().filename() != L"screenshots" || output.extension() != L".png")
            throw std::runtime_error("invalid album output location");
        std::filesystem::create_directories(output.parent_path());
        temporary = output;
        temporary += L".writing-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(request.frame);
        for (size_t i = 0; i < pixels.size(); i += 4) {
            std::swap(pixels[i], pixels[i + 2]);
            pixels[i + 3] = 255;
        }
        {
            ComApartment apartment;
            using Microsoft::WRL::ComPtr;
            ComPtr<IWICImagingFactory> factory;
            ComPtr<IWICStream> stream;
            ComPtr<IWICBitmapEncoder> encoder;
            ComPtr<IWICBitmapFrameEncode> frame;
            check_write(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                         IID_PPV_ARGS(factory.GetAddressOf())));
            check_write(factory->CreateStream(stream.GetAddressOf()));
            check_write(stream->InitializeFromFilename(temporary.c_str(), GENERIC_WRITE));
            check_write(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, encoder.GetAddressOf()));
            check_write(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache));
            check_write(encoder->CreateNewFrame(frame.GetAddressOf(), nullptr));
            check_write(frame->Initialize(nullptr));
            check_write(frame->SetSize(extent.width, extent.height));
            auto format = GUID_WICPixelFormat32bppBGRA;
            check_write(frame->SetPixelFormat(&format));
            if (!IsEqualGUID(format, GUID_WICPixelFormat32bppBGRA)) throw std::runtime_error("wrong PNG pixel format");
            check_write(frame->WritePixels(extent.height, extent.width * 4, UINT(pixels.size()), pixels.data()));
            check_write(frame->Commit());
            check_write(encoder->Commit());
        }
        if (!MoveFileExW(temporary.c_str(), output.c_str(), 0))
            throw std::runtime_error("cannot finish album file, Windows error " + std::to_string(GetLastError()));
        std::osyncstream(std::cout) << "live album saved source=" << request.frame << " path=" << request.path.data() << '\n';
    } catch (const std::exception& error) {
        std::error_code ignored;
        if (!temporary.empty()) std::filesystem::remove(temporary, ignored);
        std::osyncstream(std::cerr) << "live album write failed source=" << request.frame << " error=" << error.what() << '\n';
    }
}

void check_readback(VkResult result) {
    if (result != VK_SUCCESS) throw std::runtime_error("Vulkan album readback failed, result " + std::to_string(result));
}

} // namespace

struct LiveAlbumCapture::Readback {
    explicit Readback(VkDevice device) : device(device) {}
    Readback(const Readback&) = delete;
    Readback& operator=(const Readback&) = delete;
    VkDevice device;
    VkExtent2D extent{};
    VkBuffer buffer{};
    VkDeviceMemory memory{};
    void* mapping{};
    size_t bytes{};

    ~Readback() {
        if (mapping) vkUnmapMemory(device, memory);
        if (buffer) vkDestroyBuffer(device, buffer, nullptr);
        if (memory) vkFreeMemory(device, memory, nullptr);
    }

    void allocate(VkPhysicalDevice physical, VkExtent2D size) {
        const auto total = uint64_t(size.width) * size.height * 4;
        if (!total || total > UINT32_MAX) throw std::runtime_error("invalid album frame extent");
        extent = size;
        bytes = size_t(total);
        const VkBufferCreateInfo create{.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = total,
                                         .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT};
        check_readback(vkCreateBuffer(device, &create, nullptr, &buffer));
        VkMemoryRequirements requirements{};
        vkGetBufferMemoryRequirements(device, buffer, &requirements);
        VkPhysicalDeviceMemoryProperties properties{};
        vkGetPhysicalDeviceMemoryProperties(physical, &properties);
        constexpr auto required = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        uint32_t selected = UINT32_MAX;
        for (uint32_t i = 0; i < properties.memoryTypeCount; ++i) {
            const auto flags = properties.memoryTypes[i].propertyFlags;
            if (!(requirements.memoryTypeBits & (1u << i)) || (flags & required) != required) continue;
            if (selected == UINT32_MAX) selected = i;
            if (flags & VK_MEMORY_PROPERTY_HOST_CACHED_BIT) { selected = i; break; }
        }
        if (selected == UINT32_MAX) throw std::runtime_error("no coherent host buffer for album pixels");
        const VkMemoryAllocateInfo allocation{.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
            .allocationSize = requirements.size, .memoryTypeIndex = selected};
        check_readback(vkAllocateMemory(device, &allocation, nullptr, &memory));
        check_readback(vkBindBufferMemory(device, buffer, memory, 0));
        check_readback(vkMapMemory(device, memory, 0, VK_WHOLE_SIZE, 0, &mapping));
    }
};

LiveAlbumCapture::LiveAlbumCapture(std::wstring_view channel, VulkanDeviceContext device)
    : channel_(channel, true), device_(device) {}

LiveAlbumCapture::~LiveAlbumCapture() = default;

void LiveAlbumCapture::record(VkCommandBuffer commands, VulkanSceneImage source, uint64_t frame) {
    if (!frame || pending_) return;
    if (!request_) request_ = channel_.take();
    if (!request_ || frame < request_->frame) return;
    const auto request = *request_;
    request_.reset();
    // The title hides the guide throughout the shutter transition. Avoid saving a later gameplay view.
    if (frame - request.frame > 4) {
        std::cerr << "live album missed photo source=" << request.frame << " current=" << frame << '\n';
        return;
    }
    if (source.format != VK_FORMAT_R8G8B8A8_UNORM || source.layout != VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL) return;
    if (!readback_ || readback_->extent.width != source.extent.width || readback_->extent.height != source.extent.height) {
        try {
            auto next = std::make_unique<Readback>(device_.device);
            next->allocate(device_.physical, source.extent);
            readback_ = std::move(next);
        } catch (const std::exception& error) {
            std::cerr << "live album could not allocate source=" << request.frame << " error=" << error.what() << '\n';
            return;
        }
    }
    const VkBufferImageCopy copy{.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
        .imageExtent = {source.extent.width, source.extent.height, 1}};
    vkCmdCopyImageToBuffer(commands, source.image, source.layout, readback_->buffer, 1, &copy);
    const VkBufferMemoryBarrier host{.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER,
        .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, .dstAccessMask = VK_ACCESS_HOST_READ_BIT,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .buffer = readback_->buffer, .size = VK_WHOLE_SIZE};
    vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
                         0, 0, nullptr, 1, &host, 0, nullptr);
    pending_ = request;
    std::cout << "live album captured request=" << request.frame << " source=" << frame << '\n';
}

void LiveAlbumCapture::finish_transfer() {
    if (!pending_) return;
    const auto request = *pending_;
    pending_.reset();
    std::erase_if(writes_, [](auto& write) { return write.wait_for(std::chrono::seconds{0}) == std::future_status::ready; });
    if (writes_.size() == 8) {
        std::cerr << "live album PNG queue is full source=" << request.frame << '\n';
        return;
    }
    try {
        const auto* pixels = static_cast<const uint8_t*>(readback_->mapping);
        writes_.push_back(std::async(std::launch::async, save_photo, request, readback_->extent,
                                     std::vector<uint8_t>(pixels, pixels + readback_->bytes)));
    } catch (const std::exception& error) {
        std::cerr << "live album could not queue PNG source=" << request.frame << " error=" << error.what() << '\n';
    }
}

} // namespace native_scene
