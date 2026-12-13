#include "park_probe_terrain.h"

#include "park_probe_atlas.h"
#include "park_probe_cube.h"

#include <algorithm>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace native_scene {
namespace {

constexpr uint32_t material_count = 2;
constexpr uint32_t atlas_choices = 3;  // Black, then both completed atlas slots.
constexpr uint32_t draw_count = park_probe_face_count * material_count;
constexpr uint32_t light_bytes = 4096 * sizeof(ParkProbeTerrainRow);
constexpr VkPipelineStageFlags shader_stages = VK_PIPELINE_STAGE_VERTEX_SHADER_BIT |
                                              VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
constexpr VkMemoryPropertyFlags host_upload = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
constexpr auto vertex_bytes = sizeof(ParkProbeTerrainMaterialDraw::vertex);
constexpr auto fragment_bytes = sizeof(ParkProbeTerrainMaterialDraw::fragment);
static_assert(vertex_bytes % 4 == 0 && fragment_bytes % 4 == 0 && vertex_bytes <= 65536 && fragment_bytes <= 65536);

struct Buffer {
    VkBuffer handle{};
    VkDeviceMemory memory{};
};

struct Image {
    VkImage handle{};
    VkDeviceMemory memory{};
    VkImageView view{};
    VkSampler sampler{};
    Buffer upload;
    std::vector<VkBufferImageCopy> copies;
    VkImageAspectFlags aspect{};
};

struct Vertex {
    std::array<float, 3> position, normal;
    ParkProbeTerrainRow tangent;
    std::array<float, 2> uv;
};

struct Geometry {
    Buffer vertex, index;
    uint32_t count{};
};

void check(VkResult result, const char* operation) {
    if (result != VK_SUCCESS)
        throw std::runtime_error(std::string(operation) + " (" + std::to_string(result) + ")");
}

VkDeviceSize aligned(VkDeviceSize size, VkDeviceSize alignment) {
    return (size + alignment - 1) & ~(alignment - 1);
}

bool sampled_layout(VkImageLayout layout) {
    return layout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL || layout == VK_IMAGE_LAYOUT_GENERAL;
}

}  // namespace

class ParkProbeTerrain::Impl {
public:
    Impl(VkPhysicalDevice physical, VkDevice device, VkRenderPass pass, bool anisotropy)
        : device_(device), pass_(pass), anisotropy_(anisotropy) {
        vkGetPhysicalDeviceMemoryProperties(physical, &memory_);
        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties(physical, &properties);
        const auto alignment = properties.limits.minUniformBufferOffsetAlignment;
        fragment_offset_ = aligned(vertex_bytes, alignment);
        material_stride_ = aligned(fragment_offset_ + fragment_bytes, alignment);
        max_anisotropy_ = std::min(4.f, properties.limits.maxSamplerAnisotropy);
    }

    ~Impl() {
        for (const auto pipeline : pipelines_) if (pipeline) vkDestroyPipeline(device_, pipeline, nullptr);
        if (pipeline_layout_) vkDestroyPipelineLayout(device_, pipeline_layout_, nullptr);
        if (descriptor_pool_) vkDestroyDescriptorPool(device_, descriptor_pool_, nullptr);
        if (descriptor_layout_) vkDestroyDescriptorSetLayout(device_, descriptor_layout_, nullptr);
        if (atlas_sampler_) vkDestroySampler(device_, atlas_sampler_, nullptr);
        for (auto& image : images_) {
            if (image.sampler) vkDestroySampler(device_, image.sampler, nullptr);
            if (image.view) vkDestroyImageView(device_, image.view, nullptr);
            if (image.handle) vkDestroyImage(device_, image.handle, nullptr);
            if (image.memory) vkFreeMemory(device_, image.memory, nullptr);
            release(image.upload);
        }
        for (auto& mesh : geometry_) {
            release(mesh.vertex);
            release(mesh.index);
        }
        release(uniform_);
        release(lights_);
    }

    void create(VkPhysicalDevice physical, const ProbeTerrainAsset& asset,
                const std::array<VkDescriptorImageInfo, 2>& prior_atlases,
                std::span<const uint32_t> vertex, std::span<const uint32_t> fragment) {
        create_geometry(geometry_[0], asset.cliff.mesh);
        create_geometry(geometry_[1], asset.grass.mesh);
        constexpr auto transfer = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        create_buffer(uniform_, material_stride_ * draw_count, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | transfer,
                      VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        create_buffer(lights_, light_bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | transfer, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);

        const auto black = create_texture(Texture{1, 1, {0, 0, 0, 255}});
        const auto white = create_texture(Texture{1, 1, {255, 255, 255, 255}});
        const std::array far_depth{1.f};
        const std::array<std::span<const std::byte>, 1> depth_mips{std::as_bytes(std::span(far_depth))};
        VkFormatProperties depth_properties{};
        vkGetPhysicalDeviceFormatProperties(physical, VK_FORMAT_D32_SFLOAT, &depth_properties);
        const bool depth_linear = depth_properties.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
        const auto shadow = create_image(1, 1, VK_FORMAT_D32_SFLOAT, depth_mips, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                                         VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, false, true, depth_linear);
        const auto cliff_albedo = create_texture(asset.cliff.albedo);
        const auto cliff_normal = create_texture(asset.cliff.normal);
        const auto cliff_mix = create_texture(asset.cliff.mix);
        const auto grass_normal = create_texture(asset.grass.normal);
        const auto grass_mix = create_texture(asset.grass.mix);
        const auto gradation = create_texture(asset.grass.gradation);
        const auto edge = create_texture(asset.grass.edge_gradation);
        atlas_sampler_ = create_sampler(VK_SAMPLER_ADDRESS_MODE_REPEAT, VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT,
                                       park_probe_atlas_levels - 1, false, false, true);

        const std::array<VkDescriptorImageInfo, atlas_choices> atlases{{
            black,
            {atlas_sampler_, prior_atlases[0].imageView, prior_atlases[0].imageLayout},
            {atlas_sampler_, prior_atlases[1].imageView, prior_atlases[1].imageLayout},
        }};
        const MaterialTextures textures{{
            {black, cliff_albedo, cliff_normal, cliff_mix, white, white, {}, shadow, white, white},
            {black, white, grass_normal, grass_mix, gradation, edge, {}, shadow, white, white},
        }};
        create_descriptors(textures, atlases);
        create_pipelines(vertex, fragment);
    }

    void record_uploads(VkCommandBuffer command) const {
        for (const auto& image : images_) {
            VkImageMemoryBarrier barrier{.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
                .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .image = image.handle,
                .subresourceRange = {image.aspect, 0, static_cast<uint32_t>(image.copies.size()), 0, 1}};
            vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                                 0, 0, nullptr, 0, nullptr, 1, &barrier);
            vkCmdCopyBufferToImage(command, image.upload.handle, image.handle, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                   static_cast<uint32_t>(image.copies.size()), image.copies.data());
            barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
            barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TRANSFER_BIT, shader_stages,
                                 0, 0, nullptr, 0, nullptr, 1, &barrier);
        }
        vkCmdFillBuffer(command, lights_.handle, 0, light_bytes, 0);
        const VkBufferMemoryBarrier light_barrier{.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER,
            .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, .dstAccessMask = VK_ACCESS_SHADER_READ_BIT,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .buffer = lights_.handle, .offset = 0, .size = light_bytes};
        vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                             0, 0, nullptr, 1, &light_barrier, 0, nullptr);
    }

    void release_uploads() noexcept {
        for (auto& image : images_) release(image.upload);
    }

    void record_updates(VkCommandBuffer command, uint32_t layer, const ParkProbeTerrainDraw& draw) const {
        const auto begin = material_stride_ * layer * material_count;
        VkBufferMemoryBarrier barrier{.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER,
            .srcAccessMask = VK_ACCESS_UNIFORM_READ_BIT, .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .buffer = uniform_.handle, .offset = begin, .size = material_stride_ * material_count};
        vkCmdPipelineBarrier(command, shader_stages, VK_PIPELINE_STAGE_TRANSFER_BIT,
                             0, 0, nullptr, 1, &barrier, 0, nullptr);
        for (uint32_t material = 0; material < material_count; ++material) {
            const auto offset = begin + material_stride_ * material;
            vkCmdUpdateBuffer(command, uniform_.handle, offset, vertex_bytes, draw[material].vertex.data());
            vkCmdUpdateBuffer(command, uniform_.handle, offset + fragment_offset_, fragment_bytes, draw[material].fragment.data());
        }
        barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_UNIFORM_READ_BIT;
        vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TRANSFER_BIT, shader_stages,
                             0, 0, nullptr, 1, &barrier, 0, nullptr);
    }

    void record_draw(VkCommandBuffer command, uint32_t layer, uint32_t atlas_choice) const {
        constexpr VkDeviceSize vertex_offset = 0;
        for (const uint32_t material : {1u, 0u}) {
            const auto& mesh = geometry_[material];
            const auto descriptor = descriptors_[atlas_choice * draw_count + layer * material_count + material];
            vkCmdBindPipeline(command, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines_[material]);
            vkCmdBindDescriptorSets(command, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_layout_, 0, 1, &descriptor, 0, nullptr);
            vkCmdBindVertexBuffers(command, 0, 1, &mesh.vertex.handle, &vertex_offset);
            vkCmdBindIndexBuffer(command, mesh.index.handle, 0, VK_INDEX_TYPE_UINT32);
            vkCmdDrawIndexed(command, mesh.count, 1, 0, 0, 0);
        }
    }

private:
    static constexpr std::array<uint32_t, 10> texture_slots{1, 3, 4, 5, 6, 7, 8, 9, 10, 11};
    using MaterialTextures = std::array<std::array<VkDescriptorImageInfo, texture_slots.size()>, material_count>;

    void release(Buffer& buffer) const noexcept {
        if (buffer.handle) vkDestroyBuffer(device_, buffer.handle, nullptr);
        if (buffer.memory) vkFreeMemory(device_, buffer.memory, nullptr);
        buffer = {};
    }

    uint32_t memory_type(uint32_t eligible, VkMemoryPropertyFlags required) const {
        for (uint32_t i = 0; i < memory_.memoryTypeCount; ++i)
            if ((eligible & (1u << i)) && (memory_.memoryTypes[i].propertyFlags & required) == required) return i;
        throw std::runtime_error("no Vulkan memory for Park probe terrain");
    }

    void create_buffer(Buffer& buffer, VkDeviceSize size, VkBufferUsageFlags usage, VkMemoryPropertyFlags properties) const {
        const VkBufferCreateInfo info{.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = size, .usage = usage,
            .sharingMode = VK_SHARING_MODE_EXCLUSIVE};
        check(vkCreateBuffer(device_, &info, nullptr, &buffer.handle), "create Park probe terrain buffer");
        VkMemoryRequirements requirements{};
        vkGetBufferMemoryRequirements(device_, buffer.handle, &requirements);
        const VkMemoryAllocateInfo allocate{.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
            .allocationSize = requirements.size, .memoryTypeIndex = memory_type(requirements.memoryTypeBits, properties)};
        check(vkAllocateMemory(device_, &allocate, nullptr, &buffer.memory), "allocate Park probe terrain buffer");
        check(vkBindBufferMemory(device_, buffer.handle, buffer.memory, 0), "bind Park probe terrain buffer");
    }

    void upload_buffer(Buffer& buffer, std::span<const std::byte> bytes, VkBufferUsageFlags usage) const {
        create_buffer(buffer, bytes.size_bytes(), usage, host_upload);
        void* mapped{};
        check(vkMapMemory(device_, buffer.memory, 0, bytes.size_bytes(), 0, &mapped), "map Park probe terrain upload");
        std::memcpy(mapped, bytes.data(), bytes.size_bytes());
        vkUnmapMemory(device_, buffer.memory);
    }

    void create_geometry(Geometry& out, const Mesh& mesh) const {
        const auto vertices = mesh.positions.size();
        if (!vertices || mesh.surface_normals.size() != vertices || mesh.surface_tangents.size() != vertices ||
            mesh.texcoords.size() != vertices || mesh.indices.empty() || mesh.indices.size() > std::numeric_limits<uint32_t>::max() ||
            std::ranges::any_of(mesh.indices, [vertices](uint32_t index) { return index >= vertices; }))
            throw std::invalid_argument("invalid Park probe terrain geometry");
        std::vector<Vertex> data;
        data.reserve(vertices);
        for (size_t i = 0; i < vertices; ++i)
            data.push_back({mesh.positions[i], mesh.surface_normals[i], mesh.surface_tangents[i], mesh.texcoords[i]});
        upload_buffer(out.vertex, std::as_bytes(std::span(data)), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
        upload_buffer(out.index, std::as_bytes(std::span(mesh.indices)), VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
        out.count = static_cast<uint32_t>(mesh.indices.size());
    }

    VkSampler create_sampler(VkSamplerAddressMode u, VkSamplerAddressMode v, uint32_t last_lod,
                             bool anisotropy, bool comparison, bool linear) const {
        const auto filter = linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
        const VkSamplerCreateInfo info{.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO, .magFilter = filter,
            .minFilter = filter, .mipmapMode = linear ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST,
            .addressModeU = u, .addressModeV = v, .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
            .anisotropyEnable = anisotropy && anisotropy_, .maxAnisotropy = max_anisotropy_,
            .compareEnable = comparison, .compareOp = VK_COMPARE_OP_ALWAYS, .maxLod = static_cast<float>(last_lod)};
        VkSampler sampler{};
        check(vkCreateSampler(device_, &info, nullptr, &sampler), "create Park probe terrain sampler");
        return sampler;
    }

    VkDescriptorImageInfo create_texture(const Texture& source) {
        if (!source.width || !source.height || source.rgba.size() != texture_payload_bytes(source) || !valid_texture_mips(source))
            throw std::invalid_argument("invalid Park probe terrain texture");
        const auto format = source.bc5_signed ? VK_FORMAT_BC5_SNORM_BLOCK :
                           (source.srgb ? VK_FORMAT_R8G8B8A8_SRGB : VK_FORMAT_R8G8B8A8_UNORM);
        std::vector<std::span<const std::byte>> mips{std::as_bytes(std::span(source.rgba))};
        for (const auto& pixels : source.lower_mips) mips.push_back(std::as_bytes(std::span(pixels)));
        const auto wrap = [](bool clamp) { return clamp ? VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE : VK_SAMPLER_ADDRESS_MODE_REPEAT; };
        return create_image(source.width, source.height, format, mips, wrap(source.clamp && !source.clamp_v),
                            wrap((source.clamp && !source.repeat_v) || source.clamp_v), source.anisotropic_4x, false, true);
    }

    VkDescriptorImageInfo create_image(uint32_t width, uint32_t height, VkFormat format,
                                       std::span<const std::span<const std::byte>> mips,
                                       VkSamplerAddressMode u, VkSamplerAddressMode v,
                                       bool anisotropy, bool comparison, bool linear) {
        auto& image = images_.emplace_back();
        image.aspect = comparison ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
        const auto levels = static_cast<uint32_t>(mips.size());
        const VkImageCreateInfo info{.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D,
            .format = format, .extent = {width, height, 1}, .mipLevels = levels, .arrayLayers = 1,
            .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL,
            .usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
            .sharingMode = VK_SHARING_MODE_EXCLUSIVE, .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED};
        check(vkCreateImage(device_, &info, nullptr, &image.handle), "create Park probe terrain texture");
        VkMemoryRequirements requirements{};
        vkGetImageMemoryRequirements(device_, image.handle, &requirements);
        const VkMemoryAllocateInfo allocate{.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
            .allocationSize = requirements.size,
            .memoryTypeIndex = memory_type(requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)};
        check(vkAllocateMemory(device_, &allocate, nullptr, &image.memory), "allocate Park probe terrain texture");
        check(vkBindImageMemory(device_, image.handle, image.memory, 0), "bind Park probe terrain texture");
        const VkImageViewCreateInfo view{.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
            .image = image.handle, .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = format,
            .subresourceRange = {image.aspect, 0, levels, 0, 1}};
        check(vkCreateImageView(device_, &view, nullptr, &image.view), "view Park probe terrain texture");
        image.sampler = create_sampler(u, v, levels - 1, anisotropy, comparison, linear);

        std::vector<std::byte> data;
        for (uint32_t level = 0; level < levels; ++level) {
            image.copies.push_back({data.size(), 0, 0, {image.aspect, level, 0, 1}, {},
                                    {std::max(1u, width >> level), std::max(1u, height >> level), 1}});
            data.insert(data.end(), mips[level].begin(), mips[level].end());
        }
        upload_buffer(image.upload, data, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
        return {image.sampler, image.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    }

    void create_descriptors(const MaterialTextures& textures, const std::array<VkDescriptorImageInfo, atlas_choices>& atlases) {
        constexpr auto texture_count = texture_slots.size();
        constexpr VkShaderStageFlags v = VK_SHADER_STAGE_VERTEX_BIT, f = VK_SHADER_STAGE_FRAGMENT_BIT;
        std::array<VkDescriptorSetLayoutBinding, 3 + texture_count> bindings{};
        bindings[0] = {0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, v, nullptr};
        bindings[1] = {2, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, f, nullptr};
        bindings[2] = {13, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, f, nullptr};
        for (size_t i = 0; i < texture_count; ++i)
            bindings[3 + i] = {texture_slots[i], VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, i ? f : v, nullptr};
        const VkDescriptorSetLayoutCreateInfo layout{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
            .bindingCount = static_cast<uint32_t>(bindings.size()), .pBindings = bindings.data()};
        check(vkCreateDescriptorSetLayout(device_, &layout, nullptr, &descriptor_layout_), "layout Park probe terrain descriptors");
        constexpr uint32_t set_count = draw_count * atlas_choices;
        const VkDescriptorPoolSize sizes[]{
            {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 2 * set_count}, {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, set_count},
            {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, texture_count * set_count},
        };
        const VkDescriptorPoolCreateInfo pool{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
            .maxSets = set_count, .poolSizeCount = static_cast<uint32_t>(std::size(sizes)), .pPoolSizes = sizes};
        check(vkCreateDescriptorPool(device_, &pool, nullptr, &descriptor_pool_), "pool Park probe terrain descriptors");
        std::array<VkDescriptorSetLayout, set_count> layouts;
        layouts.fill(descriptor_layout_);
        const VkDescriptorSetAllocateInfo allocate{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
            .descriptorPool = descriptor_pool_, .descriptorSetCount = set_count, .pSetLayouts = layouts.data()};
        check(vkAllocateDescriptorSets(device_, &allocate, descriptors_.data()), "allocate Park probe terrain descriptors");

        for (uint32_t choice = 0; choice < atlas_choices; ++choice) {
            for (uint32_t draw = 0; draw < draw_count; ++draw) {
                const auto set = descriptors_[choice * draw_count + draw];
                const auto offset = material_stride_ * draw;
                const VkDescriptorBufferInfo ranges[]{
                    {uniform_.handle, offset, vertex_bytes}, {uniform_.handle, offset + fragment_offset_, fragment_bytes},
                    {lights_.handle, 0, light_bytes},
                };
                auto samples = textures[draw % material_count];
                samples[6] = atlases[choice];
                std::array<VkWriteDescriptorSet, bindings.size()> writes{};
                for (size_t i = 0; i < 3; ++i)
                    writes[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, bindings[i].binding, 0,
                                 1, bindings[i].descriptorType, nullptr, &ranges[i]};
                for (size_t i = 0; i < texture_count; ++i)
                    writes[3 + i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, texture_slots[i], 0,
                                     1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &samples[i], nullptr};
                vkUpdateDescriptorSets(device_, static_cast<uint32_t>(writes.size()), writes.data(), 0, nullptr);
            }
        }
        const VkPipelineLayoutCreateInfo pipeline_layout{.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
            .setLayoutCount = 1, .pSetLayouts = &descriptor_layout_};
        check(vkCreatePipelineLayout(device_, &pipeline_layout, nullptr, &pipeline_layout_), "layout Park probe terrain pipelines");
    }

    void create_pipelines(std::span<const uint32_t> vertex, std::span<const uint32_t> fragment) {
        const std::array code{vertex, fragment};
        std::array<VkShaderModule, 2> shaders{};
        try {
            for (size_t i = 0; i < shaders.size(); ++i) {
                const VkShaderModuleCreateInfo shader{.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
                    .codeSize = code[i].size_bytes(), .pCode = code[i].data()};
                check(vkCreateShaderModule(device_, &shader, nullptr, &shaders[i]), "module Park probe terrain shader");
            }
            create_pipelines(shaders);
        } catch (...) {
            for (const auto shader : shaders) if (shader) vkDestroyShaderModule(device_, shader, nullptr);
            throw;
        }
        for (const auto shader : shaders) vkDestroyShaderModule(device_, shader, nullptr);
    }

    void create_pipelines(const std::array<VkShaderModule, 2>& shaders) {
        const VkVertexInputBindingDescription stream{0, sizeof(Vertex), VK_VERTEX_INPUT_RATE_VERTEX};
        const VkVertexInputAttributeDescription attributes[]{
            {0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(Vertex, position)},
            {1, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(Vertex, normal)},
            {2, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(Vertex, tangent)},
            {3, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(Vertex, uv)},
        };
        const VkPipelineVertexInputStateCreateInfo input{.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
            .vertexBindingDescriptionCount = 1, .pVertexBindingDescriptions = &stream,
            .vertexAttributeDescriptionCount = static_cast<uint32_t>(std::size(attributes)), .pVertexAttributeDescriptions = attributes};
        const VkPipelineInputAssemblyStateCreateInfo assembly{.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
            .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
        constexpr auto size = ParkProbeCube::face_size;
        const VkViewport viewport{0, 0, float(size), float(size), 0, 1};
        const VkRect2D scissor{{0, 0}, {size, size}};
        const VkPipelineViewportStateCreateInfo view{.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
            .viewportCount = 1, .pViewports = &viewport, .scissorCount = 1, .pScissors = &scissor};
        const VkPipelineRasterizationStateCreateInfo raster{.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
            .polygonMode = VK_POLYGON_MODE_FILL, .cullMode = VK_CULL_MODE_BACK_BIT,
            .frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE, .lineWidth = 1};
        const VkPipelineMultisampleStateCreateInfo samples{.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
            .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT};
        const VkPipelineDepthStencilStateCreateInfo depth{.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
            .depthTestEnable = VK_TRUE, .depthWriteEnable = VK_TRUE, .depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL};
        const VkPipelineColorBlendAttachmentState attachment{.colorWriteMask = VK_COLOR_COMPONENT_R_BIT |
            VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT};
        const VkPipelineColorBlendStateCreateInfo blend{.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
            .attachmentCount = 1, .pAttachments = &attachment};
        const VkSpecializationMapEntry material_id{0, 0, sizeof(uint32_t)};
        for (uint32_t material = 0; material < material_count; ++material) {
            const VkSpecializationInfo specification{1, &material_id, sizeof material, &material};
            const VkPipelineShaderStageCreateInfo stages[]{
                {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT,
                 shaders[0], "main", &specification},
                {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT,
                 shaders[1], "main", &specification},
            };
            const VkGraphicsPipelineCreateInfo info{.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
                .stageCount = 2, .pStages = stages, .pVertexInputState = &input, .pInputAssemblyState = &assembly,
                .pViewportState = &view, .pRasterizationState = &raster, .pMultisampleState = &samples,
                .pDepthStencilState = &depth, .pColorBlendState = &blend, .layout = pipeline_layout_, .renderPass = pass_};
            check(vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &info, nullptr, &pipelines_[material]),
                  "create Park probe terrain graphics pipeline");
        }
    }

    VkDevice device_{};
    VkRenderPass pass_{};
    VkPhysicalDeviceMemoryProperties memory_{};
    bool anisotropy_{};
    float max_anisotropy_{};
    VkDeviceSize fragment_offset_{}, material_stride_{};
    Buffer uniform_, lights_;
    std::array<Geometry, material_count> geometry_;
    std::vector<Image> images_;
    VkSampler atlas_sampler_{};
    VkDescriptorSetLayout descriptor_layout_{};
    VkDescriptorPool descriptor_pool_{};
    std::array<VkDescriptorSet, draw_count * atlas_choices> descriptors_{};
    VkPipelineLayout pipeline_layout_{};
    std::array<VkPipeline, material_count> pipelines_{};
};

ParkProbeTerrain::ParkProbeTerrain(VkPhysicalDevice physical, VkDevice device, VkRenderPass pass,
                                   VkCommandBuffer upload, const ProbeTerrainAsset& asset,
                                   const std::array<VkDescriptorImageInfo, 2>& prior_atlases,
                                   std::span<const uint32_t> vertex, std::span<const uint32_t> fragment,
                                   bool anisotropy) {
    if (!physical || !device || !pass || !upload || vertex.empty() || fragment.empty() ||
        std::ranges::any_of(prior_atlases, [](const auto& atlas) { return !atlas.imageView || !sampled_layout(atlas.imageLayout); }))
        throw std::invalid_argument("invalid Park probe terrain Vulkan inputs");
    impl_ = std::make_unique<Impl>(physical, device, pass, anisotropy);
    impl_->create(physical, asset, prior_atlases, vertex, fragment);
    impl_->record_uploads(upload);
}

ParkProbeTerrain::~ParkProbeTerrain() = default;

void ParkProbeTerrain::release_uploads() noexcept { impl_->release_uploads(); }

void ParkProbeTerrain::record_updates(VkCommandBuffer commands, uint32_t layer, const ParkProbeTerrainDraw& draw) const {
    if (!commands || layer >= park_probe_face_count) throw std::invalid_argument("invalid terrain probe layer update");
    impl_->record_updates(commands, layer, draw);
}

void ParkProbeTerrain::record_draw(VkCommandBuffer commands, uint32_t layer, std::optional<uint32_t> prior_slot) const {
    if (!commands || layer >= park_probe_face_count || (prior_slot && *prior_slot >= 2))
        throw std::invalid_argument("invalid terrain probe face draw");
    impl_->record_draw(commands, layer, prior_slot ? *prior_slot + 1 : 0);
}

}  // namespace native_scene
