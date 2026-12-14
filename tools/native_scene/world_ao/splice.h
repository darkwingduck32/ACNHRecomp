#pragma once

#include "recorded_marker.h"
#include "gaussian_contract.h"
#include "world_ao_frag_spv.h"
#include "world_ao_vert_spv.h"

namespace native_ao {

using namespace nx::nvn;
using namespace nx::vk;

constexpr uint32_t extent = 386;
constexpr VkFormat color_format = VK_FORMAT_R16G16B16A16_SFLOAT;
constexpr VkFormat depth_format = VK_FORMAT_D32_SFLOAT;
constexpr U snapshot_prefix = 0xa038600000000000ull;
constexpr std::string_view first_filter = horizontal_fragment;
constexpr std::string_view second_filter = vertical_fragment;

struct InstanceInput {
    Model model;
    std::array<uint32_t, 4> wave;
    std::array<uint32_t, 3> drum_height;
};

struct Pipeline {
    VkPipeline object = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
};

inline VkShaderModule module(const uint32_t* words, size_t size) {
    VkShaderModuleCreateInfo create{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    create.codeSize = size;
    create.pCode = words;
    VkShaderModule shader = VK_NULL_HANDLE;
    return p_vkCreateShaderModule(vk_device(), &create, nullptr, &shader) == VK_SUCCESS ? shader : VK_NULL_HANDLE;
}

inline Pipeline create_pipeline() {
    const VkDevice device = vk_device();
    const VkShaderModule vs = module(world_ao_vert_spv, sizeof world_ao_vert_spv);
    const VkShaderModule fs = module(world_ao_frag_spv, sizeof world_ao_frag_spv);
    Pipeline result;
    if (vs && fs) {
        VkPipelineShaderStageCreateInfo shaders[2]{{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO},
                                                   {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}};
        shaders[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
        shaders[0].module = vs;
        shaders[0].pName = "main";
        shaders[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
        shaders[1].module = fs;
        shaders[1].pName = "main";
        const VkVertexInputBindingDescription bindings[]{{0, 12, VK_VERTEX_INPUT_RATE_VERTEX},
                                                          {1, sizeof(InstanceInput), VK_VERTEX_INPUT_RATE_INSTANCE}};
        constexpr uint32_t model = offsetof(InstanceInput, model);
        const VkVertexInputAttributeDescription attributes[]{
            {0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0},
            {1, 1, VK_FORMAT_R32G32B32A32_SFLOAT, model},
            {2, 1, VK_FORMAT_R32G32B32A32_SFLOAT, model + 16},
            {3, 1, VK_FORMAT_R32G32B32A32_SFLOAT, model + 32},
            {4, 1, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(InstanceInput, wave)},
            {5, 1, VK_FORMAT_R32G32B32_SFLOAT, offsetof(InstanceInput, drum_height)},
        };
        VkPipelineVertexInputStateCreateInfo input{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        input.vertexBindingDescriptionCount = std::size(bindings);
        input.pVertexBindingDescriptions = bindings;
        input.vertexAttributeDescriptionCount = std::size(attributes);
        input.pVertexAttributeDescriptions = attributes;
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
        VkPipelineDepthStencilStateCreateInfo depth{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
        depth.depthTestEnable = depth.depthWriteEnable = VK_TRUE;
        depth.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
        VkPipelineColorBlendAttachmentState output{};
        output.colorWriteMask = VK_COLOR_COMPONENT_R_BIT;
        VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        blend.attachmentCount = 1;
        blend.pAttachments = &output;
        const VkDynamicState states[]{VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
        dynamic.dynamicStateCount = std::size(states);
        dynamic.pDynamicStates = states;
        VkPipelineRenderingCreateInfo rendering{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
        rendering.colorAttachmentCount = 1;
        rendering.pColorAttachmentFormats = &color_format;
        rendering.depthAttachmentFormat = depth_format;
        const VkPushConstantRange push{VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(WorldInputs::camera)};
        VkPipelineLayoutCreateInfo layout{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        layout.pushConstantRangeCount = 1;
        layout.pPushConstantRanges = &push;
        if (p_vkCreatePipelineLayout(device, &layout, nullptr, &result.layout) == VK_SUCCESS) {
            VkGraphicsPipelineCreateInfo create{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
            create.stageCount = std::size(shaders);
            create.pStages = shaders;
            create.pVertexInputState = &input;
            create.pInputAssemblyState = &assembly;
            create.pViewportState = &viewport;
            create.pRasterizationState = &raster;
            create.pMultisampleState = &samples;
            create.pDepthStencilState = &depth;
            create.pColorBlendState = &blend;
            create.pDynamicState = &dynamic;
            create.layout = result.layout;
            if (render_pass_objects()) create.renderPass = compatible_render_pass(1, &color_format, depth_format);
            else create.pNext = &rendering;
            if ((create.renderPass || create.pNext) &&
                    p_vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &create, nullptr, &result.object) != VK_SUCCESS)
                result.object = VK_NULL_HANDLE;
        }
    }
    if (vs) p_vkDestroyShaderModule(device, vs, nullptr);
    if (fs) p_vkDestroyShaderModule(device, fs, nullptr);
    if (!result.object && result.layout) {
        p_vkDestroyPipelineLayout(device, result.layout, nullptr);
        result.layout = VK_NULL_HANDLE;
    }
    return result;
}

struct ReplayProof {
    U color = 0, depth = 0, scratch = 0;
    VkImage color_image = VK_NULL_HANDLE, depth_image = VK_NULL_HANDLE, scratch_image = VK_NULL_HANDLE;
    U candidates = 0, matched = 0, issued = 0;
    std::optional<Publication> publication;
    bool after_span = false, before_filter = false, after_filter = false;
};

inline ReplayProof& replay_proof() {
    static thread_local ReplayProof proof;
    return proof;
}

inline bool attachment(const GpuImage* image, VkFormat format) {
    return image && image->image && image->format == format && image->width == extent && image->height == extent;
}

struct Batch {
    const CmdList* leaf;
    U parent, epoch;
    size_t first, last;
    Publication publication;
    bool from_recording = false;
    bool committed = false;
};

inline thread_local Batch* active_batch = nullptr;

struct ArmedBatch {
    explicit ArmedBatch(Batch* batch) : previous(std::exchange(active_batch, batch)) {}
    ~ArmedBatch() { active_batch = previous; }

private:
    Batch* previous;
};

inline bool model_bind(const Cmd& bind) {
    return bind.op == Cmd::BindUniformBuffer && bind.i[0] == 0 && bind.i[1] == 1 && bind.a[0] && bind.a[1] == 192;
}

inline std::optional<Model> bound_model(U address) {
    const auto* source = replay::guest_bytes(address);
    Model result{};
    if (!source || !native_capture::read_metadata(result.data(), reinterpret_cast<U>(source), sizeof result))
        return std::nullopt;
    return result;
}

inline std::optional<Batch> prepare_batch(const Targets& t, const CmdList& list, size_t first, int depth,
                                          const auto& find_child) {
    const auto chosen = mode();
    if ((chosen != Mode::batch && chosen != Mode::fallback) || active_batch || depth >= 8 ||
            !replay_window(native_capture::frame()) || (*t_parallel_worker) || frame_chunks_enabled() ||
            replay_proof().candidates || t.color_count != 1 || first >= list.cmds.size() || list.cmds.size() - first < 4 ||
            !model_bind(list.cmds[first])) return std::nullopt;
    const Cmd& call = list.cmds[first + 1];
    if (call.op != Cmd::CallList || !call.a[0] || !attachment(image_of(t.colors[0]), color_format) ||
            !attachment(image_of(t.depth), depth_format)) return std::nullopt;
    const auto* leaf = find_child(call.a[0]);
    if (!leaf || leaf->handle != call.a[0] || leaf->cmds.size() != 1 || !quad(leaf->cmds.front()) ||
            stock_index_digest(leaf->cmds.front().a[0]) != owned_index_digest) return std::nullopt;
    auto publication = world_publication();
    if (!publication || publication->order.remaining() > max_recorded_members) return std::nullopt;
    const auto read_pair = [&](size_t index) -> std::optional<PairWitness> {
        const Cmd& bind = list.cmds[index];
        const Cmd& next = list.cmds[index + 1];
        if (!model_bind(bind) || next.op != Cmd::CallList || next.a[0] != leaf->handle) return std::nullopt;
        if (const auto model = bound_model(bind.a[0])) return PairWitness{next.a[0], *model};
        return std::nullopt;
    };
    const auto span = plan_span(first, list.cmds.size(), publication->order.models(), read_pair);
    if (!span) return std::nullopt;
    return Batch{leaf, list.handle, list.epoch, first, span->last, std::move(*publication)};
}

inline std::optional<Batch> prepare_recorded(const Targets& t, const CmdList& list, size_t ordinal, int depth,
                                             std::span<const U> addresses, const auto& find_child) {
    const Cmd& marker = list.cmds[ordinal];
    if (!recorded_marker(marker) || !recording_mode() || active_batch || depth >= 8 ||
            !replay_window(native_capture::frame()) || marker.a[5] + 1 != native_capture::frame() ||
            (*t_parallel_worker) || frame_chunks_enabled() || replay_proof().candidates ||
            t.color_count != 1 || addresses.size() < 2 || addresses.size() > max_recorded_members ||
            !attachment(image_of(t.colors[0]), color_format) || !attachment(image_of(t.depth), depth_format))
        return std::nullopt;
    const CmdList* leaf = find_child(marker.a[0]);
    if (!leaf || leaf->handle != marker.a[0] || !recorded_leaf(*leaf) || leaf->epoch != marker.a[4] ||
            leaf_fingerprint(leaf->cmds.front()) != marker.a[3]) return std::nullopt;
    auto publication = world_publication();
    if (!publication || publication->order.remaining() != addresses.size()) return std::nullopt;
    auto own = publication->order.models();
    for (size_t i = 0; i < addresses.size(); ++i) {
        const auto original = bound_model(addresses[i]);
        if (!original || *original != own[i]) return std::nullopt;
    }
    return Batch{leaf, list.handle, list.epoch, ordinal, ordinal, std::move(*publication), true};
}

inline bool stock_raster(const Targets& t, const VkViewport& vp, const VkRect2D& sc) {
    const auto& s = *replay::g_state;
    const auto* color = get<Texture>(t.colors[0]);
    const auto* depth = get<Texture>(t.depth);
    const auto* color_image = image_of(t.colors[0]);
    const auto dimensions = pass_extent();
    return s.depth.depth_func == 4 && s.depth.depth_test && s.depth.depth_write && !s.depth.stencil_test &&
           s.render_enable && !s.rasterizer_discard && !s.depth_bounds && !s.depth_clamp && !s.alpha_to_coverage &&
           !s.color.blend_enable[0] && s.mask.mask[0] == 1 && s.polygon.cull == 2 && s.polygon.front == 1 &&
           s.polygon.mode == 2 && !(s.polygon.offset_enables & (1 << 2)) &&
           color && depth && color->format == 0x29 && depth->format == 0x34 && !color->samples && !depth->samples &&
           !t.views.level[0] && !t.views.layer[0] && !t.views.level[8] && !t.views.layer[8] &&
           color_image && view_format(*color_image, t.views.format[0]) == color_format && pass_open_on(t) &&
           dimensions.width == extent && dimensions.height == extent &&
           vp.x == 0 && vp.y == extent && vp.width == extent && vp.height == -float(extent) &&
           vp.minDepth == 0 && vp.maxDepth == 1 && sc.offset.x == 0 && sc.offset.y == 0 &&
           sc.extent.width == extent && sc.extent.height == extent;
}

inline bool stock_constants(const WorldInputs& own) {
    std::array<uint32_t, 28> camera{};
    std::array<uint32_t, 8> parameters{};
    const auto& p = own.parameters;
    const std::array<uint32_t, 8> ordered{p[0], p[1], p[2], p[3], p[6], p[4], p[5], p[7]};
    return stock_block(camera.data(), 0, 0, 0, 48) && stock_block(camera.data() + 12, 0, 0, 112, 64) &&
           stock_block(parameters.data(), 0, 5, 0x2d0, 28) && stock_block(&parameters[7], 1, 4, 0x44, 4) &&
           own.camera == camera && ordered == parameters;
}

inline bool issue(VkCommandBuffer cb, const WorldInputs& inputs, std::span<const Model> models) {
    static const Pipeline pipeline = create_pipeline();
    if (!pipeline.object) return false;
    const auto& p = inputs.parameters;
    const Upload vertices = upload(owned_positions.data(), sizeof owned_positions, 16);
    const Upload elements = upload(owned_indices.data(), sizeof owned_indices, 4);
    const Upload instances = upload_alloc(models.size() * sizeof(InstanceInput), 16);
    if (!vertices.buffer || !elements.buffer || !instances.buffer || !instances.ptr) return false;
    for (size_t i = 0; i < models.size(); ++i) {
        const InstanceInput instance{models[i], {p[0], p[1], p[2], p[3]}, {p[4], p[5], p[7]}};
        std::memcpy(instances.ptr + i * sizeof instance, &instance, sizeof instance);
    }

    const VkBuffer buffers[]{vertices.buffer, instances.buffer};
    const VkDeviceSize offsets[]{vertices.offset, instances.offset};
    const VkViewport viewport{0, 0, float(extent), float(extent), 0, 1};
    const VkRect2D scissor{{0, 0}, {extent, extent}};
    p_vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline.object);
    p_vkCmdBindVertexBuffers(cb, 0, 2, buffers, offsets);
    p_vkCmdBindIndexBuffer(cb, elements.buffer, elements.offset, VK_INDEX_TYPE_UINT16);
    p_vkCmdSetViewport(cb, 0, 1, &viewport);
    p_vkCmdSetScissor(cb, 0, 1, &scissor);
    p_vkCmdPushConstants(cb, pipeline.layout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof inputs.camera, inputs.camera.data());
    p_vkCmdDrawIndexed(cb, uint32_t(owned_indices.size()), uint32_t(models.size()), 0, 0, 0);
    pass_mark_written(1 | (1 << 8));  // Also invalidate the runtime's bound pipeline, buffers, and descriptors.
    return true;
}

inline bool try_splice(VkCommandBuffer cb, const Targets& t, const Cmd& c, const auto* vs, const auto* fs,
                       const VkViewport& vp, const VkRect2D& sc) {
    if (mode() == Mode::off || !replay_window(native_capture::frame()) || (*t_parallel_worker) ||
            !stock_signature(t, true, c, vs, fs) || stock_index_digest(c.a[0]) != owned_index_digest) return false;
    const auto* raw = image_of(t.colors[0]);
    const auto* depth = image_of(t.depth);
    if (!attachment(raw, color_format) || !attachment(depth, depth_format)) return false;
    auto& proof = replay_proof();
    if (proof.candidates++ == 0) {
        proof.color = t.colors[0];
        proof.depth = t.depth;
        proof.color_image = raw->image;
        proof.depth_image = depth->image;
        if (active_batch) proof.publication = std::move(active_batch->publication);
        else proof.publication = world_publication();
    }
    if (!proof.publication) return false;
    auto& [inputs, order] = *proof.publication;
    if (raw->image != proof.color_image || depth->image != proof.depth_image || !stock_raster(t, vp, sc) ||
            !stock_constants(inputs)) {
        order.reject();
        return false;
    }
    Model observed{};
    if (!stock_block(observed.data(), 0, 1, 0, sizeof observed)) {
        order.reject();
        return false;
    }
    const Model* authored = order.match(observed);
    if (!authored) return false;
    ++proof.matched;
    const bool batch = (mode() == Mode::batch || mode() == Mode::record) && active_batch && proof.matched == 1 &&
                       order.remaining();
    if (mode() != Mode::native && !batch) return false;
    if (!issue(cb, inputs, batch ? order.models() : std::span(authored, 1))) {
        order.reject();
        return false;
    }
    ++proof.issued;
    if (batch) {
        const auto skipped = order.remaining();
        proof.matched += skipped;
        order.consume_validated_span();
        active_batch->committed = true;
        native_capture::sink().add(native_capture::Row{83, active_batch->from_recording ? 9u : 6u,
            native_capture::frame(), active_batch->parent,
            active_batch->epoch, active_batch->first, active_batch->last, active_batch->leaf->handle, skipped + 1});
        // Keep the existing replay checkpoints in logical draw units.
        (*replay::g_stats).total += skipped;
        (*replay::g_stats).done += skipped;
    }
    return true;
}

inline U snapshot_tag(U frame, unsigned stage) {
    return snapshot_prefix + (frame << 4) + stage;
}

inline void snapshot_before_batch(VkCommandBuffer cb, const Targets& t) {
    if (!pass_open_on(t)) return;
    auto* raw = image_of(t.colors[0]);
    auto* depth = image_of(t.depth);
    if (!attachment(raw, color_format) || !attachment(depth, depth_format)) return;
    const U now = native_capture::frame();
    draw_end_rendering(cb, 6);
    debug_snapshot(cb, *raw, snapshot_tag(now, 5));
    debug_snapshot(cb, *depth, snapshot_tag(now, 6));
}

inline void observe_expansion(const Cmd& c, const CmdList& list, uint32_t expanded, bool committed) {
    const U now = native_capture::frame();
    if (!recorded_marker(c) || !replay_window(now)) return;
    const auto addresses = visible_addresses(list, c);
    native_capture::Row row{83, 10, now, list.handle, c.a[0], c.n, expanded, addresses.front(), addresses.back()};
    row.words[0] = committed;
    native_capture::sink().add(row);
}

inline bool samples(U texture) {
    return std::ranges::any_of((*replay::g_textures).resolved, [&](const auto& binding) {
        return binding.texture == texture;
    });
}

inline void after_base(VkCommandBuffer cb, const Targets& t, bool emitted) {
    const U now = native_capture::frame();
    if (mode() == Mode::off || !replay_window(now) || (*t_parallel_worker) || !emitted) return;
    auto& proof = replay_proof();
    if (proof.after_span || !proof.matched || !proof.publication || proof.publication->order.remaining() ||
            t.color_count != 1 || t.colors[0] != proof.color || t.depth != proof.depth) return;
    auto* raw = image_of(proof.color);
    auto* depth = image_of(proof.depth);
    if (!raw || !depth || raw->image != proof.color_image || depth->image != proof.depth_image) return;
    draw_end_rendering(cb, 6);
    debug_snapshot(cb, *raw, snapshot_tag(now, 3));
    debug_snapshot(cb, *depth, snapshot_tag(now, 4));
    proof.after_span = true;
}

inline void before_blur(VkCommandBuffer cb, const Targets& t, const auto* fragment) {
    const U now = native_capture::frame();
    if (mode() == Mode::off || !replay_window(now) || (*t_parallel_worker) || !fragment ||
            fragment->hash != first_filter) return;
    auto& proof = replay_proof();
    if (!proof.color || proof.before_filter || t.color_count != 1 || t.colors[0] == proof.color) return;
    auto* raw = image_of(proof.color);
    auto* depth = image_of(proof.depth);
    if (!samples(proof.color) || !raw || !depth || raw->image != proof.color_image || depth->image != proof.depth_image)
        return;
    draw_end_rendering(cb, 6);
    debug_snapshot(cb, *raw, snapshot_tag(now, 0));
    debug_snapshot(cb, *depth, snapshot_tag(now, 1));
    proof.scratch = t.colors[0];
    if (const auto* scratch = image_of(proof.scratch)) proof.scratch_image = scratch->image;
    proof.before_filter = true;
}

inline void after_blur(VkCommandBuffer cb, const Targets& t, const auto* fragment, bool emitted) {
    const U now = native_capture::frame();
    if (mode() == Mode::off || !replay_window(now) || (*t_parallel_worker) || !emitted || !fragment ||
            fragment->hash != second_filter) return;
    auto& proof = replay_proof();
    if (!proof.before_filter || proof.after_filter || t.color_count != 1 || t.colors[0] != proof.color ||
            !samples(proof.scratch)) return;
    auto* raw = image_of(proof.color);
    if (!raw || raw->image != proof.color_image) return;
    draw_end_rendering(cb, 6);
    debug_snapshot(cb, *raw, snapshot_tag(now, 2));
    proof.after_filter = true;
    const U remaining = proof.publication ? proof.publication->order.remaining() : 0;
    nx::log("native-world-ao: frame %llu candidates %llu matched %llu issued %llu remaining %llu",
            now, proof.candidates, proof.matched, proof.issued, remaining);
}

}  // namespace native_ao

#include "gaussian_splice.h"
#include "gaussian_witness.h"
