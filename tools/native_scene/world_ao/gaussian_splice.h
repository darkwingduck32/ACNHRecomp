#pragma once

#include "gaussian_frag_spv.h"
#include "gaussian_vert_spv.h"

namespace native_ao {

struct GaussianPipeline {
    VkPipeline object = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkDescriptorSetLayout descriptors = VK_NULL_HANDLE;
};

struct GaussianPush {
    std::array<float, 2> texel_size;
    uint32_t axis;
};

inline GaussianPipeline gaussian_pipeline(GaussianAxis axis) {
    const VkDevice device = vk_device();
    GaussianPipeline result;
    const VkShaderModule vs = module(gaussian_vert_spv, sizeof gaussian_vert_spv);
    const VkShaderModule fs = module(gaussian_frag_spv, sizeof gaussian_frag_spv);
    const VkDescriptorSetLayoutBinding texture{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
                                                VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo set{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    set.bindingCount = 1;
    set.pBindings = &texture;
    if (vs && fs && p_vkCreateDescriptorSetLayout(device, &set, nullptr, &result.descriptors) == VK_SUCCESS) {
        const VkPushConstantRange constants{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(GaussianPush)};
        VkPipelineLayoutCreateInfo layout{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        layout.setLayoutCount = 1;
        layout.pSetLayouts = &result.descriptors;
        layout.pushConstantRangeCount = 1;
        layout.pPushConstantRanges = &constants;
        if (p_vkCreatePipelineLayout(device, &layout, nullptr, &result.layout) == VK_SUCCESS) {
            VkPipelineShaderStageCreateInfo stages[2]{{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO},
                                                      {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}};
            stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
            stages[0].module = vs;
            stages[0].pName = "main";
            stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
            stages[1].module = fs;
            stages[1].pName = "main";
            VkPipelineVertexInputStateCreateInfo input{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
            VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
            assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
            VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
            viewport.viewportCount = viewport.scissorCount = 1;
            VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
            raster.polygonMode = VK_POLYGON_MODE_FILL;
            raster.cullMode = VK_CULL_MODE_BACK_BIT;
            raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
            raster.lineWidth = 1.0f;
            VkPipelineMultisampleStateCreateInfo samples{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
            samples.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
            VkPipelineColorBlendAttachmentState output{};
            output.colorWriteMask = gaussian_mask(axis);
            VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
            blend.attachmentCount = 1;
            blend.pAttachments = &output;
            const VkDynamicState states[]{VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
            VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
            dynamic.dynamicStateCount = std::size(states);
            dynamic.pDynamicStates = states;
            VkPipelineRenderingCreateInfo formats{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
            formats.colorAttachmentCount = 1;
            formats.pColorAttachmentFormats = &color_format;
            VkGraphicsPipelineCreateInfo create{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
            create.stageCount = std::size(stages);
            create.pStages = stages;
            create.pVertexInputState = &input;
            create.pInputAssemblyState = &assembly;
            create.pViewportState = &viewport;
            create.pRasterizationState = &raster;
            create.pMultisampleState = &samples;
            create.pColorBlendState = &blend;
            create.pDynamicState = &dynamic;
            create.layout = result.layout;
            if (render_pass_objects()) create.renderPass = compatible_render_pass(1, &color_format, VK_FORMAT_UNDEFINED);
            else create.pNext = &formats;
            if ((create.renderPass || create.pNext) &&
                    p_vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &create, nullptr, &result.object) != VK_SUCCESS)
                result.object = VK_NULL_HANDLE;
        }
    }
    if (vs) p_vkDestroyShaderModule(device, vs, nullptr);
    if (fs) p_vkDestroyShaderModule(device, fs, nullptr);
    if (!result.object) {
        if (result.layout) p_vkDestroyPipelineLayout(device, result.layout, nullptr);
        if (result.descriptors) p_vkDestroyDescriptorSetLayout(device, result.descriptors, nullptr);
        result = {};
    }
    return result;
}

inline const GaussianPipeline& pipeline_for_gaussian(GaussianAxis axis) {
    if (axis == GaussianAxis::horizontal) {
        static const GaussianPipeline horizontal = gaussian_pipeline(axis);
        return horizontal;
    }
    static const GaussianPipeline vertical = gaussian_pipeline(axis);
    return vertical;
}

inline bool gaussian_raster(GaussianAxis axis, const Targets& t, const VkViewport& vp, const VkRect2D& sc) {
    const auto& s = *replay::g_state;
    return s.render_enable && !s.rasterizer_discard && !s.alpha_to_coverage && !s.depth_bounds && !s.depth_clamp &&
           !s.depth.depth_test && !s.depth.depth_write && !s.depth.stencil_test && !s.color.blend_enable[0] &&
           s.color.alpha_test == 8 && s.color.logic_op == 3 && s.mask.mask[0] == gaussian_mask(axis) &&
           s.polygon.cull == 2 && s.polygon.front == 1 && s.polygon.mode == 2 && !(s.polygon.offset_enables & 4) &&
           !t.views.level[0] && !t.views.layer[0] && !t.views.format[0] && pass_open_on(t) &&
           vp.x == 0 && vp.y == extent && vp.width == extent && vp.height == -float(extent) &&
           vp.minDepth == 0 && vp.maxDepth == 1 && sc.offset.x == 0 && sc.offset.y == 0 &&
           sc.extent.width == extent && sc.extent.height == extent;
}

constexpr float gaussian_texel = std::bit_cast<float>(0x3b29c84au);

inline bool gaussian_program_data(const auto* vs, const auto* fs) {
    constexpr std::array<uint32_t, 2> offsets{0x3fb13a93, 0x404ec4f0};
    constexpr std::array<uint32_t, 3> weights{0x3d8fe9dc, 0x3e6879c6, 0x3ea1e718};
    constexpr std::array<float, 20> expected{386, 386, gaussian_texel, gaussian_texel, 2, 0, 0, 0,
                                             0, 2, 0, 0, 0, 0, 0, -1, 0, 0, 0, 1};
    std::array<float, 20> actual{};
    return vs->constants.size() == sizeof offsets && fs->constants.size() == sizeof weights &&
           !std::memcmp(vs->constants.data(), offsets.data(), sizeof offsets) &&
           !std::memcmp(fs->constants.data(), weights.data(), sizeof weights) &&
           stock_block(actual.data(), 0, 0, 0, sizeof actual) && actual == expected;
}

inline bool gaussian_source(const replay::ResolvedTexture& binding, GaussianAxis axis, const Texture& texture) {
    constexpr uint8_t rgba[]{2, 3, 4, 5};
    const uint32_t sample_swizzle = axis == GaussianAxis::horizontal ? 0x05020202u : 0;
    const auto& view = binding.view;
    return gaussian_sampler(binding.sampler) && !view.base_level && !view.levels && !view.min_layer && !view.layers &&
           !view.format && view.swizzle == sample_swizzle &&
           !std::memcmp(texture.swizzle, rgba, sizeof rgba) && texture.format == 0x29 && !texture.samples;
}

enum class GaussianResult : uint32_t { native, forced, state, pipeline, resources, reopen, oracle_clear };

inline bool try_gaussian(VkCommandBuffer cb, const Targets& t, const Cmd& c, const auto* vs, const auto* fs,
                         const VkViewport& vp, const VkRect2D& sc) {
    static const bool enabled = std::getenv("NX_NATIVE_WORLD_AO_GAUSSIAN") != nullptr;
    if (!enabled || !replay_window(native_capture::frame()) || (*t_parallel_worker) || t.color_count != 1 ||
            t.depth || !vs || !fs) return false;
    auto& original = replay_proof();
    const auto axis = gaussian_axis(original.color, original.scratch, t.colors[0], vs->hash, fs->hash);
    if (!axis || !original.before_filter) return false;
    const U now = native_capture::frame();
    const U source = *axis == GaussianAxis::horizontal ? original.color : original.scratch;
    const U destination = t.colors[0];
    uint32_t guards = 0;
    bool primed = false;
    const auto finish = [&](GaussianResult result, bool handled, bool compared = false) {
        native_capture::Row row{83, 14, now, U(*axis), source, destination, U(result), U(compared)};
        row.words[0] = guards;
        row.words[1] = primed;
        native_capture::sink().add(row);
        return handled;
    };
    const auto& textures = *replay::g_textures;
    const auto* texture = get<Texture>(source);
    auto* source_image = image_of(source);
    auto* output = image_of(destination);
    const auto* output_texture = get<Texture>(destination);
    const bool geometry = quad(c) && stock_index_digest(c.a[0]) == 0x035b9dfa5a4a8f46ull;
    const bool raster = gaussian_raster(*axis, t, vp, sc);
    const bool program = gaussian_program_data(vs, fs);
    const bool sampled = textures.resolved.size() == 1 && textures.resolved.front().texture == source &&
                         texture && gaussian_source(textures.resolved.front(), *axis, *texture);
    const bool source_image_ready = attachment(source_image, color_format) && source_image->levels == 1 &&
        source_image->layers == 1 && source_image->view_type == VK_IMAGE_VIEW_TYPE_2D && source_image->rendered &&
        source_image->layout == VK_IMAGE_LAYOUT_GENERAL && !source_image->alpha_from_r &&
        (source_image->swizzle.r == VK_COMPONENT_SWIZZLE_R || source_image->swizzle.r == VK_COMPONENT_SWIZZLE_IDENTITY);
    const bool destination_ready = output_texture && output_texture->format == 0x29 && !output_texture->samples &&
                                   attachment(output, color_format);
    const bool aliased = source_image_ready && destination_ready && source_image->image != output->image &&
        original.color_image == (*axis == GaussianAxis::horizontal ? source_image->image : output->image) &&
        original.scratch_image == (*axis == GaussianAxis::horizontal ? output->image : source_image->image);
    const bool checks[]{geometry, raster, program, sampled, source_image_ready, destination_ready, aliased};
    for (size_t bit = 0; bit < std::size(checks); ++bit)
        if (checks[bit]) guards |= 1u << bit;
    if (guards != (1u << std::size(checks)) - 1) return finish(GaussianResult::state, false);
    static const bool forced = std::getenv("NX_NATIVE_WORLD_AO_GAUSSIAN_FORCE_STOCK") != nullptr;
    if (forced) return finish(GaussianResult::forced, false);

    const GaussianPipeline& pipeline = pipeline_for_gaussian(*axis);
    if (!pipeline.object) return finish(GaussianResult::pipeline, false);
    const auto& binding = textures.resolved.front();
    // The shader reads red and replicates it, so both admitted swizzles give the same result.
    const VkImageView view = source_image->view;
    const VkSampler sampler = binding.vk_sampler ? binding.vk_sampler : sampler_for(binding.sampler, false);
    if (!view || !sampler) return finish(GaussianResult::resources, false);
    const auto descriptor = descriptor_set(pipeline.descriptors);
    constexpr uint16_t quad_indices[]{0, 2, 1, 1, 2, 3};
    const Upload index = upload(quad_indices, sizeof quad_indices, 4);
    if (!descriptor || !index.buffer) return finish(GaussianResult::resources, false);

    const VkDescriptorImageInfo image{sampler, view, VK_IMAGE_LAYOUT_GENERAL};
    VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    write.dstSet = descriptor;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    write.pImageInfo = &image;
    p_vkUpdateDescriptorSets(vk_device(), 1, &write, 0, nullptr);

    static const bool compare = std::getenv("NX_NATIVE_WORLD_AO_GAUSSIAN_ORACLE") != nullptr;
    const bool compared = compare && !zero_draws_on();
    if (compared) {
        // The stock bindings are active. Both writes have the same mask and neither reads the destination.
        p_vkCmdDrawIndexed(cb, 6, 1, 0, 0, 0);
        pass_mark_written(1);
        draw_end_rendering(cb, 6);
        debug_snapshot(cb, *output, snapshot_tag(now, 8 + unsigned(*axis)));
        pass_begin(cb, t);
        if (!pass_open_on(t)) return finish(GaussianResult::reopen, true, compared);
        // The known full-screen masked clear makes coverage part of the comparison.
        constexpr float sentinel[]{-32768, -32768, -32768, -32768};
        if (!mask_clear(cb, t, 0, gaussian_mask(*axis), sentinel, sc))
            return finish(GaussianResult::oracle_clear, true, compared);
        pass_mark_written(1);
        primed = true;
    }
    const GaussianPush constants{{gaussian_texel, gaussian_texel}, uint32_t(*axis)};
    p_vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline.object);
    p_vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline.layout, 0, 1, &descriptor, 0, nullptr);
    p_vkCmdBindIndexBuffer(cb, index.buffer, index.offset, VK_INDEX_TYPE_UINT16);
    p_vkCmdSetViewport(cb, 0, 1, &vp);
    p_vkCmdSetScissor(cb, 0, 1, &sc);
    p_vkCmdPushConstants(cb, pipeline.layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                        sizeof constants, &constants);
    p_vkCmdDrawIndexed(cb, 6, 1, 0, 0, 0);
    pass_mark_written(1);
    return finish(GaussianResult::native, true, compared);
}

}  // namespace native_ao
