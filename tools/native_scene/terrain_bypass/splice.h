#pragma once

#include "native_bypass_runtime.h"
#include "generated/snapshot.h"
#include "generated/terrain_drum_vert_spv.h"
#include "generated/terrain_frag_spv.h"
#include "generated/terrain_vert_spv.h"
#include <bit>
#include <cmath>
#include <optional>

namespace native_hybrid {
using namespace nx::nvn;
using namespace nx::vk;
using native_bypass::Row;
using native_bypass::U;
using native_scene::Instance;

#include "generated/owned_geometry.h"

inline bool marker(const Cmd& command) {
    return native_bypass::tagged(command) &&
           (command.a[6] == native_bypass::kHybrid || command.a[6] == native_bypass::kHybridDepth);
}

inline bool instance_bind(const Cmd& cmd) {
    return cmd.op == Cmd::BindUniformBuffer && cmd.i[0] == 0 && cmd.i[1] == 1
           && cmd.a[0] && cmd.a[1] == 192;
}

inline bool first_member(const CmdList& list, size_t index) {
    if (!marker(list.cmds[index])) return false;
    if (index < 2) return true;
    return !marker(list.cmds[index - 2]) || !instance_bind(list.cmds[index - 1]);
}

inline bool depth_marker(const Cmd& command) {
    return native_bypass::tagged(command) && command.a[6] == native_bypass::kDepthObserve;
}

inline void reference_world_inputs(U parent, U sequence) {
    if (!native_bypass::authored_world_probe()) return;
    const U now = native_bypass::frame();
    const auto& state = *replay::g_state;
    auto read_block = [&](Row& row, unsigned bank, size_t offset, unsigned first, size_t bytes) {
        const auto& slot = state.uniforms[0][bank];
        if (!slot.address || offset > slot.size || bytes > slot.size - offset) return false;
        const auto* memory = replay::guest_bytes(slot.address);
        if (!memory || !native_capture::read_metadata(row.words.data() + first,
                                                       reinterpret_cast<U>(memory + offset), bytes)) return false;
        row.a = slot.address;
        row.b = slot.size;
        return true;
    };
    Row parameters{53, 5, now, 0, 0, parent, sequence, state.program};
    if (read_block(parameters, 5, 0x2d0, 0, 7 * sizeof(float))) {
        parameters.words[7] = std::bit_cast<uint32_t>(9167.32421875f);
        parameters.words[31] = 0xff;
        native_bypass::sink().add(parameters);
    }
    Row camera{54, 0, now, 0, 0, parent, sequence, state.program};
    if (read_block(camera, 0, 0, 0, 48) && read_block(camera, 0, 7 * 16, 12, 64))
        native_bypass::sink().add(camera);
    Row model{55, 1, now, 0, 0, parent, sequence, state.program};
    if (read_block(model, 1, 0, 0, 48)) native_bypass::sink().add(model);
}

struct DepthObservation {
    size_t first = 0, last = 0;
    U sequence = 0, parent = 0;
    U attempted = 0, drawn = 0;
    GpuImage* depth = nullptr;
    bool before = false;

    void begin(VkCommandBuffer cb, const Targets& targets, const CmdList& list, size_t index) {
        const Cmd& lead = list.cmds[index];
        if (depth || !depth_marker(lead) || native_bypass::frame() != lead.a[5] + 1) return;
        if (index >= 2 && depth_marker(list.cmds[index - 2]) && instance_bind(list.cmds[index - 1])) return;
        size_t end = index;
        while (end + 2 < list.cmds.size() && instance_bind(list.cmds[end + 1]) &&
                depth_marker(list.cmds[end + 2]) && list.cmds[end + 2].a[0] == lead.a[0])
            end += 2;
        const auto members = (end - index) / 2 + 1;
        const auto& state = *replay::g_state;
        if (members != 358 || targets.color_count != 1 || !native_bypass::program_is_main_depth(state.program) ||
                !state.depth.depth_test || !state.depth.depth_write || state.depth.stencil_test ||
                targets.views.level[0] || targets.views.layer[0] || targets.views.level[8] || targets.views.layer[8])
            return;
        auto* color = image_of(targets.colors[0]);
        auto* image = image_of(targets.depth);
        if (!color || !image || image->format != VK_FORMAT_D32_SFLOAT || image->width != 1280 ||
                image->height != 720 || image->aspect != VK_IMAGE_ASPECT_DEPTH_BIT) return;
        const VkFormat format = view_format(*color, targets.views.format[0]);
        const auto color_view = attachment_view(*color, 0, 0, format);
        const auto depth_view = attachment_view(*image, 0, 0);
        const auto* tex = get<Texture>(targets.depth);
        if (!color_view || !depth_view || !tex || tex->samples) return;
        first = index;
        last = end;
        sequence = lead.a[8];
        parent = list.handle;
        depth = image;
        attempted = (*replay::g_stats).total;
        drawn = (*replay::g_stats).done;
        Row row{17, 2, native_bypass::frame(), sequence, parent, targets.colors[0], targets.depth,
                reinterpret_cast<U>(color_view), reinterpret_cast<U>(depth_view)};
        auto& w = row.words;
        w[0] = uint32_t(members);
        w[1] = state.depth.depth_func;
        w[2] = uint32_t(vk_compare(state.depth.depth_func));
        w[3] = state.depth.depth_test | (state.depth.depth_write << 1) | (state.depth.stencil_test << 2);
        w[4] = state.mask.mask[0];
        w[5] = state.polygon.cull;
        w[6] = state.polygon.front;
        w[7] = state.polygon.mode;
        w[8] = state.polygon.offset_enables;
        w[9] = bool(state.polygon.offset_enables & (1u << std::min(2u, state.polygon.mode)));
        w[10] = std::bit_cast<uint32_t>(state.bias_units);
        w[11] = std::bit_cast<uint32_t>(state.bias_factor);
        w[12] = std::bit_cast<uint32_t>(state.bias_clamp);
        w[13] = uint32_t(format);
        w[14] = uint32_t(image->format);
        w[15] = image->width;
        w[16] = image->height;
        w[17] = tex->samples;
        w[18] = targets.views.level[0] | (uint32_t(targets.views.layer[0]) << 8);
        w[19] = targets.views.level[8] | (uint32_t(targets.views.layer[8]) << 8);
        for (size_t i = 0; i < 4; ++i) {
            w[20 + i] = uint32_t(state.viewport[i]);
            w[24 + i] = uint32_t(state.scissor[i]);
        }
        w[28] = pass_open_on(targets);
        w[29] = state.color.blend_enable[0];
        w[30] = std::bit_cast<uint32_t>(state.depth_near);
        w[31] = std::bit_cast<uint32_t>(state.depth_far);
        native_bypass::sink().add(row);
        reference_world_inputs(parent, sequence);
        draw_end_rendering(cb, 6);
        before = native_bypass_snapshot_depth(cb, *depth, 0xD2000000);
        if (state.mask.mask[0]) debug_snapshot(cb, *color, 0xD2000010);
    }

    void end(VkCommandBuffer cb, const Targets& targets, size_t index) {
        if (!depth || index != last) return;
        const U stock_attempts = (*replay::g_stats).total - attempted;
        const U stock_draws = (*replay::g_stats).done - drawn;
        cb = frame_cb(cb);
        draw_end_rendering(cb, 6);
        const bool after = native_bypass_snapshot_depth(cb, *depth, 0xD2000001);
        if ((*replay::g_state).mask.mask[0])
            if (auto* color = image_of(targets.colors[0])) debug_snapshot(cb, *color, 0xD2000011);
        Row row{18, 2, native_bypass::frame(), sequence, parent, stock_attempts, stock_draws, before, after};
        row.words[0] = uint32_t(first);
        row.words[1] = uint32_t(last);
        native_bypass::sink().add(row);
        nx::log("native-terrain selector 2: %llu stock draws, D32 snapshots %d %d",
                stock_draws, int(before), int(after));
        depth = nullptr;
    }
};

inline bool select_camera(U frame, U view_caller, std::array<float, 16>& camera) {
    std::array<float, 16> view{}, projection{};
    bool have_view = false, have_projection = false;
    auto& sink = native_bypass::sink();
    std::lock_guard lock(sink.lock);
    if (sink.dropped) return false;
    for (const Row& row : sink.rows) {
        if (row.frame != frame) continue;
        if (row.type == 3 && row.c == view_caller) {
            if (have_view && std::memcmp(view.data(), row.words.data(), 48)) return false;
            std::memcpy(view.data(), row.words.data(), 48);
            have_view = true;
        } else if (row.type == 4 && row.c == 0x3883ab0) {
            float far_plane = 0, aspect = 0;
            std::memcpy(&far_plane, &row.words[17], sizeof(float));
            std::memcpy(&aspect, &row.words[22], sizeof(float));
            if (far_plane != 100000.0f || !std::isfinite(aspect) || std::abs(aspect - 16.0 / 9.0) > 1e-5)
                continue;
            if (have_projection && std::memcmp(projection.data(), row.words.data(), 64)) return false;
            std::memcpy(projection.data(), row.words.data(), 64);
            have_projection = true;
        }
    }
    if (!have_view || !have_projection) return false;
    view[15] = 1;
    for (size_t col = 0; col < 4; ++col) {
        double p[4]{};
        for (size_t row = 0; row < 4; ++row)
            for (size_t k = 0; k < 4; ++k)
                p[row] += double(projection[4 * row + k]) * view[4 * k + col];
        camera[col] = float(p[0]);
        camera[col + 4] = float(-p[1]);
        camera[col + 8] = float(0.5 * (p[2] + p[3]));
        camera[col + 12] = float(p[3]);
    }
    return std::all_of(camera.begin(), camera.end(), [](float v) { return std::isfinite(v); });
}

inline bool select_live_drum(U frame, std::array<float, 8>& drum) {
    bool found = false;
    auto& sink = native_bypass::sink();
    std::lock_guard lock(sink.lock);
    if (sink.dropped) return false;
    for (const Row& row : sink.rows) {
        if (row.frame != frame || row.type != 50 || row.subtype != 0 || row.c != 0x39052e0 || row.d != 0x504)
            continue;
        if (found && std::memcmp(drum.data(), row.words.data(), sizeof drum)) return false;
        std::memcpy(drum.data(), row.words.data(), sizeof drum);
        found = true;
    }
    return found && std::all_of(drum.begin(), drum.end(), [](float value) { return std::isfinite(value); }) &&
           drum[4] != 0.0f && drum[7] > 0.0f && std::isfinite(drum[7] / drum[4]);
}

struct DrawConstants {
    std::array<float, 16> camera{};
    std::array<float, 8> drum{};
};
static_assert(offsetof(DrawConstants, drum) == 64 && sizeof(DrawConstants) == 96);

inline bool select_prepared_depth(U source, U replay, DrawConstants& constants) {
#ifdef NX_NATIVE_TERRAIN_PRESENT_DEPTH_PROOF
    if (native_presentation::prepared_frame.load(std::memory_order_acquire) != replay ||
            native_presentation::prepared_source.load(std::memory_order_relaxed) != source ||
            !native_presentation::prepared_deformation) return false;
    const auto& deformation = *native_presentation::prepared_deformation;
    for (size_t i = 0; i < native_bypass::packaged_wave.size(); ++i)
        if (std::bit_cast<uint32_t>(deformation.wave[i]) != native_bypass::packaged_wave[i]) return false;
    if (std::bit_cast<uint32_t>(deformation.drum[3]) != native_bypass::radius_bits) return false;
    constants.camera = native_presentation::prepared_projection;
    std::copy_n(deformation.wave, 4, constants.drum.begin());
    std::copy_n(deformation.drum, 4, constants.drum.begin() + 4);
    if (!std::all_of(constants.camera.begin(), constants.camera.end(), [](float value) { return std::isfinite(value); }) ||
            !std::all_of(constants.drum.begin(), constants.drum.end(), [](float value) { return std::isfinite(value); }) ||
            constants.drum[4] == 0 || !std::isfinite(constants.drum[7] / constants.drum[4]) ||
            native_presentation::prepared_frame.load(std::memory_order_acquire) != replay) return false;
    static thread_local U reported = 0;
    if (reported != replay) {
        reported = replay;
        Row row{68, 0, replay, source};
        std::memcpy(row.words.data(), constants.camera.data(), sizeof constants.camera);
        std::memcpy(row.words.data() + 16, constants.drum.data(), sizeof constants.drum);
        native_bypass::sink().add(row);
    }
    return true;
#else
    return false;
#endif
}

struct PipelineKey {
    VkFormat color, depth;
    VkCompareOp compare;
    VkCullModeFlags cull;
    VkFrontFace front;
    uint32_t mask;
    bool bias;
    bool legacy;
    bool write_depth;
    bool drum;
    auto operator<=>(const PipelineKey&) const = default;
};

inline VkShaderModule module(const uint32_t* words, size_t bytes) {
    VkShaderModuleCreateInfo ci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    ci.codeSize = bytes;
    ci.pCode = words;
    VkShaderModule result = VK_NULL_HANDLE;
    if (p_vkCreateShaderModule(vk_device(), &ci, nullptr, &result) != VK_SUCCESS) return VK_NULL_HANDLE;
    return result;
}

struct Pipeline {
    VkPipeline pipeline = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
};

inline Pipeline create_pipeline(const PipelineKey& key) {
    VkDevice device = vk_device();
    VkShaderModule vs = key.drum ? module(terrain_drum_vert_spv, sizeof terrain_drum_vert_spv)
                                 : module(terrain_vert_spv, sizeof terrain_vert_spv);
    VkShaderModule fs = module(terrain_frag_spv, sizeof(terrain_frag_spv));
    Pipeline result;
    if (vs && fs) {
        VkPipelineShaderStageCreateInfo shaders[2]{
            {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO},
            {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO},
        };
        shaders[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
        shaders[0].module = vs;
        shaders[0].pName = "main";
        shaders[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
        shaders[1].module = fs;
        shaders[1].pName = "main";
        const VkVertexInputBindingDescription bindings[]{
            {0, sizeof(positions[0]), VK_VERTEX_INPUT_RATE_VERTEX},
            {1, sizeof(Instance), VK_VERTEX_INPUT_RATE_INSTANCE},
        };
        constexpr uint32_t model = offsetof(Instance, model);
        constexpr uint32_t rgba = offsetof(Instance, rgba);
        const VkVertexInputAttributeDescription attributes[]{
            {0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0},
            {1, 1, VK_FORMAT_R32G32B32A32_SFLOAT, model},
            {2, 1, VK_FORMAT_R32G32B32A32_SFLOAT, model + 16},
            {3, 1, VK_FORMAT_R32G32B32A32_SFLOAT, model + 32},
            {4, 1, VK_FORMAT_R32G32B32A32_SFLOAT, rgba},
        };
        VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        vi.vertexBindingDescriptionCount = std::size(bindings);
        vi.pVertexBindingDescriptions = bindings;
        vi.vertexAttributeDescriptionCount = std::size(attributes);
        vi.pVertexAttributeDescriptions = attributes;
        VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
        ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
        viewport.viewportCount = viewport.scissorCount = 1;
        VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        raster.polygonMode = VK_POLYGON_MODE_FILL;
        raster.cullMode = key.cull;
        raster.frontFace = key.front;
        raster.depthBiasEnable = key.bias;
        raster.lineWidth = 1.0f;
        VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
        ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        VkPipelineDepthStencilStateCreateInfo depth{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
        depth.depthTestEnable = VK_TRUE;
        depth.depthWriteEnable = key.write_depth;
        depth.depthCompareOp = key.compare;
        VkPipelineColorBlendAttachmentState output{};
        output.colorWriteMask = key.mask;
        VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        blend.attachmentCount = 1;
        blend.pAttachments = &output;
        const VkDynamicState states[]{VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR, VK_DYNAMIC_STATE_DEPTH_BIAS};
        VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
        dynamic.dynamicStateCount = key.bias ? 3 : 2;
        dynamic.pDynamicStates = states;
        VkPipelineRenderingCreateInfo rendering{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
        rendering.colorAttachmentCount = 1;
        rendering.pColorAttachmentFormats = &key.color;
        rendering.depthAttachmentFormat = key.depth;
        const VkPushConstantRange constants{VK_SHADER_STAGE_VERTEX_BIT, 0, key.drum ? 96u : 64u};
        VkPipelineLayoutCreateInfo layout{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        layout.pushConstantRangeCount = 1;
        layout.pPushConstantRanges = &constants;
        if (p_vkCreatePipelineLayout(device, &layout, nullptr, &result.layout) == VK_SUCCESS) {
            VkGraphicsPipelineCreateInfo ci{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
            ci.stageCount = std::size(shaders);
            ci.pStages = shaders;
            ci.pVertexInputState = &vi;
            ci.pInputAssemblyState = &ia;
            ci.pViewportState = &viewport;
            ci.pRasterizationState = &raster;
            ci.pMultisampleState = &ms;
            ci.pDepthStencilState = &depth;
            ci.pColorBlendState = &blend;
            ci.pDynamicState = &dynamic;
            ci.layout = result.layout;
            if (key.legacy) ci.renderPass = compatible_render_pass(1, &key.color, key.depth);
            else ci.pNext = &rendering;
            if ((!key.legacy || ci.renderPass) &&
                    p_vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &ci, nullptr, &result.pipeline) != VK_SUCCESS)
                result.pipeline = VK_NULL_HANDLE;
        }
    }
    if (vs) p_vkDestroyShaderModule(device, vs, nullptr);
    if (fs) p_vkDestroyShaderModule(device, fs, nullptr);
    if (!result.pipeline && result.layout) {
        p_vkDestroyPipelineLayout(device, result.layout, nullptr);
        result.layout = VK_NULL_HANDLE;
    }
    return result;
}

inline Pipeline pipeline_for(const PipelineKey& key) {
    static std::map<std::pair<VkDevice, PipelineKey>, Pipeline> pipelines;
    auto [entry, created] = pipelines.try_emplace({vk_device(), key});
    if (created) entry->second = create_pipeline(key);
    return entry->second;
}

inline U depth_snapshot_tag(uint32_t mesh_slot, bool after) {
    return 0xD2000000ull + U(mesh_slot) * 2 + unsigned(after);
}

inline bool snapshot_catalog_fallback(VkCommandBuffer cb, const Targets& targets, const Cmd& marker, bool after) {
    if (!native_bypass::upstream_catalog_enabled() || marker.a[6] != native_bypass::kHybridDepth ||
            !std::getenv("NX_NATIVE_TERRAIN_HYBRID_SNAPSHOT")) return false;
    auto* depth = image_of(targets.depth);
    if (!depth || depth->format != VK_FORMAT_D32_SFLOAT || depth->width != 1280 || depth->height != 720 ||
            targets.views.level[8] || targets.views.layer[8]) return false;
    draw_merge_flush();
    const bool was_open = pass_open();
    if (was_open && !pass_open_on(targets)) return false;
    if (was_open) draw_end_rendering(cb, 6);
    const bool copied = native_bypass_snapshot_depth(cb, *depth, depth_snapshot_tag(marker.mask, after));
    if (!after && was_open) pass_begin(cb, targets);
    return copied;
}

enum class Outcome : uint32_t { drawn, spans, camera, state, attachment, pipeline, allocation, forced_fallback, drum };

inline std::optional<size_t> try_span(VkCommandBuffer cb, const Targets& targets, const CmdList& list, size_t first) {
    const Cmd& lead = list.cmds[first];
    const U recording_frame = lead.a[5];
    const U replay_frame = native_bypass::frame();
    if (replay_frame != recording_frame + 1 || !native_bypass::in_window(replay_frame)) return std::nullopt;
    size_t last = first;
    std::vector<Instance> batch;
    const bool have_matching_pass = pass_open_on(targets);
    const bool is_compact = native_bypass::compact_marker(lead);
    const bool depth_run = lead.a[6] == native_bypass::kHybridDepth;
    const bool drum_run = depth_run && native_bypass::authored_depth_enabled();
    const bool catalog = drum_run && native_bypass::upstream_catalog_enabled();
    const uint32_t mesh_slot = catalog ? lead.mask : 0;
    const auto* mesh = catalog && mesh_slot < std::size(native_bypass::depth_meshes)
                     ? &native_bypass::depth_meshes[mesh_slot] : nullptr;
    bool depth_before = false, depth_after = false;
    auto finish = [&](Outcome outcome, const PipelineKey* key = nullptr) -> std::optional<size_t> {
        Row row{15, uint32_t(outcome), replay_frame, lead.a[8], list.handle,
                recording_frame, first, last, batch.size()};
        const auto& state = *replay::g_state;
        row.words[0] = state.depth.depth_func;
        row.words[1] = state.color.blend_enable[0];
        row.words[2] = state.mask.mask[0];
        row.words[3] = state.polygon.mode;
        row.words[4] = state.polygon.cull;
        row.words[5] = uint32_t(state.render_enable) | (uint32_t(state.rasterizer_discard) << 1)
                       | (uint32_t(state.alpha_to_coverage) << 2) | (uint32_t(state.depth_clamp) << 3)
                       | (uint32_t(state.depth_bounds) << 4);
        row.words[6] = key ? uint32_t(key->color) : 0;
        row.words[7] = key ? uint32_t(key->depth) : 0;
        row.words[8] = key && key->legacy;
        row.words[9] = key ? uint32_t(key->compare) : 0;
        row.words[10] = have_matching_pass;
        for (size_t i = 0; i < 4; ++i) {
            row.words[11 + i] = uint32_t(state.viewport[i]);
            row.words[15 + i] = uint32_t(state.scissor[i]);
        }
        row.words[19] = is_compact;
        row.words[20] = pass_open_on(targets);
        row.words[21] = depth_run;
        row.words[22] = uint32_t(depth_before) | (uint32_t(depth_after) << 1);
        row.words[23] = drum_run;
        row.words[24] = mesh_slot;
        native_bypass::sink().add(row);
        nx::log("native-terrain hybrid: result %u, record frame %llu, replay frame %llu, %zu instances",
                unsigned(outcome), recording_frame, row.frame, batch.size());
        return outcome == Outcome::drawn ? std::optional<size_t>(last) : std::nullopt;
    };
    const std::array<float, 4> diagnostic_color{1.0f, depth_run ? 1.0f : 0.0f, 1.0f, 1.0f};
    if (is_compact) {
        batch.reserve(lead.n);
        for (size_t i = 0; i < lead.n; ++i) {
            const auto entry = native_bypass::compact_entry(lead, list, i);
            if (!entry.sequence) return finish(Outcome::spans);
            batch.push_back(Instance{0, diagnostic_color, entry.model});
        }
    } else {
        for (;;) {
            const Cmd& item = list.cmds[last];
            Instance instance{0, diagnostic_color, {}};
            if (item.a[5] != recording_frame || item.blob >= list.blobs.size() ||
                    list.blobs[item.blob].size() != sizeof(instance.model)) return finish(Outcome::spans);
            std::memcpy(instance.model.data(), list.blobs[item.blob].data(), sizeof(instance.model));
            batch.push_back(instance);
            if (last + 2 >= list.cmds.size() || !instance_bind(list.cmds[last + 1]) ||
                    !marker(list.cmds[last + 2]) || list.cmds[last + 2].a[6] != lead.a[6]) break;
            last += 2;
        }
    }
    if ((catalog && (!is_compact || !mesh)) || batch.size() != (mesh ? mesh->verified_members : 358) ||
            !std::all_of(batch.begin(), batch.end(), [](const Instance& instance) {
            return std::all_of(instance.model.begin(), instance.model.end(),
                               [](float value) { return std::isfinite(value); });
        })) return finish(Outcome::spans);
    const bool force_fallback = std::getenv("NX_NATIVE_TERRAIN_HYBRID_FORCE_FALLBACK") != nullptr;
    DrawConstants constants;
    if (depth_run && native_bypass::present_trim_depth_proof()) {
        if (!drum_run || !select_prepared_depth(recording_frame, replay_frame, constants)) return finish(Outcome::drum);
        if (force_fallback) return finish(Outcome::forced_fallback);
    } else {
        if (force_fallback) return finish(Outcome::forced_fallback);
        if (!select_camera(recording_frame, drum_run ? 0x7a8830 : 0x374b944, constants.camera))
            return finish(Outcome::camera);
        if (drum_run && !select_live_drum(recording_frame, constants.drum)) return finish(Outcome::drum);
    }
    const auto& state = *replay::g_state;
    const bool expected_program = depth_run ? native_bypass::program_is_main_depth(state.program)
                                            : native_bypass::program_is_main_color(state.program);
    const bool expected_mask = depth_run ? state.mask.mask[0] == 0 : (state.mask.mask[0] & 7) == 7;
    if (!expected_program || !state.depth.depth_test ||
            bool(state.depth.depth_write) != depth_run || state.depth.stencil_test ||
            state.rasterizer_discard || !state.render_enable ||
            state.depth_bounds || state.depth_clamp || state.color.blend_enable[0] || state.alpha_to_coverage ||
            state.polygon.mode != 2 || !expected_mask ||
            state.depth_near != 0 || state.depth_far != 1 || std::getenv("NX_EQUAL_ALWAYS"))
        return finish(Outcome::state);
    if (depth_run && (state.depth.depth_func != 2 || state.polygon.cull != 2 || state.polygon.front != 1 ||
                      state.polygon.offset_enables || state.bias_factor || state.bias_units || state.bias_clamp))
        return finish(Outcome::state);
    if (targets.color_count != 1 || !pass_open_on(targets) || targets.views.level[0] || targets.views.layer[0] ||
            targets.views.level[8] || targets.views.layer[8]) return finish(Outcome::attachment);
    GpuImage* color = image_of(targets.colors[0]);
    GpuImage* depth = image_of(targets.depth);
    const VkExtent2D extent = pass_extent();
    if (!color || !depth || color->nvn_format != 63 || depth->format != VK_FORMAT_D32_SFLOAT ||
            extent.width != 1280 || extent.height != 720) return finish(Outcome::attachment);
    const VkFormat color_format = view_format(*color, targets.views.format[0]);
    if (color_format != VK_FORMAT_R16G16B16A16_SFLOAT && color_format != VK_FORMAT_B10G11R11_UFLOAT_PACK32)
        return finish(Outcome::attachment);
    if (depth_run && (color_format != VK_FORMAT_R16G16B16A16_SFLOAT ||
                      depth->aspect != VK_IMAGE_ASPECT_DEPTH_BIT))
        return finish(Outcome::attachment);
    const auto rect_is_full = [&](const int32_t (&rect)[4]) {
        return rect[0] == 0 && rect[1] == 0 && rect[2] == int32_t(extent.width) && rect[3] == int32_t(extent.height);
    };
    if ((state.has_viewport && !rect_is_full(state.viewport)) ||
            (state.has_scissor && !rect_is_full(state.scissor))) return finish(Outcome::state);
    const bool slack = equal_slack_pass(state.depth);
    const PipelineKey key{
        color_format, depth->format,
        state.depth.depth_func == 3 ? VK_COMPARE_OP_LESS_OR_EQUAL : vk_compare(state.depth.depth_func),
        vk_cull(state.polygon.cull), state.polygon.front ? VK_FRONT_FACE_COUNTER_CLOCKWISE : VK_FRONT_FACE_CLOCKWISE,
        uint32_t(state.mask.mask[0]) & 0xF, slack || bool(state.polygon.offset_enables & 4), render_pass_objects(),
        depth_run, drum_run,
    };
    const Pipeline pipeline = pipeline_for(key);
    if (!pipeline.pipeline) return finish(Outcome::pipeline, &key);
    draw_merge_flush();
    const auto vertices = mesh ? upload(mesh->positions, mesh->vertex_count * sizeof(positions[0]), 16)
                               : upload(positions, sizeof positions, 16);
    const auto elements = mesh ? upload(mesh->indices, mesh->index_count * sizeof(indices[0]), 4)
                               : upload(indices, sizeof indices, 4);
    const auto instances = upload(batch.data(), batch.size() * sizeof(Instance), 16);
    if (!vertices.buffer || !elements.buffer || !instances.buffer) return finish(Outcome::allocation, &key);
    const bool snapshots = std::getenv("NX_NATIVE_TERRAIN_HYBRID_SNAPSHOT") != nullptr;
    if (snapshots) {
        draw_end_rendering(cb, 6);
        if (depth_run) {
            depth_before = native_bypass_snapshot_depth(cb, *depth, depth_snapshot_tag(mesh_slot, false));
            if (!depth_before) return finish(Outcome::attachment, &key);
        } else {
            debug_snapshot(cb, *color, 0xD0000000);
        }
        pass_begin(cb, targets);
        if (!pass_open_on(targets)) return finish(Outcome::attachment, &key);
    }
    const VkBuffer buffers[]{vertices.buffer, instances.buffer};
    const VkDeviceSize offsets[]{vertices.offset, instances.offset};
    const VkViewport viewport{0, 0, float(extent.width), float(extent.height), 0, 1};
    const VkRect2D scissor{{0, 0}, extent};
    p_vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline.pipeline);
    p_vkCmdBindVertexBuffers(cb, 0, 2, buffers, offsets);
    p_vkCmdBindIndexBuffer(cb, elements.buffer, elements.offset, VK_INDEX_TYPE_UINT32);
    p_vkCmdSetViewport(cb, 0, 1, &viewport);
    p_vkCmdSetScissor(cb, 0, 1, &scissor);
    if (key.bias) replay::raster_dynamic(cb, slack);
    p_vkCmdPushConstants(cb, pipeline.layout, VK_SHADER_STAGE_VERTEX_BIT, 0, drum_run ? 96u : 64u, &constants);
    const bool query = zero_draws_begin(cb, depth_run ? "native-terrain hybrid depth" : "native-terrain hybrid color");
    p_vkCmdDrawIndexed(cb, mesh ? mesh->index_count : std::size(indices), uint32_t(batch.size()), 0, 0, 0);
    if (query) zero_draws_end(cb);
    pass_mark_written(depth_run ? 1u << 8 : 1u);
    if (snapshots) {
        draw_end_rendering(cb, 6);
        if (depth_run) {
            depth_after = native_bypass_snapshot_depth(cb, *depth, depth_snapshot_tag(mesh_slot, true));
            if (native_bypass::present_trim_depth_proof()) pass_begin(cb, targets);
        } else {
            debug_snapshot(cb, *color, 0xD0000001);
        }
    }
    return finish(Outcome::drawn, &key);
}
}  // namespace native_hybrid
