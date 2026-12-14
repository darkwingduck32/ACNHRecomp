#pragma once

#include "native_bypass.h"
#include "nvn_draw_state.h"
#include "nvn_shaders.h"
#include "nvn_visible_run.h"
#include "nvn_vk.h"
#include <algorithm>
#include <charconv>
#include <optional>
#include <string_view>

namespace nx::nvn {
std::shared_ptr<CmdList> peek_list(uint64_t handle);
uint64_t recorded_draws();
void native_bypass_record_counters();
bool native_bypass_snapshot_depth(VkCommandBuffer cb, GpuImage& img, uint64_t tag);
}

namespace native_bypass {
using namespace nx::nvn;
inline constexpr U kTag = 0x4e41544956454142ull;
inline constexpr U kHybrid = 0x4859425249445f30ull;
inline constexpr U kHybridDepth = 0x4859425249445f32ull;
inline constexpr U kPresentTrimColor = 0x505245535452494dull;
inline constexpr U kCompact = 0x434f4d5041435430ull;
inline constexpr U kDepthObserve = 0x44455054484f4253ull;

inline bool tagged(const Cmd& cmd) {
    return cmd.op == Cmd::CallList && cmd.n == 0 && cmd.a[7] == kTag && cmd.a[8];
}

inline bool compact_marker(const Cmd& cmd) {
    return visible_call(cmd) && cmd.a[2] == kCompact && cmd.a[7] == kTag &&
           (cmd.a[6] == kHybrid || cmd.a[6] == kHybridDepth || cmd.a[6] == kPresentTrimColor);
}

struct CompactEntry {
    U sequence = 0;
    std::array<float, 12> model{};
};

inline CompactEntry compact_entry(const Cmd& marker, const CmdList& list, size_t index) {
    CompactEntry entry;
    if (index < marker.n && marker.blob < list.blobs.size()) {
        const auto& bytes = list.blobs[marker.blob];
        if (bytes.size() == sizeof(CompactEntry) * marker.n)
            std::memcpy(&entry, bytes.data() + index * sizeof(CompactEntry), sizeof entry);
    }
    return entry;
}

inline U child_fingerprint(const CmdList& list) {
    U hash = 14695981039346656037ull;
    auto add = [&](U word) { hash = (hash ^ word) * 1099511628211ull; };
    add(list.cmds.size());
    add(list.blobs.size());
    add(list.logical_size());
    add(list.own_dispatches);
    if (list.cmds.size() == 1) {
        const Cmd& command = list.cmds.front();
        add(command.op);
        add(command.n);
        add(command.mask);
        for (U arg : command.a) add(arg);
        for (int32_t arg : command.i) add(uint32_t(arg));
    }
    return hash;
}

inline void mark(Cmd& cmd, const nx::CPU& cpu) {
    const auto* call = active_call;
    if (!call || call->count != 1 || cpu.x[1] != 1 || cpu.x[30] != call->lr ||
        cpu.x[30] != nx::kModuleBase + 0x146b404 ||
        cpu.x[0] != call->command_buffer || cpu.x[2] != call->handles) return;
    cmd.a[7] = kTag;
    cmd.a[8] = call->sequence;
}

inline void recorded(const Cmd& cmd, U buffer, size_t index) {
    const auto& call = *active_call;
    if (!in_window(call.accepted.frame)) return;
    // This remains inside the recorder lock. peek_list does not mark the child used.
    const auto list = peek_list(cmd.a[0]);
    Row row{9, call.accepted.selector, call.accepted.frame, cmd.a[8], buffer, cmd.a[0], index,
            list ? child_fingerprint(*list) : 0, list ? list->epoch : 0};
    if (list) {
        row.words[0] = uint32_t(list->cmds.size());
        row.words[1] = uint32_t(list->blobs.size());
        row.words[2] = uint32_t(list->calls.size());
        row.words[3] = list->own_dispatches;
        if (list->cmds.size() == 1) {
            const auto& leaf = list->cmds.front();
            row.words[4] = uint32_t(leaf.op) + 1; // zero means no single command
            row.words[5] = leaf.n;
            row.words[6] = leaf.mask;
            for (size_t i = 0; i < 4; ++i) row.words[7 + i] = uint32_t(leaf.i[i]);
        }
    }
    sink().add(row);
}

inline void sealed(const CmdList& list, U buffer) {
    U index = 0;
    for (const auto& cmd : list.cmds) {
        if (tagged(cmd)) {
            Row row{12, 0, frame(), cmd.a[8], list.handle, buffer, index, list.epoch, list.logical_size()};
            sink().add(row);
        } else if (compact_marker(cmd)) {
            for (size_t member = 0; member < cmd.n; ++member) {
                const auto entry = compact_entry(cmd, list, member);
                sink().add(Row{12, 1, frame(), entry.sequence, list.handle, buffer,
                               index, list.epoch, list.logical_size()});
            }
        }
        ++index;
    }
}

inline void record_counters(U ends, U commands, U calls, U unknown_buffers, U physical, U cuts) {
    Row row{11, 0, frame(), ends, commands, calls, unknown_buffers, physical, cuts};
    const U draws = recorded_draws();
    row.words[0] = uint32_t(draws);
    row.words[1] = uint32_t(draws >> 32);
    sink().add(row);
}

inline U shader_hash(const ShaderInfo& shader) {
    U hash = 0;
    const char* start = shader.hash.data();
    const auto result = std::from_chars(start, start + shader.hash.size(), hash, 16);
    return result.ec == std::errc{} && result.ptr == start + shader.hash.size() ? hash : 0;
}

inline bool program_matches(U program, std::string_view vertex, std::string_view fragment) {
    const auto* shaders = program_shaders(program);
    if (!shaders || shaders->size() != 2 || program_missing_stages(program)) return false;
    uint32_t known = 0;
    for (const auto* shader : *shaders) {
        if (shader->stage == ShaderStage::Vertex && shader->hash == vertex) known |= 1;
        if (shader->stage == ShaderStage::Fragment && shader->hash == fragment && !shader->depth_pass) known |= 2;
        if (!shader->masks_known || shader->written_storage) return false;
        for (const auto& binding : shader->refl.bindings)
            if (binding.type == DescriptorType::StorageImage || binding.type == DescriptorType::StorageTexelBuffer)
                return false;
    }
    return known == 3;
}

inline bool program_is_main_color(U program) {
    return program_matches(program, "c0aa42f5f330ef6d", "20bd0cfd20c2db06");
}

inline bool program_is_main_depth(U program) {
    return program_matches(program, "f6b2598606445ade", "9defa7b050d05f3b");
}

inline bool indexed_leaf(const CmdList& list) {
    if (list.cmds.size() != 1 || list.logical_size() != 1 || !list.blobs.empty() ||
        !list.calls.empty() || list.own_dispatches) return false;
    const Cmd& leaf = list.cmds.front();
    return leaf.op == Cmd::DrawElements && leaf.n == 4 && leaf.mask <= 2 && leaf.i[0] > 0 &&
           leaf.i[1] == 0 && leaf.i[2] == 0 && leaf.i[3] == 1 && leaf.a[0];
}

inline bool guarded_leaf(const CmdList& list) {
    if (!indexed_leaf(list)) return false;
    const Cmd& leaf = list.cmds.front();
    return leaf.mask == 1 && leaf.i[0] == 6;
}

struct OwnedDepthMesh {
    const char* archive;
    const char* model;
    uint32_t index_type, index_count, index_offset, verified_members;
    U index_digest;
    const float (*positions)[3];
    size_t vertex_count;
    const uint32_t* indices;
};

#include "generated/owned_depth_meshes.h"

struct IndexWitness {
    U archive_origin = 0, offset = 0, digest = 0;
};

inline bool index_witness(const Cmd& leaf, IndexWitness& witness) {
    const auto* pool = pool_at_gpu(leaf.a[0], &witness.offset);
    const U bytes = U(leaf.i[0]) << leaf.mask;
    if (!pool || !pool->memory || witness.offset > pool->size || bytes > pool->size - witness.offset || bytes > 65536)
        return false;
    std::vector<uint8_t> content(size_t(bytes), 0);
    if (!native_capture::read_metadata(content.data(), pool_host(*pool, witness.offset), content.size())) return false;
    witness.archive_origin = pool->gpu;
    witness.digest = 14695981039346656037ull;
    for (uint8_t byte : content) witness.digest = (witness.digest ^ byte) * 1099511628211ull;
    return true;
}

inline bool stock_model_matches(const UpstreamPair& pair, const LiveResource& source) {
    std::array<float, 12> model_uniform{};
    const auto* stock_model = replay::guest_bytes(pair.uniform_address);
    return stock_model && native_capture::read_metadata(model_uniform.data(), reinterpret_cast<U>(stock_model),
                                                       sizeof model_uniform) &&
           !std::memcmp(model_uniform.data(), source.transform.data(), sizeof model_uniform);
}

inline std::optional<uint32_t> select_depth_mesh(const UpstreamPair& pair, LiveResource& source) {
    if (!typed_resource(pending.frame, {pending.manager, pending.node}, source)) return std::nullopt;
    const auto child = peek_list(pair.child);
    if (!child || !indexed_leaf(*child)) return std::nullopt;
    const Cmd& leaf = child->cmds.front();
    IndexWitness indices;
    if (!index_witness(leaf, indices) || (indices.archive_origin & 0xffff)) return std::nullopt;
    const U model = read_pointer(source.model + 8);
    const U archive = archive_name(source.resource);
    std::optional<uint32_t> found;
    for (uint32_t slot = 0; slot < std::size(depth_meshes); ++slot) {
        const OwnedDepthMesh& mesh = depth_meshes[slot];
        if (leaf.mask != mesh.index_type || uint32_t(leaf.i[0]) != mesh.index_count ||
                indices.offset != mesh.index_offset || indices.digest != mesh.index_digest ||
                !has_name(model, mesh.model) || !has_name(archive, mesh.archive)) continue;
        if (found) return std::nullopt;
        found = slot;
    }
    return found && stock_model_matches(pair, source) ? found : std::nullopt;
}

inline std::optional<uint32_t> select_color_shape(const UpstreamPair& pair, LiveResource& source) {
#ifdef NX_NATIVE_TERRAIN_PRESENT_COMPOSED
    if (!present_trim_expand_requested() || !typed_resource(pending.frame, {pending.manager, pending.node}, source) ||
            !source.widened_color) return std::nullopt;
    const auto child = peek_list(pair.child);
    if (!child || !indexed_leaf(*child)) return std::nullopt;
    const Cmd& leaf = child->cmds.front();
    IndexWitness indices;
    if (!index_witness(leaf, indices) || (indices.archive_origin & 0xffff)) return std::nullopt;
    const U model = read_pointer(source.model + 8);
    const U archive = archive_name(source.resource);
    std::optional<uint32_t> found;
    for (uint32_t slot = 0; slot < color_shapes.size(); ++slot) {
        const auto& shape = color_shapes[slot];
        if (leaf.mask != shape.index_type || uint32_t(leaf.i[0]) != shape.index_count ||
                indices.offset != shape.index_offset || indices.digest != shape.index_digest ||
                !has_name(model, shape.model) || !has_name(archive, shape.archive)) continue;
        if (found) return std::nullopt;
        found = slot + 1;
    }
    return found && stock_model_matches(pair, source) ? found : std::nullopt;
#else
    return std::nullopt;
#endif
}

inline bool guarded_color_leaf(const CmdList& child, uint32_t slot) {
    if (!slot) return guarded_leaf(child);
#ifdef NX_NATIVE_TERRAIN_PRESENT_COMPOSED
    if (slot > color_shapes.size() || !indexed_leaf(child)) return false;
    const auto& shape = color_shapes[slot - 1];
    const auto& leaf = child.cmds.front();
    IndexWitness indices;
    return leaf.mask == shape.index_type && uint32_t(leaf.i[0]) == shape.index_count && index_witness(leaf, indices) &&
           !(indices.archive_origin & 0xffff) && indices.offset == shape.index_offset && indices.digest == shape.index_digest;
#else
    return false;
#endif
}

inline bool guarded_depth_leaf(const CmdList& child, uint32_t slot) {
    if (!indexed_leaf(child)) return false;
    if (!present_trim_depth_proof()) return true;
    if (slot >= std::size(depth_meshes)) return false;
    const auto& mesh = depth_meshes[slot];
    const auto& leaf = child.cmds.front();
    IndexWitness indices;
    return leaf.mask == mesh.index_type && uint32_t(leaf.i[0]) == mesh.index_count && index_witness(leaf, indices) &&
           !(indices.archive_origin & 0xffff) && indices.offset == mesh.index_offset && indices.digest == mesh.index_digest;
}

struct RecordState {
    U program = 0, color = 0, depth = 0;
    bool target_is_main = false;
    bool test_only_known = false;
    bool depth_write_known = false;

    void update(const Cmd& cmd, const CmdList& parent) {
        switch (cmd.op) {
            case Cmd::BindProgram:
                program = cmd.a[0];
                break;
            case Cmd::SetRenderTargets: {
                color = cmd.a[0];
                depth = cmd.a[8];
                target_is_main = false;
                if (cmd.n != 1 || cmd.blob >= parent.blobs.size()
                    || parent.blobs[cmd.blob].size() != sizeof(TargetViews)) break;
                TargetViews view{};
                std::memcpy(&view, parent.blobs[cmd.blob].data(), sizeof view);
                if (view.format[0] || view.format[8] || view.level[0] || view.level[8] ||
                    view.layer[0] || view.layer[8]) break;
                const auto* color_texture = get<Texture>(color);
                const auto* depth_texture = get<Texture>(depth);
                target_is_main = color_texture && color_texture->width == 1280 && color_texture->height == 720
                                 && color_texture->format == 63 && !color_texture->samples && depth_texture
                                 && depth_texture->width == 1280 && depth_texture->height == 720
                                 && depth_texture->format == 52 && !depth_texture->samples;
                break;
            }
            case Cmd::BindDepthStencilState: {
                test_only_known = false;
                depth_write_known = false;
                if (cmd.blob >= parent.blobs.size() || parent.blobs[cmd.blob].size() != sizeof(DepthStencilInfo)) break;
                DepthStencilInfo state{};
                std::memcpy(&state, parent.blobs[cmd.blob].data(), sizeof state);
                test_only_known = state.depth_test && !state.depth_write && !state.stencil_test;
                depth_write_known = state.depth_test && state.depth_write && !state.stencil_test;
                break;
            }
            case Cmd::CallList: {
                const auto child = peek_list(cmd.a[0]);
                if (!child || cmd.n || !std::all_of(child->cmds.begin(), child->cmds.end(), [](const Cmd& item) {
                        return item.op != Cmd::CallList && item.op != Cmd::SetRenderTargets
                               && item.op != Cmd::BindProgram && item.op != Cmd::BindDepthStencilState;
                    }))
                    *this = {};
                break;
            }
            default:
                break;
        }
    }
};

inline bool diagnostic_cut(Cmd& cmd, U buffer, const RecordState& state) {
    if (!tagged(cmd)) return false;
    const Accepted& accepted = active_call->accepted;
    const bool observe_depth = accepted.selector == 2 && depth_observation_enabled();
    const bool hybrid_depth = accepted.selector == 2 && depth_hybrid_enabled();
    const bool trim = accepted.selector == 0 && present_trim_recording(accepted.frame);
    if ((!trim && accepted.frame != sink().start) || (accepted.selector != 0 && !observe_depth && !hybrid_depth) ||
            (accepted.caller != 0x1461b08 && accepted.caller != 0x1461b20 && accepted.caller != 0x1461b38))
        return false;
    if (!verified_base_0(accepted.frame, {accepted.manager, accepted.node})) return false;
    const auto child = peek_list(cmd.a[0]);
    const bool leaf = child && guarded_leaf(*child);
    if (observe_depth || hybrid_depth) {
        if (leaf && state.target_is_main && state.depth_write_known && program_is_main_depth(state.program)) {
            cmd.a[6] = hybrid_depth ? kHybridDepth : kDepthObserve;
            cmd.a[5] = accepted.frame;
        }
        return false;
    }
    const bool program = program_is_main_color(state.program);
    const bool match = leaf && program && state.target_is_main && state.test_only_known;
    if (trim) {
        if (match) {
            cmd.a[6] = kPresentTrimColor;
            cmd.a[5] = accepted.frame;
        }
        return false;
    }
    const bool suppress = match && cut_enabled();
    if (match && !suppress && hybrid_enabled() && !depth_hybrid_enabled()) {
        cmd.a[6] = kHybrid;
        cmd.a[5] = accepted.frame;
    }
    Row row{14, uint32_t(suppress), accepted.frame, cmd.a[8], buffer, cmd.a[0],
            state.program, state.color, state.depth};
    row.words[0] = leaf;
    row.words[1] = program;
    row.words[2] = state.target_is_main;
    row.words[3] = state.test_only_known;
    row.words[4] = match;
    sink().add(row);
    return suppress;
}

inline void append_hybrid_instance(Cmd& cmd, CmdList& list) {
    if (!tagged(cmd) || (cmd.a[6] != kHybrid && cmd.a[6] != kHybridDepth)) return;
    std::array<float, 12> model{};
    const Accepted& accepted = active_call->accepted;
    if (!verified_base_0(accepted.frame, {accepted.manager, accepted.node}, &model)) {
        cmd.a[6] = 0;
        return;
    }
    const auto* bytes = reinterpret_cast<const uint8_t*>(model.data());
    cmd.blob = uint32_t(list.blobs.size());
    list.blobs.emplace_back(bytes, bytes + sizeof(model));
}

inline bool compact_uniform(const nx::CPU& cpu, const Cmd& cmd) {
    const uint32_t selector = depth_hybrid_enabled() ? 2 : 0;
    const bool use_compact = pending.frame == sink().start && pending.selector == selector && compact_enabled();
    const bool trim = pending.selector == 0 && present_trim_recording(pending.frame);
    return pending.pass && pending.pass == pass_stamp.sequence && (use_compact || trim) &&
           cpu.x[30] == nx::kModuleBase + 0x146b328 &&
           cmd.i[0] == 0 && cmd.i[1] == 1 && cmd.a[0] && cmd.a[1] == 192;
}

inline void observe_upstream_bind(const nx::CPU& cpu, const Cmd& cmd) {
    if (!enabled() || cpu.x[30] != nx::kModuleBase + 0x146b328 ||
            !(upstream_catalog_enabled() || present_trim_shape_probe() ? upstream_scope() : upstream_candidate())) return;
    Row row{58, 0, pending.frame, pending.manager, pending.node, pending.pass, cpu.x[0], cmd.a[0], cmd.a[1]};
    row.words[0] = uint32_t(cmd.i[0]);
    row.words[1] = uint32_t(cmd.i[1]);
    row.words[2] = GetCurrentThreadId();
    row.words[3] = uint32_t(pending.state);
    row.words[4] = uint32_t(pending.state >> 32);
    sink().add(row);
}

inline void observe_early_bind(const nx::CPU& cpu, const Cmd& cmd) {
    if (cpu.x[30] != nx::kModuleBase + 0x146b328 || !trace_early_candidate()) return;
    Row row{65, pending.selector, pending.frame, pending.manager, pending.node, pending.pass,
            cmd.a[0], cmd.a[1], cpu.x[0]};
    row.words[0] = uint32_t(cmd.i[0]);
    row.words[1] = uint32_t(cmd.i[1]);
    sink().add(row);
}

inline void observe_upstream_call(const Cmd& cmd) {
    if (!enabled() || !tagged(cmd) || !upstream_probe()) return;
    const auto& call = *active_call;
    const auto& accepted = call.accepted;
    const bool depth = accepted.frame == sink().start && accepted.selector == 2 &&
                       (!present_trim_enabled() || present_trim_depth_proof());
    const bool trim = accepted.selector == 0 && present_trim_recording(accepted.frame);
    if ((!depth && !trim) ||
            (!upstream_catalog_enabled() && !(trim && present_trim_shape_probe()) &&
             !verified_base_0(accepted.frame, {accepted.manager, accepted.node}))) return;
    sink().add(Row{60, 0, accepted.frame, call.sequence, accepted.manager, accepted.node,
                   accepted.pass, call.command_buffer, cmd.a[0]});
}

inline void observe_upstream_replay_uniform(const CmdList& list, const Cmd& marker, size_t index,
                                            U address, bool final) {
    if (!enabled() || (!upstream_action() && marker.a[6] != kPresentTrimColor)) return;
    const auto entry = compact_entry(marker, list, index);
    const auto& uniform = (*replay::g_state).uniforms[0][1];
    sink().add(Row{61, final ? 1u : 0u, frame(), entry.sequence, list.handle, index, address,
                   uniform.address, uniform.size});
}

inline void observe_vertex_bank(const nx::CPU& cpu, const Cmd& cmd) {
    if (!authored_world_probe() || frame() != sink().start || cmd.i[0] != 0 ||
            cmd.i[1] != 5 || cmd.a[1] < 0x2ec) return;
    const U caller = cpu.x[30] >= nx::kModuleBase ? cpu.x[30] - nx::kModuleBase : 0;
    Row row{52, 5, frame(), cpu.x[0], cmd.a[0], cmd.a[1], caller, GetCurrentThreadId()};
    U fp = cpu.x[29];
    for (size_t i = 0; i < 5 && fp; ++i) {
        const U lr = read_pointer(fp + 8);
        const U next = read_pointer(fp);
        row.words[i] = lr >= nx::kModuleBase && lr - nx::kModuleBase <= UINT32_MAX
                       ? uint32_t(lr - nx::kModuleBase) : 0;
        if (next <= fp || next - fp > 0x100000) break;
        fp = next;
    }
    sink().add(row);
}

inline bool compact_member(const Cmd& cmd, CmdList& list, U address, bool boundary,
                           const std::array<float, 12>* typed_model = nullptr, uint32_t mesh_slot = 0,
                           bool from_upstream = false) {
    const bool trim = cmd.a[6] == kPresentTrimColor && present_trim_recording(cmd.a[5]);
    const bool hybrid = (cmd.a[6] == kHybrid || cmd.a[6] == kHybridDepth) && compact_enabled();
    if (!tagged(cmd) || !address || (!trim && !hybrid))
        return false;
    const auto& accepted = active_call->accepted;
    CompactEntry entry{cmd.a[8]};
    if (typed_model) entry.model = *typed_model;
    else if (!verified_base_0(accepted.frame, {accepted.manager, accepted.node}, &entry.model)) return false;
    const auto child = peek_list(cmd.a[0]);
    if (!child || !(typed_model ? indexed_leaf(*child) : guarded_leaf(*child))) return false;
    const U digest = child_fingerprint(*child);
    const size_t count = list.cmds.size();
    const Cmd* previous = count && !boundary ? &list.cmds.back() : nullptr;
    const bool extend = previous && compact_marker(*previous) && previous->a[0] == cmd.a[0] &&
                        previous->a[3] == digest && previous->a[4] == child->epoch &&
                        previous->a[5] == accepted.frame && previous->a[6] == cmd.a[6] &&
                        previous->mask == mesh_slot && previous->n < 358;
    if (!extend && list.blobs.size() >= UINT32_MAX) return false;
    append_visible_call(list, cmd.a[0], address, extend);
    Cmd& marker = list.cmds.back();
    if (!extend) {
        marker.a[2] = kCompact;
        marker.a[3] = digest;
        marker.a[4] = child->epoch;
        marker.a[5] = accepted.frame;
        marker.a[6] = cmd.a[6];
        marker.a[7] = kTag;
        marker.a[8] = entry.sequence;
        marker.mask = mesh_slot;
        marker.blob = uint32_t(list.blobs.size());
        list.blobs.emplace_back();
        if (list.scanned_size == count) {
            list.calls.push_back(marker.a[0]);
            list.scanned_size = list.cmds.size();
        }
    }
    if (trim && from_upstream) ++marker.i[0];
    if (!in_window(accepted.frame)) return true;
    const auto* bytes = reinterpret_cast<const uint8_t*>(&entry);
    auto& packet = list.blobs[marker.blob];
    packet.insert(packet.end(), bytes, bytes + sizeof entry);
    Row row{16, extend ? 1u : 0u, accepted.frame, entry.sequence, cmd.a[0], list.cmds.size() - 1,
            digest, child->epoch, marker.n};
    row.words[0] = uint32_t(address);
    row.words[1] = uint32_t(address >> 32);
    row.words[2] = mesh_slot;
    sink().add(row);
    return true;
}

struct ReplayState {
    Row row;
    Row program;
    U total = 0, done = 0;
};

inline ReplayState replay_state(const Cmd& cmd, const CmdList& parent, const CmdList& child,
                                const Targets& targets, int depth) {
    const auto now = frame();
    if (!in_window(now)) return {};
    const auto& state = *replay::g_state;
    ReplayState result{
        Row{10, 0, now, cmd.a[8], parent.handle, child.handle, child_fingerprint(child),
            state.program, child.epoch},
        Row{13, 0, now, cmd.a[8], state.program},
        (*replay::g_stats).total, (*replay::g_stats).done,
    };
    auto& words = result.row.words;
    words[0] = depth;
    words[1] = targets.color_count;
    words[2] = state.depth.depth_test | (state.depth.depth_write << 1) | (state.depth.stencil_test << 2);
    words[30] = uint32_t(state.rasterizer_discard) | (uint32_t(state.render_enable) << 1);
    words[31] = program_missing_stages(state.program);
    result.program.b = targets.colors[0];
    result.program.c = targets.depth;
    result.program.d = targets.views.level[0];
    result.program.e = targets.views.layer[0];
    result.program.f = targets.views.level[8] | (U(targets.views.layer[8]) << 8);
    if (const auto* shaders = program_shaders(state.program)) {
        for (const auto* shader : *shaders) {
            const auto stage = uint32_t(shader->stage);
            if (stage >= 6) continue;
            words[3] |= 1u << stage;
            if (!shader->masks_known || shader->written_storage) words[4] |= 1u << stage;
            for (const auto& binding : shader->refl.bindings) {
                if (binding.type == DescriptorType::StorageImage || binding.type == DescriptorType::StorageTexelBuffer)
                    words[5] |= 1u << stage;
                if (binding.type == DescriptorType::StorageBuffer)
                    result.program.words[13] |= 1u << stage;
            }
            const U hash = shader_hash(*shader);
            result.program.words[2 * stage] = uint32_t(hash);
            result.program.words[2 * stage + 1] = uint32_t(hash >> 32);
        }
    }
    for (unsigned i = 0; i < 9; ++i) {
        const U handle = i == 8 ? targets.depth : targets.colors[i];
        words[17 + i] = targets.views.format[i];
        if (const auto* texture = get<Texture>(handle)) {
            words[8 + i] = texture->format;
            if (i == 0 || (i == 8 && !targets.color_count)) {
                words[26] = texture->width;
                words[27] = texture->height;
                words[28] = texture->samples;
            }
            if (i == 8) words[29] = texture->samples;
        }
    }
    return result;
}

inline void replayed(ReplayState result) {
    result.row.words[6] = uint32_t((*replay::g_stats).total - result.total);
    result.row.words[7] = uint32_t((*replay::g_stats).done - result.done);
    sink().add(result.row);
    sink().add(result.program);
}
}  // namespace native_bypass
