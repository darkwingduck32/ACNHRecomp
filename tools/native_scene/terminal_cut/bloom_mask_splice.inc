// Included after the pinned observer and before stock draw issue.
#include "bloom_mask_spirv.h"

constexpr VkFormat kBloomFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
constexpr uint64_t kBloomRawTag = 0xb100000000000000ull;
constexpr std::array<uint32_t, 8> kBloomMaterial{
    0x3f190af4, 0x3f962c1a, 0x3e6a7362, 0xc196235b, 0x40400000, 0, 0x3f800000, 0x461c4000,
};

bool bloom_splice_enabled() {
    static const bool enabled = std::getenv("NX_NATIVE_BLOOM_MASK") != nullptr;
    return enabled;
}

bool bloom_readback_enabled() {
    static const bool enabled = std::getenv("NX_NATIVE_BLOOM_MASK_RAW") != nullptr;
    return enabled;
}

bool bloom_stock_forced(uint64_t frame) {
    static const bool forced = std::getenv("NX_NATIVE_BLOOM_MASK_FORCE_STOCK") != nullptr;
    static const auto stock_frame = [] {
        unsigned long long parsed = 0;
        const auto* text = std::getenv("NX_NATIVE_BLOOM_MASK_STOCK_FRAME");
        if (!text) return parsed;
        const std::string_view value(text);
        const auto result = std::from_chars(value.data(), value.data() + value.size(), parsed);
        return result.ec == std::errc{} && result.ptr == value.data() + value.size() ? parsed : 0ull;
    }();
    return forced || stock_frame == frame;
}

bool bloom_role(const Texture* texture, const GpuImage* image, unsigned width, unsigned height,
                uint32_t levels, uint64_t offset, uint64_t length) {
    if (!bloom_mask_extent(texture, width, height) || !image || !image->image ||
        image->format != kBloomFormat || image->aspect != VK_IMAGE_ASPECT_COLOR_BIT ||
        image->width != width || image->height != height || image->levels != levels || image->layers != 1 ||
        image->view_type != VK_IMAGE_VIEW_TYPE_2D || image->layout != VK_IMAGE_LAYOUT_GENERAL ||
        texture->format != 0x3f || texture->samples || texture->storage_size != length)
        return false;
    uint64_t actual = 0;
    const auto* pool = pool_at_gpu(texture->gpu, &actual);
    return pool && actual == offset && actual <= pool->size && length <= pool->size - actual;
}

struct BloomTargetPass {
    uint64_t frame = 0;
    uint64_t objects[2]{};
    GpuImage* images[2]{};
    const MemoryPool* pool = nullptr;
};
thread_local BloomTargetPass bloom_target_pass;

void bloom_arm_pass(VkCommandBuffer cb, const Targets& t, const VkRenderingAttachmentInfo* colors,
                    bool render_pass) {
    if (!bloom_splice_enabled()) return;
    bloom_target_pass = {};
    const auto frame = terminal_witness::frame();
    if (!terminal_witness::in_window(frame) || parallel_replay_on() || replay_slot() || render_pass ||
        t.color_count != 2 || t.depth || t.views.level[0] || t.views.level[1] || t.views.layer[0] ||
        t.views.layer[1] || t.views.format[0] || t.views.format[1])
        return;
    auto* primary = (*g_pass_images)[0];
    auto* secondary = (*g_pass_images)[1];
    const auto* first = get<Texture>(t.colors[0]);
    const auto* second = get<Texture>(t.colors[1]);
    if (!bloom_role(first, primary, kBloomWidth, kBloomHeight, 5, 0x876000, 0x6c000) ||
        !bloom_role(second, secondary, kBloomWidth, kBloomHeight, 1, 0x8e4000, 0x50000) ||
        primary->image == secondary->image)
        return;
    const auto* pool = pool_at_gpu(first->gpu, nullptr);
    if (pool != pool_at_gpu(second->gpu, nullptr)) return;
    for (size_t k = 0; k < 2; ++k) {
        if (!colors[k].imageView || colors[k].imageLayout != VK_IMAGE_LAYOUT_GENERAL ||
            colors[k].loadOp != VK_ATTACHMENT_LOAD_OP_LOAD || colors[k].storeOp != VK_ATTACHMENT_STORE_OP_STORE ||
            colors[k].resolveMode != VK_RESOLVE_MODE_NONE)
            return;
    }
    bloom_target_pass = {frame, {t.colors[0], t.colors[1]}, {primary, secondary}, pool};
    if (bloom_readback_enabled()) debug_snapshot(cb, *secondary, kBloomRawTag | (frame << 4) | 3);
}

struct BloomProducer {
    uint64_t frame = 0;
    GpuImage* image = nullptr;
};
thread_local BloomProducer bloom_producer;

void bloom_note_producer(VkCommandBuffer cb, const Targets& t, const ShaderInfo* fs) {
    if (!bloom_splice_enabled() || !fs || fs->hash != "926c63b0b9b0a7b6" || t.color_count != 1 || t.depth)
        return;
    const auto frame = terminal_witness::frame();
    auto* image = (*g_pass_images)[0];
    const auto extent = pass_extent();
    if (terminal_witness::in_window(frame) && !parallel_replay_on() && !replay_slot() && pass_open_on(t) &&
        extent.width == 640 && extent.height == 360 && !t.views.level[0] && !t.views.layer[0] && !t.views.format[0] &&
        bloom_role(get<Texture>(t.colors[0]), image, 640, 360, 1, 0x784000, 0xf0000)) {
        bloom_producer = {frame, image};
        static const bool sentinel = std::getenv("NX_NATIVE_BLOOM_MASK_SENTINEL") != nullptr;
        if (sentinel) {
            VkClearAttachment color{VK_IMAGE_ASPECT_COLOR_BIT, 0, {}};
            const VkClearRect first{{{80, 64}, {16, 16}}, 0, 1};
            const VkClearRect second{{{107, 81}, {13, 11}}, 0, 1};
            color.clearValue.color = {{32.0f, 4.0f, 8.0f, .25f}};
            p_vkCmdClearAttachments(cb, 1, &color, 1, &first);
            color.clearValue.color = {{2.0f, 48.0f, 13.0f, .875f}};
            p_vkCmdClearAttachments(cb, 1, &color, 1, &second);
            log("bloom-mask sentinel %llu", terminal_witness::Word(frame));
        }
    }
}

bool bloom_stock_raster(const VkViewport& vp, const VkRect2D& sc, float ui_x) {
    const auto& s = *g_state;
    return s.render_enable && !s.rasterizer_discard && !s.alpha_to_coverage && !s.depth_bounds && !s.depth_clamp &&
        !s.depth.depth_test && !s.depth.depth_write && !s.depth.stencil_test && !s.color.blend_enable[0] &&
        !s.color.blend_enable[1] && s.color.alpha_test == 8 && s.color.logic_op == 3 && s.mask.mask[0] == 0xf &&
        s.mask.mask[1] == 0 && s.polygon.cull == 2 && s.polygon.front == 1 && s.polygon.mode == 2 &&
        s.polygon.offset_enables == 0 && ui_x == 0 && vp.x == 0 && vp.y == kBloomHeight &&
        vp.width == kBloomWidth && vp.height == -float(kBloomHeight) && vp.minDepth == 0 && vp.maxDepth == 1 &&
        sc.offset.x == 0 && sc.offset.y == 0 && sc.extent.width == kBloomWidth && sc.extent.height == kBloomHeight;
}

bool bloom_stock_geometry(const Cmd& c) {
    constexpr uint16_t indices[]{0, 2, 1};
    if (c.mask != 1) return false;
    const auto* index_data = bloom_mask_physical(c.a[0], sizeof indices);
    if (!index_data || std::memcmp(index_data, indices, sizeof indices)) return false;
    const auto& s = *g_state;
    if (s.attribs.size() < 2) return false;
    const auto& p = s.attribs[0];
    const auto& uv = s.attribs[1];
    if (p.format != 34 || uv.format != 22 || p.offset != 0 || uv.offset != 24 || p.stream != uv.stream ||
        p.stream >= s.streams.size() || p.stream >= std::size(s.vertex_buffers) ||
        s.streams[p.stream].stride != 32 || s.streams[p.stream].divisor)
        return false;
    const auto& vertices = s.vertex_buffers[p.stream];
    const auto* data = vertices.size >= 96 ? bloom_mask_physical(vertices.address, 96) : nullptr;
    if (!data) return false;
    constexpr uint32_t positions[3][3]{{0xbf000000, 0x3f000000, 0}, {0x3fc00000, 0x3f000000, 0},
                                       {0xbf000000, 0xbfc00000, 0}};
    constexpr uint32_t uvs[3][2]{{0, 0}, {0x40000000, 0}, {0, 0x40000000}};
    for (size_t k = 0; k < 3; ++k)
        if (std::memcmp(data + k * 32, positions[k], sizeof positions[k]) ||
            std::memcmp(data + k * 32 + 24, uvs[k], sizeof uvs[k])) return false;
    return true;
}

bool bloom_stock_sample(const ResolvedTexture& r) {
    const auto& v = r.view;
    const auto& s = r.sampler;
    return r.texture && !v.base_level && !v.levels && !v.min_layer && !v.layers && !v.format &&
        v.swizzle == 0x01040302 && s.min_filter == 5 && s.mag_filter == 1 && s.wrap[0] == 7 && s.wrap[1] == 7 &&
        !s.compare_mode && s.compare_func == 1 && !s.reduction && s.lod_min == 0 && s.lod_max == 15 &&
        s.lod_bias == 0 && s.max_anisotropy == 1;
}

struct BloomPipeline {
    VkDescriptorSetLayout descriptors = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkPipeline object = VK_NULL_HANDLE;
};

BloomPipeline bloom_pipeline() {
    const auto device = vk_device();
    const auto module = [&](const auto& bytes) {
        VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        info.codeSize = sizeof bytes;
        info.pCode = bytes;
        VkShaderModule result = VK_NULL_HANDLE;
        return p_vkCreateShaderModule(device, &info, nullptr, &result) == VK_SUCCESS ? result : VK_NULL_HANDLE;
    };
    BloomPipeline result;
    const auto vertex = module(bloom_mask_vert_spv);
    const auto fragment = module(bloom_mask_frag_spv);
    const VkDescriptorSetLayoutBinding image{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
                                             VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo descriptors{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    descriptors.bindingCount = 1;
    descriptors.pBindings = &image;
    if (vertex && fragment && p_vkCreateDescriptorSetLayout(device, &descriptors, nullptr, &result.descriptors) == VK_SUCCESS) {
        const VkPushConstantRange material{VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof kBloomMaterial};
        VkPipelineLayoutCreateInfo layout{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        layout.setLayoutCount = 1;
        layout.pSetLayouts = &result.descriptors;
        layout.pushConstantRangeCount = 1;
        layout.pPushConstantRanges = &material;
        if (p_vkCreatePipelineLayout(device, &layout, nullptr, &result.layout) == VK_SUCCESS) {
            const VkPipelineShaderStageCreateInfo stages[]{
                {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, vertex, "main"},
                {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fragment, "main"},
            };
            const VkPipelineVertexInputStateCreateInfo input{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
            VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
            assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
            VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
            viewport.viewportCount = viewport.scissorCount = 1;
            VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
            raster.polygonMode = VK_POLYGON_MODE_FILL;
            raster.cullMode = VK_CULL_MODE_BACK_BIT;
            raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
            raster.lineWidth = 1.0f;
            VkPipelineMultisampleStateCreateInfo sample{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
            sample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
            VkPipelineColorBlendAttachmentState outputs[2]{};
            outputs[0].colorWriteMask = 0xf;
            VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
            blend.attachmentCount = 2;
            blend.pAttachments = outputs;
            constexpr VkDynamicState states[]{VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
            VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
            dynamic.dynamicStateCount = std::size(states);
            dynamic.pDynamicStates = states;
            constexpr VkFormat color_formats[]{kBloomFormat, kBloomFormat};
            VkPipelineRenderingCreateInfo formats{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
            formats.colorAttachmentCount = 2;
            formats.pColorAttachmentFormats = color_formats;
            VkGraphicsPipelineCreateInfo pipeline{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
            pipeline.pNext = &formats;
            pipeline.stageCount = std::size(stages);
            pipeline.pStages = stages;
            pipeline.pVertexInputState = &input;
            pipeline.pInputAssemblyState = &assembly;
            pipeline.pViewportState = &viewport;
            pipeline.pRasterizationState = &raster;
            pipeline.pMultisampleState = &sample;
            pipeline.pColorBlendState = &blend;
            pipeline.pDynamicState = &dynamic;
            pipeline.layout = result.layout;
            if (p_vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &pipeline, nullptr, &result.object) != VK_SUCCESS)
                result.object = VK_NULL_HANDLE;
        }
    }
    if (vertex) p_vkDestroyShaderModule(device, vertex, nullptr);
    if (fragment) p_vkDestroyShaderModule(device, fragment, nullptr);
    if (result.object) return result;
    if (result.layout) p_vkDestroyPipelineLayout(device, result.layout, nullptr);
    if (result.descriptors) p_vkDestroyDescriptorSetLayout(device, result.descriptors, nullptr);
    return {};
}

struct BloomDraw {
    uint64_t frame = 0;
    GpuImage* source = nullptr;
    GpuImage* outputs[2]{};
    const ResolvedTexture* sample = nullptr;
    const DescriptorBinding* binding = nullptr;
};

BloomDraw bloom_qualified(const Targets& t, const Cmd& c, const ShaderInfo* vs, const ShaderInfo* fs,
                         const VkViewport& vp, const VkRect2D& sc, float ui_x) {
    if (!bloom_splice_enabled() || !vs || !fs || vs->hash != "68690cfc323f4f76" || fs->hash != "874c2cc5e3170326")
        return {};
    const auto frame = terminal_witness::frame();
    if (!terminal_witness::in_window(frame) || parallel_replay_on() || replay_slot() || zero_draws_on()) return {};
    const auto& pass = bloom_target_pass;
    const auto& textures = *g_textures;
    const auto& uniform = (*g_state).uniforms[1][0];
    const auto* words = uniform.size >= sizeof kBloomMaterial
        ? bloom_mask_physical(uniform.address, sizeof kBloomMaterial) : nullptr;
    const bool origin = c.a[6] == 0x392fa30 && c.a[7] && c.a[8] + 1 == frame &&
        c.n == 4 && c.i[0] == 3 && !c.i[1] && !c.i[2] && c.i[3] == 1;
    const bool target = pass.frame == frame && pass_open_on(t) && t.color_count == 2 && !t.depth &&
        pass.objects[0] == t.colors[0] && pass.objects[1] == t.colors[1] &&
        pass.images[0] == (*g_pass_images)[0] && pass.images[1] == (*g_pass_images)[1];
    const bool raster = bloom_stock_raster(vp, sc, ui_x);
    const bool geometry = bloom_stock_geometry(c);
    const bool material = words && !std::memcmp(words, kBloomMaterial.data(), sizeof kBloomMaterial);
    const bool sampled = textures.bindings.size() == 1 && textures.resolved.size() == 1 &&
        textures.bindings.front().first == fs && textures.bindings.front().second &&
        bloom_stock_sample(textures.resolved.front());
    const auto* texture = sampled ? get<Texture>(textures.resolved.front().texture) : nullptr;
    auto* source = texture ? texture->image.get() : nullptr;
    const bool produced = bloom_producer.frame == frame && bloom_producer.image == source &&
        bloom_role(texture, source, 640, 360, 1, 0x784000, 0xf0000) && source->rendered &&
        target && pool_at_gpu(texture->gpu, nullptr) == pass.pool &&
        source->rendered_at > pass.images[0]->rendered_at && source->rendered_at > pass.images[1]->rendered_at &&
        source->image != pass.images[0]->image && source->image != pass.images[1]->image;
    unsigned qualified = 0;
    const bool checks[]{origin, target, raster, geometry, material, sampled, produced};
    for (size_t k = 0; k < std::size(checks); ++k) if (checks[k]) qualified |= 1u << k;
    log("bloom-mask qualify %llu %x", terminal_witness::Word(frame), qualified);
    if (qualified != (1u << std::size(checks)) - 1) return {};
    return {frame, source, {pass.images[0], pass.images[1]}, &textures.resolved.front(), textures.bindings.front().second};
}

bool bloom_draw_native(VkCommandBuffer cb, const BloomDraw& draw, const VkViewport& vp, const VkRect2D& sc) {
    if (!draw.source || bloom_stock_forced(draw.frame)) return false;
    static const BloomPipeline pipeline = bloom_pipeline();
    if (!pipeline.object || !sampled_ready(draw.sample->texture)) return false;
    VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
    const auto view = sampled_view(cb, draw.sample->texture, draw.binding->image, &draw.sample->view, &layout);
    const auto sampler = draw.sample->vk_sampler ? draw.sample->vk_sampler : sampler_for(draw.sample->sampler, false);
    const auto descriptor = descriptor_set(pipeline.descriptors);
    if (!view || !sampler || !descriptor || layout != VK_IMAGE_LAYOUT_GENERAL) return false;
    const VkDescriptorImageInfo image{sampler, view, layout};
    VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    write.dstSet = descriptor;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    write.pImageInfo = &image;
    p_vkUpdateDescriptorSets(vk_device(), 1, &write, 0, nullptr);

    p_vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline.object);
    p_vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline.layout, 0, 1, &descriptor, 0, nullptr);
    p_vkCmdSetViewport(cb, 0, 1, &vp);
    p_vkCmdSetScissor(cb, 0, 1, &sc);
    p_vkCmdPushConstants(cb, pipeline.layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof kBloomMaterial, kBloomMaterial.data());
    p_vkCmdDraw(cb, 3, 1, 0, 0);
    pass_mark_written(1);
    sets_keep_texture_set(VK_NULL_HANDLE);
    return true;
}

void bloom_after_draw(VkCommandBuffer cb, const BloomDraw& draw, bool native) {
    if (!draw.source) return;
    log("bloom-mask splice %llu %u %u", terminal_witness::Word(draw.frame), unsigned(native),
        unsigned(bloom_stock_forced(draw.frame)));
    if (!bloom_readback_enabled()) return;
    const auto tag = kBloomRawTag | (draw.frame << 4);
    pass_end_only(cb, 6);
    debug_snapshot(cb, *draw.source, tag);
    debug_snapshot(cb, *draw.outputs[0], tag | 1);
    debug_snapshot(cb, *draw.outputs[1], tag | 2);
}
