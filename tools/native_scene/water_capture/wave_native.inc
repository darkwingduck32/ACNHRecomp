// Optional same-pass replacement. The caller retains the original indexed draw on every miss.
#include "wave_image_vert_spv.h"
#include "wave_image_frag_spv.h"

struct WavePipeline {
    VkPipeline pipeline = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkDescriptorSetLayout set = VK_NULL_HANDLE;
};
WavePipeline wave_pipeline;

static void wave_retire() {
    const auto device = vk_device();
    if (wave_pipeline.pipeline) p_vkDestroyPipeline(device, wave_pipeline.pipeline, nullptr);
    if (wave_pipeline.layout) p_vkDestroyPipelineLayout(device, wave_pipeline.layout, nullptr);
    if (wave_pipeline.set) p_vkDestroyDescriptorSetLayout(device, wave_pipeline.set, nullptr);
    wave_pipeline = {};
}

static bool wave_create() {
    const auto device = vk_device();
    if (wave_pipeline.pipeline) return true;
    VkDescriptorSetLayoutBinding bindings[]{
        {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
    };
    VkDescriptorSetLayoutCreateInfo sets{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    sets.bindingCount = std::size(bindings);
    sets.pBindings = bindings;
    if (p_vkCreateDescriptorSetLayout(device, &sets, nullptr, &wave_pipeline.set) != VK_SUCCESS) return false;
    constexpr VkPushConstantRange push{VK_SHADER_STAGE_FRAGMENT_BIT, 0, 36};
    VkPipelineLayoutCreateInfo layout{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    layout.setLayoutCount = 1;
    layout.pSetLayouts = &wave_pipeline.set;
    layout.pushConstantRangeCount = 1;
    layout.pPushConstantRanges = &push;
    auto shader = [&](const uint32_t* bytes, size_t size) {
        VkShaderModuleCreateInfo create{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        create.codeSize = size;
        create.pCode = bytes;
        VkShaderModule module = VK_NULL_HANDLE;
        return p_vkCreateShaderModule(device, &create, nullptr, &module) == VK_SUCCESS ? module : VK_NULL_HANDLE;
    };
    const auto vert = shader(wave_image_vert_spv, sizeof(wave_image_vert_spv));
    const auto frag = shader(wave_image_frag_spv, sizeof(wave_image_frag_spv));
    if (vert && frag && p_vkCreatePipelineLayout(device, &layout, nullptr, &wave_pipeline.layout) == VK_SUCCESS) {
        const VkPipelineShaderStageCreateInfo stages[]{
            {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, vert, "main"},
            {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, frag, "main"},
        };
        const VkPipelineVertexInputStateCreateInfo vertex{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        VkPipelineInputAssemblyStateCreateInfo triangles{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
        triangles.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
        viewport.viewportCount = viewport.scissorCount = 1;
        VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        raster.polygonMode = VK_POLYGON_MODE_FILL;
        raster.lineWidth = 1.0f;
        VkPipelineMultisampleStateCreateInfo samples{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
        samples.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        const VkPipelineColorBlendAttachmentState target{0, {}, {}, {}, {}, {}, {},
            VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT};
        VkPipelineColorBlendStateCreateInfo outputs{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        outputs.attachmentCount = 1;
        outputs.pAttachments = &target;
        const VkDynamicState states[]{VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
        dynamic.dynamicStateCount = std::size(states);
        dynamic.pDynamicStates = states;
        constexpr auto format = VK_FORMAT_R16G16_SFLOAT;
        VkPipelineRenderingCreateInfo rendering{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
        rendering.colorAttachmentCount = 1;
        rendering.pColorAttachmentFormats = &format;
        VkGraphicsPipelineCreateInfo pipeline{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
        pipeline.stageCount = std::size(stages);
        pipeline.pStages = stages;
        pipeline.pVertexInputState = &vertex;
        pipeline.pInputAssemblyState = &triangles;
        pipeline.pViewportState = &viewport;
        pipeline.pRasterizationState = &raster;
        pipeline.pMultisampleState = &samples;
        pipeline.pColorBlendState = &outputs;
        pipeline.pDynamicState = &dynamic;
        pipeline.layout = wave_pipeline.layout;
        if (render_pass_objects())
            pipeline.renderPass = compatible_render_pass(1, &format, VK_FORMAT_UNDEFINED);
        else
            pipeline.pNext = &rendering;
        if ((pipeline.renderPass || pipeline.pNext) &&
            p_vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &pipeline, nullptr,
                                        &wave_pipeline.pipeline) != VK_SUCCESS)
            wave_pipeline.pipeline = VK_NULL_HANDLE;
    }
    if (vert) p_vkDestroyShaderModule(device, vert, nullptr);
    if (frag) p_vkDestroyShaderModule(device, frag, nullptr);
    if (!wave_pipeline.pipeline) wave_retire();
    return wave_pipeline.pipeline != VK_NULL_HANDLE;
}

static const uint8_t* wave_physical(uint64_t address, size_t size) {
    const auto* data = river_gpu_bytes(address, size);
    return data && !written_overlaps(data, size) ? data : nullptr;
}

static bool wave_vertex(uint32_t location, uint32_t index, std::array<float, 2>& xy) {
    const auto& state = *g_state;
    const auto& attr = state.attribs[location];
    if (attr.stream >= state.streams.size() || attr.stream >= std::size(state.vertex_buffers)) return false;
    const auto& stream = state.streams[attr.stream];
    const auto& buffer = state.vertex_buffers[attr.stream];
    if (stream.divisor || !stream.stride || !buffer.address) return false;
    const uint64_t off = uint64_t(stream.stride) * index + attr.offset;
    const auto format = vk_vertex_format(attr.format);
    if (format == VK_FORMAT_R32G32_SFLOAT || format == VK_FORMAT_R32G32B32_SFLOAT ||
        format == VK_FORMAT_R32G32B32A32_SFLOAT) {
        if (off > buffer.size || sizeof(xy) > buffer.size - off) return false;
        const auto* data = wave_physical(buffer.address + off, sizeof(xy));
        if (!data) return false;
        std::memcpy(xy.data(), data, sizeof(xy));
        return true;
    }
    if (format == VK_FORMAT_R16G16_SFLOAT || format == VK_FORMAT_R16G16B16A16_SFLOAT) {
        std::array<uint16_t, 2> packed;
        if (off > buffer.size || sizeof(packed) > buffer.size - off) return false;
        const auto* data = wave_physical(buffer.address + off, sizeof(packed));
        if (!data) return false;
        std::memcpy(packed.data(), data, sizeof(packed));
        for (size_t i = 0; i < packed.size(); ++i) {
            switch (packed[i]) {
                case 0: case 0x8000: xy[i] = 0; break;
                case 0x3c00: xy[i] = 1; break;
                case 0xbc00: xy[i] = -1; break;
                default: return false;
            }
        }
        return true;
    }
    return false;
}

static bool wave_quad(const Cmd& command, bool flipped) {
    if (command.n != 5 || command.i[0] != 4 || command.i[1] || command.i[2] || command.i[3] != 1 ||
        command.mask > 2) return false;
    const auto stride = index_size(command.mask);
    const auto* indices = wave_physical(command.a[0], stride * 4);
    if (!indices) return false;
    std::array<uint32_t, 4> corners{};
    uint32_t corners_seen = 0;
    for (size_t i = 0; i < corners.size(); ++i) {
        uint32_t index = 0;
        std::memcpy(&index, indices + i * stride, stride);
        std::array<float, 2> position{}, uv{};
        if (!wave_vertex(0, index, position) || !wave_vertex(1, index, uv) ||
            std::abs(position[0]) != 1 || std::abs(position[1]) != 1 ||
            uv != std::array<float, 2>{(position[0] + 1) * .5f, ((flipped ? -position[1] : position[1]) + 1) * .5f})
            return false;
        corners[i] = (position[0] > 0 ? 1 : 0) | (position[1] > 0 ? 2 : 0);
        corners_seen |= 1u << corners[i];
    }
    return corners_seen == 15 && (corners[1] ^ corners[2]) == 3;
}

static bool wave_raster(const Targets& t, const VkViewport& viewport, const VkRect2D& scissor) {
    const auto& state = *g_state;
    const auto* texture = get<Texture>(t.colors[0]);
    return texture && texture->format == 0x11 && !texture->samples && !t.views.level[0] &&
           !t.views.layer[0] && !t.views.format[0] && pass_open_on(t) &&
           state.render_enable && !state.rasterizer_discard && !state.alpha_to_coverage &&
           !state.depth.depth_test && !state.depth.depth_write && !state.depth.stencil_test &&
           !state.color.blend_enable[0] && state.color.alpha_test == 8 && state.color.logic_op == 3 &&
           (state.mask.mask[0] & 3) == 3 && state.polygon.cull == 0 && state.polygon.mode == 2 &&
           viewport.x == 0 && viewport.width == 256 && viewport.minDepth == 0 && viewport.maxDepth == 1 &&
           ((viewport.y == 256 && viewport.height == -256) || (viewport.y == 0 && viewport.height == 256)) &&
           scissor.offset.x == 0 && scissor.offset.y == 0 && scissor.extent.width == 256 && scissor.extent.height == 256;
}

static bool wave_readable(const GpuImage& image, const ResolvedTexture& binding, bool red_only) {
    const auto identity = [](auto component, auto wanted) {
        return component == VK_COMPONENT_SWIZZLE_IDENTITY || component == wanted;
    };
    const auto& sampler = binding.sampler;
    return image.view && image.view_type == VK_IMAGE_VIEW_TYPE_2D && !image.alpha_from_r &&
           identity(image.swizzle.r, VK_COMPONENT_SWIZZLE_R) &&
           (red_only || identity(image.swizzle.g, VK_COMPONENT_SWIZZLE_G)) &&
           (image.layout == VK_IMAGE_LAYOUT_GENERAL || image.layout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) &&
           !binding.view.format && (!binding.view.levels || binding.view.levels == 1) &&
           (!binding.view.layers || binding.view.layers == 1) &&
           sampler.wrap[0] == 1 && sampler.wrap[1] == 1 &&
           sampler.min_filter == 5 && sampler.mag_filter == 0 && !sampler.compare_mode;
}

static bool wave_native(VkCommandBuffer cb, const Targets& targets, const Cmd& command, const ShaderInfo* vs,
                        const ShaderInfo* fs, const VkViewport& viewport, const VkRect2D& scissor) {
    static const auto* mode = std::getenv("NX_NATIVE_RIVER_WAVE_NATIVE");
    if (!mode || zero_draws_on() || temporal_object_motion_on()) return false;
    const auto draw = wave_draw(targets, vs, fs);
    if (!draw.output) return false;
    const auto observation = [&](const char* state, unsigned guards) {
        log("river-wave replace %u %s %x", draw.height ? 0u : 1u, state, guards);
        return false;
    };
    std::array<float, 8> floats;
    std::memcpy(floats.data(), draw.uniforms.data(), sizeof(floats));
    const bool valid_words = floats[0] == 1.0f / 256 && floats[1] == 1.0f / 256 &&
        (draw.height ? std::isfinite(floats[2]) && std::isfinite(floats[3]) && std::isfinite(floats[4])
                     : std::isfinite(floats[5]) && std::isfinite(floats[6]) && std::isfinite(floats[7]) &&
                       floats[6] > 0 && floats[7] > 0);
    const bool valid_raster = wave_raster(targets, viewport, scissor);
    const bool valid_quad = wave_quad(command, viewport.height < 0);
    const bool valid_input = wave_readable(*draw.inputs[0], *draw.bindings[0], draw.height) &&
        draw.inputs[0]->image != draw.output->image && draw.inputs[0]->memory != draw.output->memory &&
        (!draw.height || (wave_readable(*draw.inputs[1], *draw.bindings[1], false) &&
                          draw.inputs[1]->image != draw.output->image && draw.inputs[1]->memory != draw.output->memory));
    const unsigned guards = unsigned(valid_words) | unsigned(valid_raster) << 1 | unsigned(valid_quad) << 2 |
                            unsigned(valid_input) << 3;
    if (guards != 15) return observation("guard-miss", guards);
    if (std::strcmp(mode, "1")) return observation("forced-stock", guards);
    if (!wave_create()) return observation("pipeline-fallback", guards);
    const auto descriptor = descriptor_set(wave_pipeline.set);
    if (!descriptor) return observation("descriptor-fallback", guards);
    const size_t field = draw.height ? 1 : 0;
    const std::array<size_t, 2> order{field, 0};
    std::array<VkDescriptorImageInfo, 2> images;
    std::array<VkWriteDescriptorSet, 2> writes{};
    for (size_t i = 0; i < order.size(); ++i) {
        const auto index = order[i];
        const auto* binding = draw.bindings[index];
        const auto sampler = binding->vk_sampler ? binding->vk_sampler : sampler_for(binding->sampler, false);
        if (!sampler) return observation("sampler-fallback", guards);
        images[i] = {sampler, draw.inputs[index]->view, draw.inputs[index]->layout};
        writes[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, descriptor, uint32_t(i), 0, 1,
                     VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &images[i]};
    }
    p_vkUpdateDescriptorSets(vk_device(), std::size(writes), writes.data(), 0, nullptr);
    struct { std::array<float, 8> uniforms; uint32_t phase; } push{floats, draw.height ? 0u : 1u};
    static_assert(sizeof(push) == 36);
    p_vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, wave_pipeline.pipeline);
    p_vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, wave_pipeline.layout, 0, 1, &descriptor, 0, nullptr);
    p_vkCmdPushConstants(cb, wave_pipeline.layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(push), &push);
    p_vkCmdDraw(cb, 3, 1, 0, 0);
    pass_mark_written(1);
    log("river-wave replace %u native %x", draw.height ? 0u : 1u, guards);
    return true;
}
