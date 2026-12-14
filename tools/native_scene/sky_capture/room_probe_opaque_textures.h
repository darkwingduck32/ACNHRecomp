#pragma once

#include "../game_asset.h"
#include "room_probe_opaque_asset.h"
#include "room_probe_cliff_fringe.h"
#include "room_probe_grass_asset.h"
#include "room_probe_grass_xlu.h"
#include "room_probe_soil_road.h"
#include "room_probe_window_asset.h"

#include <vulkan/vulkan.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <cstring>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace native_scene {

using RoomProbeAtlasMips = std::span<const std::span<const uint8_t>, 6>;

namespace room_probe_texture_detail {

struct Upload {
    VkFormat format;
    uint32_t width, height;
    uint32_t block_extent, block_bytes;
    VkSamplerAddressMode address_v;
    VkComponentMapping channels;
    bool anisotropy;
    std::vector<std::span<const uint8_t>> mips;
    VkSamplerAddressMode address_u = VK_SAMPLER_ADDRESS_MODE_REPEAT;
};

inline Upload material_upload(const Texture& texture, VkFormat format, VkComponentMapping channels, bool mirror_v = false,
                              bool home_wall = false) {
    const bool is_normal = format == VK_FORMAT_BC5_SNORM_BLOCK;
    const bool srgb = format == VK_FORMAT_BC1_RGBA_SRGB_BLOCK;
    if (texture.bc5_signed != is_normal || texture.bc1 == is_normal || texture.bc7 || texture.srgb != srgb ||
        texture.clamp || texture.clamp_v != home_wall || texture.repeat_v || !texture.anisotropic_4x ||
        texture.lower_mips.size() + 1 != std::bit_width(std::max(texture.width, texture.height)))
        throw std::invalid_argument("Unexpected opaque room texture encoding, mip chain or sampler");
    Upload upload{format, texture.width, texture.height, 4, is_normal ? 16u : 8u,
                  home_wall ? VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE :
                  mirror_v ? VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT : VK_SAMPLER_ADDRESS_MODE_REPEAT,
                  channels, true, {texture.rgba}};
    for (const auto& mip : texture.lower_mips) upload.mips.emplace_back(mip);
    return upload;
}

inline std::array<Upload, 3> material_uploads(const RoomProbeOpaqueSource& source) {
    constexpr VkComponentMapping normal{VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_G,
                                         VK_COMPONENT_SWIZZLE_ZERO, VK_COMPONENT_SWIZZLE_ONE};
    constexpr VkComponentMapping mix_rgbb{VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_G,
                                           VK_COMPONENT_SWIZZLE_B, VK_COMPONENT_SWIZZLE_B};
    const auto mix = source.material.profile == RoomProbeOpaqueProfile::cutout_foliage ? normal : mix_rgbb;
    return {material_upload(source.albedo, VK_FORMAT_BC1_RGBA_SRGB_BLOCK, {}),
            material_upload(source.normal, VK_FORMAT_BC5_SNORM_BLOCK, normal),
            material_upload(source.mix, VK_FORMAT_BC1_RGBA_UNORM_BLOCK, mix, source.material.mirror_mix_v)};
}

inline Upload opacity_upload(const RoomProbeOpacity& source) {
    if (source.mips.size() != std::bit_width(std::max(source.width, source.height)))
        throw std::invalid_argument("Incomplete original BC4 room opacity mip chain");
    constexpr VkComponentMapping red{VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_R,
                                      VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_R};
    Upload result{VK_FORMAT_BC4_UNORM_BLOCK, source.width, source.height, 4, 8,
                  VK_SAMPLER_ADDRESS_MODE_REPEAT, red, true, {}};
    for (const auto& mip : source.mips) result.mips.emplace_back(mip);
    return result;
}

inline std::array<Upload, 5> home_finish_uploads(const HomeRoomProbeSurface& source) {
    constexpr VkComponentMapping normal{VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_G,
                                         VK_COMPONENT_SWIZZLE_ZERO, VK_COMPONENT_SWIZZLE_ONE};
    const auto block_upload = [](const HomeRoomProbeBlockMap& map) {
        if (map.mips.size() != std::bit_width(std::max(map.width, map.height)))
            throw std::invalid_argument("Incomplete original Home BC4 mip chain");
        constexpr auto red = VK_COMPONENT_SWIZZLE_R;
        Upload upload{VK_FORMAT_BC4_UNORM_BLOCK, map.width, map.height, 4, 8,
                      map.clamp_v ? VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE : VK_SAMPLER_ADDRESS_MODE_REPEAT,
                      {red, red, red, red}, true, {}};
        for (const auto& mip : map.mips) upload.mips.emplace_back(mip);
        return upload;
    };
    const bool wall = source.wall_height.has_value();
    if (wall == source.floor_gradation.has_value())
        throw std::invalid_argument("Ambiguous Home finish texture profile");
    return {material_upload(source.maps[0], VK_FORMAT_BC1_RGBA_SRGB_BLOCK, {}, false, wall),
            material_upload(source.maps[1], VK_FORMAT_BC5_SNORM_BLOCK, normal, false, wall),
            material_upload(source.maps[2], VK_FORMAT_BC1_RGBA_UNORM_BLOCK, {}, false, wall),
            block_upload(source.occlusion), block_upload(wall ? *source.wall_height : *source.floor_gradation)};
}

inline Upload atlas_upload(RoomProbeAtlasMips mips) {
    return {VK_FORMAT_R16G16B16A16_SFLOAT, 512, 256, 1, 8,
            VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT, {}, false, {mips.begin(), mips.end()}};
}

inline std::array<Upload, 2> window_uploads(const RoomProbeWindowAsset& source) {
    const auto& gradient = source.gradient;
    if (gradient.width != 64 || gradient.height != 16 || !gradient.srgb || !gradient.clamp ||
        !gradient.anisotropic_4x || gradient.bc1 || gradient.bc4 || gradient.bc5_signed ||
        gradient.bc7 || !gradient.lower_mips.empty())
        throw std::invalid_argument("Unexpected original room window gradient layout");
    constexpr VkComponentMapping rgb_one{VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_G,
                                         VK_COMPONENT_SWIZZLE_B, VK_COMPONENT_SWIZZLE_ONE};
    constexpr VkComponentMapping red{VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_R,
                                     VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_R};
    constexpr auto clamp = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    Upload mask{VK_FORMAT_BC4_UNORM_BLOCK, source.mask_extent, source.mask_extent, 4, 8, clamp, red, true, {}};
    for (const auto& mip : source.emission_mask) mask.mips.emplace_back(mip);
    return {Upload{VK_FORMAT_R8G8B8A8_SRGB, gradient.width, gradient.height, 1, 4, clamp,
                   rgb_one, true, {gradient.rgba}, clamp}, std::move(mask)};
}

inline Upload ground_normal(const Texture& normal) {
    constexpr VkComponentMapping rg_one{VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_G,
                                        VK_COMPONENT_SWIZZLE_ZERO, VK_COMPONENT_SWIZZLE_ONE};
    return material_upload(normal, VK_FORMAT_BC5_SNORM_BLOCK, rg_one);
}

inline Upload ground_mix(const Texture& mix) {
    constexpr auto repeat = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    if (!mix.bc7 || mix.srgb || mix.clamp || mix.clamp_v || mix.repeat_v || !mix.anisotropic_4x ||
        mix.lower_mips.size() + 1 != std::bit_width(std::max(mix.width, mix.height)))
        throw std::invalid_argument("Unexpected original room ground BC7 mix texture");
    Upload mix_upload{VK_FORMAT_BC7_UNORM_BLOCK, mix.width, mix.height, 4, 16, repeat, {}, true, {mix.rgba}};
    for (const auto& mip : mix.lower_mips) mix_upload.mips.emplace_back(mip);
    return mix_upload;
}

inline Upload ground_palette(const Texture& texture) {
    constexpr auto clamp = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    if (!texture.srgb || !texture.clamp || texture.repeat_v || !texture.anisotropic_4x || texture.bc1 ||
        texture.bc4 || texture.bc5_signed || texture.bc7 || !texture.lower_mips.empty())
        throw std::invalid_argument("Unexpected original room ground gradation texture");
    return {VK_FORMAT_R8G8B8A8_SRGB, texture.width, texture.height, 1, 4, clamp,
            {}, true, {texture.rgba}, clamp};
}

inline std::array<Upload, 6> grass_xlu_uploads(std::span<const Texture, 6> maps) {
    const auto& mask = maps[3];
    if (maps[0].width != 256 || maps[0].height != 256 || maps[1].width != 128 || maps[1].height != 256 ||
        maps[2].width != 256 || maps[2].height != 256 || maps[4].width != 64 || maps[4].height != 48 ||
        maps[5].width != 32 || maps[5].height != 48 || mask.width != 128 || mask.height != 256 ||
        mask.lower_mips.size() != 8 || !mask.bc4 || mask.bc1 || mask.bc5_signed || mask.bc7 || mask.srgb ||
        mask.clamp || mask.clamp_v || mask.repeat_v || !mask.anisotropic_4x)
        throw std::invalid_argument("Unexpected original GrassXlu texture layout");
    constexpr VkComponentMapping red{VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_R,
                                     VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_R};
    Upload opacity{VK_FORMAT_BC4_UNORM_BLOCK, mask.width, mask.height, 4, 8,
                   VK_SAMPLER_ADDRESS_MODE_REPEAT, red, true, {mask.rgba}};
    for (const auto& mip : mask.lower_mips) opacity.mips.emplace_back(mip);
    auto edge = ground_palette(maps[5]);
    edge.channels.a = VK_COMPONENT_SWIZZLE_ONE;
    return {ground_normal(maps[0]), ground_normal(maps[1]), ground_mix(maps[2]), std::move(opacity),
            ground_palette(maps[4]), std::move(edge)};
}

inline std::array<Upload, 6> cliff_fringe_uploads(std::span<const Texture, 6> maps) {
    constexpr auto clamp = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    constexpr VkComponentMapping red{VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_R,
                                     VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_R};
    constexpr VkComponentMapping normal{VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_G,
                                        VK_COMPONENT_SWIZZLE_ZERO, VK_COMPONENT_SWIZZLE_ONE};
    constexpr VkComponentMapping mix{VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_G,
                                     VK_COMPONENT_SWIZZLE_B, VK_COMPONENT_SWIZZLE_B};
    const auto strip = [clamp](const Texture& texture, VkFormat format, uint32_t block_bytes,
                               VkComponentMapping channels) {
        if (texture.width != 1024 || texture.height != 32 || texture.srgb || texture.clamp || !texture.clamp_v ||
            texture.repeat_v || !texture.anisotropic_4x || texture.lower_mips.size() != 10 || texture.bc7 ||
            texture.bc1 != (format == VK_FORMAT_BC1_RGBA_UNORM_BLOCK) ||
            texture.bc4 != (format == VK_FORMAT_BC4_UNORM_BLOCK) ||
            texture.bc5_signed != (format == VK_FORMAT_BC5_SNORM_BLOCK))
            throw std::invalid_argument("Unexpected original cliff fringe strip texture");
        Upload upload{format, texture.width, texture.height, 4, block_bytes, clamp, channels, true, {texture.rgba}};
        for (const auto& mip : texture.lower_mips) upload.mips.emplace_back(mip);
        return upload;
    };
    if (maps[4].width != 64 || maps[4].height != 48 || maps[5].width != 32 || maps[5].height != 48)
        throw std::invalid_argument("Unexpected original cliff fringe gradation texture");
    auto edge = ground_palette(maps[5]);
    edge.channels.a = VK_COMPONENT_SWIZZLE_ONE;
    return {strip(maps[0], VK_FORMAT_BC4_UNORM_BLOCK, 8, red),
            strip(maps[1], VK_FORMAT_BC5_SNORM_BLOCK, 16, normal),
            strip(maps[2], VK_FORMAT_BC1_RGBA_UNORM_BLOCK, 8, mix),
            strip(maps[3], VK_FORMAT_BC4_UNORM_BLOCK, 8, red),
            ground_palette(maps[4]), std::move(edge)};
}

inline std::vector<VkBufferImageCopy> plan_mips(const Upload& image, VkDeviceSize& end, VkDeviceSize preferred_alignment) {
    if (!image.width || !image.height || !image.block_extent || !image.block_bytes || image.mips.empty() ||
        image.mips.size() > std::bit_width(std::max(image.width, image.height)))
        throw std::invalid_argument("Invalid opaque room texture upload layout");
    const auto alignment = std::max(preferred_alignment, VkDeviceSize{image.block_bytes});
    std::vector<VkBufferImageCopy> copies;
    copies.reserve(image.mips.size());
    for (uint32_t level = 0; level < image.mips.size(); ++level) {
        const uint32_t width = std::max(1u, image.width >> level), height = std::max(1u, image.height >> level);
        const auto block_width = (uint64_t{width} + image.block_extent - 1) / image.block_extent;
        const auto block_height = (uint64_t{height} + image.block_extent - 1) / image.block_extent;
        const auto maximum = std::numeric_limits<VkDeviceSize>::max();
        if (block_width > maximum / block_height / image.block_bytes || end > maximum - (alignment - 1))
            throw std::overflow_error("Opaque room texture upload layout overflow");
        const auto size = block_width * block_height * image.block_bytes;
        const auto offset = (end + alignment - 1) / alignment * alignment;
        if (image.mips[level].size() != size)
            throw std::invalid_argument("Opaque room texture mip has the wrong byte size");
        if (offset > maximum - size) throw std::overflow_error("Opaque room texture upload size overflow");
        copies.push_back({offset, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, level, 0, 1}, {}, {width, height, 1}});
        end = offset + size;
    }
    return copies;
}

inline VkSamplerCreateInfo sampler(const Upload& upload) {
    return {.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO, .magFilter = VK_FILTER_LINEAR,
            .minFilter = VK_FILTER_LINEAR, .mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR,
            .addressModeU = upload.address_u, .addressModeV = upload.address_v,
            .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
            .anisotropyEnable = upload.anisotropy ? VK_TRUE : VK_FALSE,
            .maxAnisotropy = upload.anisotropy ? 4.f : 1.f,
            .maxLod = static_cast<float>(upload.mips.size() - 1)};
}

}  // namespace room_probe_texture_detail

// The caller supplies a recording graphics command buffer outside a render pass.
// Keep the owner and logical device alive through all submitted uploads and draws.
// The device must enable BC compression and anisotropy before material uploads.
class RoomProbeOpaqueTextures {
public:
    RoomProbeOpaqueTextures(VkDevice device, VkPhysicalDevice physical) : device_(device), physical_(physical) {
        if (!device_ || !physical_) throw std::invalid_argument("Opaque room textures require Vulkan devices");
        vkGetPhysicalDeviceMemoryProperties(physical_, &memory_);
        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties(physical_, &properties);
        alignment_ = properties.limits.optimalBufferCopyOffsetAlignment;
        max_extent_ = properties.limits.maxImageDimension2D;
        max_anisotropy_ = properties.limits.maxSamplerAnisotropy;
    }

    RoomProbeOpaqueTextures(const RoomProbeOpaqueTextures&) = delete;
    RoomProbeOpaqueTextures& operator=(const RoomProbeOpaqueTextures&) = delete;

    ~RoomProbeOpaqueTextures() {
        release_staging();
        for (const auto& image : images_) release(image);
    }

    std::array<VkDescriptorImageInfo, 5> record_home_finish(VkCommandBuffer command, const HomeRoomProbeSurface& source) {
        require_material_features();
        const auto uploads = room_probe_texture_detail::home_finish_uploads(source);
        std::array<VkDescriptorImageInfo, 5> descriptors{};
        record(command, uploads, descriptors);
        return descriptors;
    }

    std::array<VkDescriptorImageInfo, 3> record_material(VkCommandBuffer command, const RoomProbeOpaqueSource& source) {
        if (source.material.profile == RoomProbeOpaqueProfile::cutout_foliage || source.opacity)
            throw std::invalid_argument("Cutout room materials require an opacity descriptor");
        require_material_features();
        const auto uploads = room_probe_texture_detail::material_uploads(source);
        std::array<VkDescriptorImageInfo, 3> descriptors{};
        record(command, uploads, descriptors);
        return descriptors;
    }

    // The fourth returned view is the opacity map for the standalone shader's binding 6.
    std::array<VkDescriptorImageInfo, 4> record_cutout_material(VkCommandBuffer command, const RoomProbeOpaqueSource& source) {
        if (source.material.profile != RoomProbeOpaqueProfile::cutout_foliage || !source.opacity)
            throw std::invalid_argument("Expected an original masked room material and opacity map");
        require_material_features();
        auto base = room_probe_texture_detail::material_uploads(source);
        const std::array uploads{std::move(base[0]), std::move(base[1]), std::move(base[2]),
                                 room_probe_texture_detail::opacity_upload(*source.opacity)};
        std::array<VkDescriptorImageInfo, 4> descriptors{};
        record(command, uploads, descriptors);
        return descriptors;
    }

    std::array<VkDescriptorImageInfo, 2> record_windows(VkCommandBuffer command, const RoomProbeWindowAsset& source) {
        require_material_features();
        const auto uploads = room_probe_texture_detail::window_uploads(source);
        std::array<VkDescriptorImageInfo, 2> result{};
        record(command, uploads, result);
        return result;
    }

    std::array<VkDescriptorImageInfo, 6> record_grass_xlu(
        VkCommandBuffer command, std::span<const Texture, 6> maps,
        const std::array<VkDescriptorImageInfo, 4>* shared_grass = nullptr) {
        require_material_features();
        auto uploads = room_probe_texture_detail::grass_xlu_uploads(maps);
        std::array<VkDescriptorImageInfo, 6> result{};
        if (shared_grass) {
            const auto& [normal, mix, gradation, edge] = *shared_grass;
            std::array<VkDescriptorImageInfo, 2> added{};
            const std::array new_uploads{std::move(uploads[1]), std::move(uploads[3])};
            record(command, new_uploads, added);
            result = {normal, added[0], mix, added[1], gradation, edge};
        } else {
            record(command, uploads, result);
        }
        return result;
    }

    std::array<VkDescriptorImageInfo, 6> record_cliff_fringe(
        VkCommandBuffer command, std::span<const Texture, 6> maps) {
        require_material_features();
        const auto uploads = room_probe_texture_detail::cliff_fringe_uploads(maps);
        std::array<VkDescriptorImageInfo, 6> result{};
        record(command, uploads, result);
        return result;
    }

    std::array<VkDescriptorImageInfo, 3> record_proc_grass(
        VkCommandBuffer command, std::span<const Texture, 3> maps) {
        require_material_features();
        using namespace room_probe_texture_detail;
        const auto uploads = std::array{ground_normal(maps[0]), ground_palette(maps[1]), ground_palette(maps[2])};
        std::array<VkDescriptorImageInfo, 3> result{};
        record(command, uploads, result);
        return result;
    }

    std::array<VkDescriptorImageInfo, 4> record_ground(VkCommandBuffer command, RoomProbeOpaqueProfile profile,
                                                        std::span<const Texture, 4> textures) {
        require_material_features();
        using namespace room_probe_texture_detail;
        const auto uploads = profile == RoomProbeOpaqueProfile::grass
            ? std::array{ground_normal(textures[0]), ground_mix(textures[1]), ground_palette(textures[2]), ground_palette(textures[3])}
            : std::array{ground_normal(textures[0]), ground_normal(textures[1]), ground_mix(textures[2]), ground_palette(textures[3])};
        std::array<VkDescriptorImageInfo, 4> result{};
        record(command, uploads, result);
        return result;
    }

    // Diagnostic path. Native rendering binds its existing ParkProbeAtlas descriptor directly.
    VkDescriptorImageInfo record_prior_atlas(VkCommandBuffer command, RoomProbeAtlasMips mips) {
        const auto upload = room_probe_texture_detail::atlas_upload(mips);
        VkDescriptorImageInfo result{};
        record(command, std::span(&upload, 1), std::span(&result, 1));
        return result;
    }

    VkDescriptorImageInfo record_black_seed(VkCommandBuffer command) {
        // The original BlackCube has black RGB in every direction. Opaque cube
        // materials only consume RGB, so one black texel supplies the same input.
        constexpr std::array<uint8_t, 8> black{0, 0, 0, 0, 0, 0, 0, 0x3c};
        const room_probe_texture_detail::Upload upload{VK_FORMAT_R16G16B16A16_SFLOAT, 1, 1, 1, 8,
            VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT, {}, false, {black}};
        VkDescriptorImageInfo result{};
        record(command, std::span(&upload, 1), std::span(&result, 1));
        return result;
    }

    // Call after the upload fence signals. Image and sampler descriptors remain valid.
    void release_staging() noexcept {
        for (const auto& buffer : staging_) release(buffer);
        staging_.clear();
    }

private:
    struct Image {
        VkImage handle{};
        VkDeviceMemory memory{};
        VkImageView view{};
        VkSampler sampler{};
    };

    struct Buffer {
        VkBuffer handle{};
        VkDeviceMemory memory{};
    };

    using Upload = room_probe_texture_detail::Upload;

    void require_material_features() const {
        VkPhysicalDeviceFeatures features{};
        vkGetPhysicalDeviceFeatures(physical_, &features);
        if (!features.textureCompressionBC || !features.samplerAnisotropy || max_anisotropy_ < 4.f)
            throw std::runtime_error("Opaque room materials need BC compression and 4x anisotropy");
    }

    static void check(VkResult result, const char* operation) {
        if (result != VK_SUCCESS)
            throw std::runtime_error(std::string(operation) + " failed with VkResult " + std::to_string(result));
    }

    uint32_t memory_type(uint32_t bits, VkMemoryPropertyFlags required) const {
        for (uint32_t i = 0; i < memory_.memoryTypeCount; ++i) {
            const auto flags = memory_.memoryTypes[i].propertyFlags;
            if ((bits & (1u << i)) && (flags & required) == required) return i;
        }
        throw std::runtime_error("No Vulkan memory for opaque room texture");
    }

    void release(const Image& image) const noexcept {
        if (image.sampler) vkDestroySampler(device_, image.sampler, nullptr);
        if (image.view) vkDestroyImageView(device_, image.view, nullptr);
        if (image.handle) vkDestroyImage(device_, image.handle, nullptr);
        if (image.memory) vkFreeMemory(device_, image.memory, nullptr);
    }

    void release(const Buffer& buffer) const noexcept {
        if (buffer.handle) vkDestroyBuffer(device_, buffer.handle, nullptr);
        if (buffer.memory) vkFreeMemory(device_, buffer.memory, nullptr);
    }

    void create_image(const Upload& source, Image& image, VkImageSubresourceRange range) const {
        VkFormatProperties features{};
        vkGetPhysicalDeviceFormatProperties(physical_, source.format, &features);
        constexpr VkFormatFeatureFlags needed = VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT |
                                                 VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
        if ((features.optimalTilingFeatures & needed) != needed)
            throw std::runtime_error("Opaque room image format does not support linear sampling");
        const VkImageCreateInfo create{.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
            .imageType = VK_IMAGE_TYPE_2D, .format = source.format, .extent = {source.width, source.height, 1},
            .mipLevels = range.levelCount, .arrayLayers = 1, .samples = VK_SAMPLE_COUNT_1_BIT,
            .tiling = VK_IMAGE_TILING_OPTIMAL, .usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
            .sharingMode = VK_SHARING_MODE_EXCLUSIVE, .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED};
        check(vkCreateImage(device_, &create, nullptr, &image.handle), "Create opaque room image");
        VkMemoryRequirements requirements{};
        vkGetImageMemoryRequirements(device_, image.handle, &requirements);
        const VkMemoryAllocateInfo allocation{.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
            .allocationSize = requirements.size,
            .memoryTypeIndex = memory_type(requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)};
        check(vkAllocateMemory(device_, &allocation, nullptr, &image.memory), "Allocate opaque room image memory");
        check(vkBindImageMemory(device_, image.handle, image.memory, 0), "Bind opaque room image memory");
        const VkImageViewCreateInfo view{.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = image.handle,
            .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = source.format, .components = source.channels,
            .subresourceRange = range};
        check(vkCreateImageView(device_, &view, nullptr, &image.view), "Create opaque room image view");
        const auto sampler = room_probe_texture_detail::sampler(source);
        check(vkCreateSampler(device_, &sampler, nullptr, &image.sampler), "Create opaque room sampler");
    }

    void create_staging(Buffer& buffer, VkDeviceSize size,
                        std::span<const Upload> textures, std::span<const std::vector<VkBufferImageCopy>> copies) const {
        const VkBufferCreateInfo create{.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = size,
            .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT, .sharingMode = VK_SHARING_MODE_EXCLUSIVE};
        check(vkCreateBuffer(device_, &create, nullptr, &buffer.handle), "Create opaque room staging buffer");
        VkMemoryRequirements requirements{};
        vkGetBufferMemoryRequirements(device_, buffer.handle, &requirements);
        const auto type = memory_type(requirements.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                                                  VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        const VkMemoryAllocateInfo allocation{.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
                                              .allocationSize = requirements.size, .memoryTypeIndex = type};
        check(vkAllocateMemory(device_, &allocation, nullptr, &buffer.memory), "Allocate opaque room staging memory");
        check(vkBindBufferMemory(device_, buffer.handle, buffer.memory, 0), "Bind opaque room staging memory");
        void* mapped{};
        check(vkMapMemory(device_, buffer.memory, 0, VK_WHOLE_SIZE, 0, &mapped), "Map opaque room texture upload");
        for (size_t i = 0; i < textures.size(); ++i) {
            for (size_t level = 0; level < copies[i].size(); ++level) {
                const auto pixels = textures[i].mips[level];
                std::memcpy(static_cast<uint8_t*>(mapped) + copies[i][level].bufferOffset, pixels.data(), pixels.size());
            }
        }
        vkUnmapMemory(device_, buffer.memory);
    }

    void record(VkCommandBuffer command, std::span<const Upload> textures, std::span<VkDescriptorImageInfo> output) {
        if (!command) throw std::invalid_argument("Opaque room texture upload requires a command buffer");
        images_.reserve(images_.size() + textures.size());
        staging_.reserve(staging_.size() + 1);
        std::vector<Image> images(textures.size());
        std::vector<VkImageMemoryBarrier> barriers(textures.size());
        std::vector<std::vector<VkBufferImageCopy>> copies;
        copies.reserve(textures.size());
        VkDeviceSize size = 0;
        for (const auto& texture : textures) {
            if (texture.width > max_extent_ || texture.height > max_extent_)
                throw std::invalid_argument("Opaque room texture exceeds Vulkan dimensions");
            copies.push_back(room_probe_texture_detail::plan_mips(texture, size, alignment_));
        }
        Buffer buffer;
        try {
            for (size_t i = 0; i < textures.size(); ++i) {
                const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0,
                                                    static_cast<uint32_t>(copies[i].size()), 0, 1};
                create_image(textures[i], images[i], range);
                barriers[i] = {.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                    .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
                    .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED, .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                    .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                    .image = images[i].handle, .subresourceRange = range};
            }
            create_staging(buffer, size, textures, copies);
        } catch (...) {
            release(buffer);
            for (const auto& image : images) release(image);
            throw;
        }
        images_.insert(images_.end(), images.begin(), images.end());
        staging_.push_back(buffer);

        const auto count = static_cast<uint32_t>(barriers.size());
        vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                             0, 0, nullptr, 0, nullptr, count, barriers.data());
        for (size_t i = 0; i < images.size(); ++i) {
            vkCmdCopyBufferToImage(command, buffer.handle, images[i].handle, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                   barriers[i].subresourceRange.levelCount, copies[i].data());
            auto& barrier = barriers[i];
            barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
            barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            output[i] = {images[i].sampler, images[i].view, barrier.newLayout};
        }
        vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                             0, 0, nullptr, 0, nullptr, count, barriers.data());
    }

    VkDevice device_;
    VkPhysicalDevice physical_;
    VkPhysicalDeviceMemoryProperties memory_{};
    VkDeviceSize alignment_{};
    uint32_t max_extent_{};
    float max_anisotropy_{};
    std::vector<Image> images_;
    std::vector<Buffer> staging_;
};

}  // namespace native_scene
