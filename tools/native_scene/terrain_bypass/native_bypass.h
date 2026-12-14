#pragma once

#include "generated/native_capture.h"
#ifdef NX_NATIVE_TERRAIN_PRESENT_COMPOSED
#include "generated/present_feed.h"
#if __has_include("generated/present_depth_enabled.h")
#include "generated/present_depth_enabled.h"
#endif
#if __has_include("generated/live_window.h")
#include "generated/live_window.h"
#define NX_NATIVE_TERRAIN_PRESENT_LIVE_WINDOW
#endif
#endif
#include <bit>
#include <map>
#include <utility>

#include "pass_source.h"

namespace native_bypass {
using native_capture::Row;
using native_capture::U;
using native_capture::frame;
using native_capture::sink;

#include "generated/authored_wave.h"

#ifdef NX_NATIVE_TERRAIN_PRESENT_COMPOSED
struct OwnedColorShape {
    const char* archive;
    const char* model;
    uint32_t index_type, index_count, index_offset;
    U index_digest;
};

#include "generated/owned_color_shapes.h"
#endif

inline bool runtime_pinned() {
    static const bool value = [] {
        for (const char* flag : {"NX_PARALLEL_PLAN", "NX_PARALLEL_REPLAY", "NX_REPLAY_THREAD",
                                 "NX_VISIBLE_GROUP", "NX_TERRAIN_REJECT_MODE", "NX_SWAP_FS", "NX_SKIP_FS"}) {
            const char* override = std::getenv(flag);
            if (!override || std::strcmp(override, "0")) {
                nx::log("native-terrain probe requires %s=0", flag);
                return false;
            }
        }
        const auto* main = nx::module_at(nx::kModuleBase);
        if (!main || std::strcmp(main->info->name, "main") || main->info->text_size < 0x3906344) return false;
        constexpr std::pair<U, uint32_t> words[] = {
#include "generated/pins.h"
        };
        for (const auto [offset, word] : words)
            if (nx::ld<uint32_t>(main->base + offset) != word) return false;
        nx::log("native-terrain probe pinned ACNH 3.0.3");
        return true;
    }();
    return value;
}

inline bool enabled() {
    static const bool value = [] {
        const auto* observe = std::getenv("NX_NATIVE_TERRAIN_BYPASS_OBSERVE");
        return observe && !std::strcmp(observe, "1") && sink().path && *sink().path && runtime_pinned();
    }();
    return value;
}

inline bool present_trim_live_only() {
#ifdef NX_NATIVE_TERRAIN_PRESENT_LIVE_WINDOW
    static const bool value = [] {
        const auto* flag = std::getenv("NX_NATIVE_TERRAIN_PRESENT_TRIM_LIVE");
        if (!flag || std::strcmp(flag, "1") || (sink().path && *sink().path) ||
                !native_presentation::prepare_before_replay() || !std::getenv("NX_NATIVE_SCENE_LIVE_FRAMES") ||
                !native_capture::live::frame_window().first) return false;
        for (const auto* name : {"NX_PIPELINED", "NX_ASYNC_GPU", "NX_PRESENT_THREAD", "NX_VK_DEFER"}) {
            const auto* value = std::getenv(name);
            if (!value || std::strcmp(value, "0")) return false;
        }
        return runtime_pinned();
    }();
    return value;
#else
    return false;
#endif
}

inline bool present_trim_enabled() {
#ifdef NX_NATIVE_TERRAIN_PRESENT_COMPOSED
    static const bool value = [] {
        const char* flag = std::getenv("NX_NATIVE_TERRAIN_PRESENT_TRIM");
        return flag && !std::strcmp(flag, "1") && native_presentation::enabled() && (enabled() || present_trim_live_only());
    }();
    return value;
#else
    return false;
#endif
}

inline bool present_trim_frame(U frame) {
    if (!present_trim_enabled()) return false;
#ifdef NX_NATIVE_TERRAIN_PRESENT_LIVE_WINDOW
    if (present_trim_live_only()) return frame && native_capture::live::frame_window().contains(frame - 1);
#endif
    return sink().start >= 2 && sink().start <= UINT64_MAX - 2 &&
           frame >= sink().start && frame <= sink().start + 2;
}

inline bool present_trim_depth_proof() {
#ifdef NX_NATIVE_TERRAIN_PRESENT_DEPTH_PROOF
    static const bool value = [] {
        const auto* flag = std::getenv("NX_NATIVE_TERRAIN_PRESENT_DEPTH_PROOF");
        return flag && !std::strcmp(flag, "1") && enabled() && present_trim_enabled() &&
               native_presentation::prepare_before_replay();
    }();
    return value;
#else
    return false;
#endif
}

inline bool present_trim_recording(U frame) {
    return frame != UINT64_MAX && present_trim_frame(frame + 1);
}

inline bool present_trim_shape_probe() {
    static const bool value = [] {
        const auto* flag = std::getenv("NX_NATIVE_TERRAIN_TRACE_PRESENT_SHAPES");
        return flag && !std::strcmp(flag, "1") && present_trim_enabled();
    }();
    return value;
}

inline bool present_trim_expand_requested() {
#ifdef NX_NATIVE_TERRAIN_PRESENT_COMPOSED
    static const bool value = [] {
        const auto* flag = std::getenv("NX_NATIVE_TERRAIN_PRESENT_TRIM_SHAPES");
        const auto* catalog = std::getenv("NX_NATIVE_SCENE_LIVE_TERRAIN");
        return flag && !std::strcmp(flag, "1") && catalog && !color_shapes.empty() &&
               std::string_view(catalog) == color_asset_fingerprint && present_trim_enabled();
    }();
    return value;
#else
    return false;
#endif
}

inline bool in_window(U f) {
    return enabled() && (sink().range(f) || ((present_trim_recording(f) || present_trim_frame(f)) &&
                                           !sink().done.load(std::memory_order_relaxed)));
}

inline bool tracks_recording(U f) { return in_window(f) || present_trim_recording(f); }

inline bool cut_enabled() {
    static const bool value = [] {
        const char* diagnostic = std::getenv("NX_NATIVE_TERRAIN_CUT_SELECTOR0");
        return diagnostic && !std::strcmp(diagnostic, "1") && enabled();
    }();
    return value;
}

inline bool hybrid_enabled() {
    static const bool value = [] {
        const char* flag = std::getenv("NX_NATIVE_TERRAIN_HYBRID");
        return flag && !std::strcmp(flag, "1") && enabled();
    }();
    return value;
}

inline bool compact_enabled() {
    static const bool value = [] {
        const char* flag = std::getenv("NX_NATIVE_TERRAIN_HYBRID_COMPACT");
        return flag && !std::strcmp(flag, "1") && hybrid_enabled();
    }();
    return value;
}

inline bool depth_observation_enabled() {
    static const bool value = [] {
        const char* flag = std::getenv("NX_NATIVE_TERRAIN_OBSERVE_DEPTH");
        return flag && !std::strcmp(flag, "1") && enabled();
    }();
    return value;
}

inline bool depth_hybrid_enabled() {
    static const bool value = [] {
        const char* flag = std::getenv("NX_NATIVE_TERRAIN_HYBRID_DEPTH");
        return flag && !std::strcmp(flag, "1") && compact_enabled();
    }();
    return value;
}

inline bool authored_depth_enabled() {
    static const bool value = [] {
        const char* flag = std::getenv("NX_NATIVE_TERRAIN_HYBRID_DEPTH_DRUM");
        return flag && !std::strcmp(flag, "1") && depth_hybrid_enabled();
    }();
    return value;
}

inline bool upstream_catalog_enabled();

inline bool authored_world_probe() {
    static const bool value = [] {
        const char* flag = std::getenv("NX_NATIVE_TERRAIN_AUTHORED_WORLD");
        return flag && !std::strcmp(flag, "1") && (depth_observation_enabled() || authored_depth_enabled());
    }();
    return value;
}

inline void observe_scene_drum(U context);

inline std::atomic<U> next_sequence{1};
inline thread_local PassStamp pass_stamp;

inline U recording_frame() { return pass_stamp.recording_frame(frame()); }

struct Pass {
    PassStamp previous;
    bool active = false;
    Pass(const nx::CPU& cpu, U base, bool capture_raw = true, U typed_source = 0) {
        if (!enabled() && !present_trim_enabled()) return;
        const U source = present_trim_enabled() ? typed_source : 0;
        const U current_frame = source ? source : frame();
        if (!tracks_recording(current_frame)) {
            if (capture_raw) sink().end(current_frame);
            return;
        }
        if (cpu.x[30] != base + 0x386d430 || cpu.x[2] != 0) return;
        previous = pass_stamp;
        active = true;
        pass_stamp = {next_sequence.fetch_add(1, std::memory_order_relaxed), source};
        if (!capture_raw) return;
        Row row{7, uint32_t(cpu.x[2]), current_frame,
                cpu.x[0], cpu.x[1], cpu.x[3], cpu.x[4], cpu.x[5], cpu.x[30] - base};
        row.words[0] = GetCurrentThreadId();
        row.words[1] = uint32_t(pass_stamp.sequence);
        row.words[2] = uint32_t(pass_stamp.sequence >> 32);
        sink().add(row);
        observe_scene_drum(cpu.x[0]);
    }
    ~Pass() {
        if (active) pass_stamp = previous;
    }
};

struct LiveResource {
    U model = 0;
    U resource = 0;
    bool verified = false;
    bool ambiguous = false;
    std::array<float, 12> transform{};
    bool transform_valid = false;
    bool widened_color = false;
};
struct ModelClass { bool base = false, widened_color = false; };
using RenderNode = std::pair<U, U>;
struct FrameResources {
    std::map<RenderNode, LiveResource> nodes;
    std::map<std::pair<U, U>, ModelClass> identities;
    void clear() { nodes.clear(); identities.clear(); }
};
inline std::mutex resource_lock;
inline RetainedSources<FrameResources, 3> producer_sources;

inline U read_pointer(U address) {
    U result = 0;
    return native_capture::read_metadata(&result, address, sizeof result) ? result : 0;
}

using DrumBits = std::array<uint32_t, 3>;
inline constexpr uint32_t radius_bits = std::bit_cast<uint32_t>(9167.32421875f);

inline void append_drum(Row& row, const DrumBits& bits) {
    row.words[4] = bits[2];  // DrumAngle
    row.words[5] = bits[0];  // DrumOffset
    row.words[6] = bits[1];  // DrumIntensity
    row.words[7] = radius_bits;
}

inline void observe_drum_mgr(U manager, U context, U site) {
    if (!authored_world_probe() || !manager) return;
    const U now = frame();
    if (now != sink().start) return;
    DrumBits bits{};
    if (!native_capture::read_metadata(bits.data(), manager + 0x38, sizeof bits)) return;
    struct Last {
        U frame = 0, manager = 0, site = 0;
        DrumBits bits{};
    };
    static thread_local Last last;
    if (last.frame == now && last.manager == manager && last.site == site && last.bits == bits) return;
    last = {now, manager, site, bits};
    Row row{51, site == 0x146a728 ? 0u : 1u, now, manager, context, site, GetCurrentThreadId()};
    append_drum(row, bits);
    row.words[31] = 0xf0;  // the DrumMgr record owns fields 4–7
    sink().add(row);
}

inline void observe_scene_drum(U context) {
    if (!authored_world_probe() || frame() != sink().start) return;
    const U slot = read_pointer(nx::kModuleBase + 0x4ab2200);
    const U services = read_pointer(slot);
    if (!services) return;
    const U manager = read_pointer(services + 0x78);
    observe_drum_mgr(manager, context, 0x39052e0);

    // FieldUnitModelMgr writes FieldWaveParam to the scene at 0x1468b04.
    const U scene_map = read_pointer(services + 0x50);
    const U scene = scene_map ? read_pointer(scene_map + 0x88) : 0;  // outdoor view 0
    if (!scene || !manager) return;
    std::array<uint32_t, 4> field_wave{}, grass_wave{}, grass_high{};
    DrumBits drum{};
    if (!native_capture::read_metadata(field_wave.data(), scene + 0x504, sizeof field_wave) ||
            !native_capture::read_metadata(grass_wave.data(), scene + 0x4f4, sizeof grass_wave) ||
            !native_capture::read_metadata(grass_high.data(), scene + 0x61c, sizeof grass_high) ||
            !native_capture::read_metadata(drum.data(), manager + 0x38, sizeof drum)) return;
    const bool field_matches = field_wave == packaged_wave;
    const U now = frame();
    Row provenance{56, 1, now, scene, manager, 0x39052e0, 0x1468b04, 0x504, pass_stamp.sequence};
    std::copy(field_wave.begin(), field_wave.end(), provenance.words.begin());
    std::copy(grass_wave.begin(), grass_wave.end(), provenance.words.begin() + 4);
    std::copy(grass_high.begin(), grass_high.end(), provenance.words.begin() + 8);
    provenance.words[12] = uint32_t(field_matches);
    sink().add(provenance);
    if (!field_matches) return;
    Row authored{50, 0, now, scene, manager, 0x39052e0, 0x504, pass_stamp.sequence};
    std::copy(field_wave.begin(), field_wave.end(), authored.words.begin());
    append_drum(authored, drum);
    sink().add(authored);
}

inline bool has_name(U address, const char* name) {
    std::array<char, 32> data{};
    const size_t size = std::strlen(name);
    if (size + 3 > data.size() || !native_capture::read_metadata(data.data(), address, size + 3)) return false;
    return (data[size] == 0 && !std::memcmp(data.data(), name, size))
           || (uint8_t(data[0]) == size && data[1] == 0 && data[size + 2] == 0
               && !std::memcmp(data.data() + 2, name, size));
}

inline U archive_name(U resource) {
    return read_pointer(read_pointer(read_pointer(resource + 56) + 72) + 32);
}

inline bool base_0(U model, U resource) {
    return has_name(read_pointer(model + 8), "Base_0") && has_name(archive_name(resource), "FldUnit");
}

inline bool widened_color_model(U model, U resource) {
#ifdef NX_NATIVE_TERRAIN_PRESENT_COMPOSED
    if (!present_trim_expand_requested()) return false;
    const U type = read_pointer(model + 8);
    for (const auto& shape : color_shapes) {
        if (has_name(type, shape.model)) return has_name(archive_name(resource), shape.archive);
    }
#endif
    return false;
}

inline void producer(U manager, U node, U model, U matrix, uint32_t selector, U caller, bool capture_raw = true,
                     U typed_source = 0) {
    const U now = typed_source ? typed_source : frame();
    if (caller != 0x146aa8c || !tracks_recording(now) || !model || !matrix) return;
    if (capture_raw) native_capture::enqueue(manager, node, model, matrix, selector, caller);
    if (now != sink().start && !present_trim_recording(now)) return;
    const U resource = read_pointer(model + 0x18);
    if (!resource) return;
    std::lock_guard lock(resource_lock);
    auto* sources = producer_sources.record(now);
    if (!sources) return;
    auto [identity, inserted] = sources->identities.try_emplace({model, resource});
    if (inserted) identity->second = {base_0(model, resource), widened_color_model(model, resource)};
    LiveResource item{model, resource, identity->second.base};
    item.widened_color = identity->second.widened_color;
    if ((hybrid_enabled() && (item.verified || upstream_catalog_enabled())) || item.widened_color) {
        item.transform_valid = native_capture::read_metadata(item.transform.data(), matrix, sizeof(item.transform));
        if (!item.transform_valid) item.verified = false;
    }
    auto [entry, first] = sources->nodes.try_emplace({manager, node}, item);
    if (!first && (entry->second.model != model || entry->second.resource != resource ||
                   entry->second.transform != item.transform)) entry->second.ambiguous = true;
}

// The callers hold resource_lock for the complete lifetime of the returned entry.
inline const LiveResource* producer_resource(U source, RenderNode node) {
    const auto* resources = producer_sources.find(source);
    if (!resources) return nullptr;
    const auto found = resources->nodes.find(node);
    return found == resources->nodes.end() || found->second.ambiguous ? nullptr : &found->second;
}

inline bool verified_base_0(U now, RenderNode node, std::array<float, 12>* transform = nullptr) {
    std::lock_guard lock(resource_lock);
    const auto* resource = producer_resource(now, node);
    if (!resource || !resource->verified) return false;
    if (transform) *transform = resource->transform;
    return true;
}

inline bool eligible_color_node(U now, RenderNode node) {
    std::lock_guard lock(resource_lock);
    const auto* resource = producer_resource(now, node);
    return resource && resource->widened_color && resource->transform_valid;
}

inline bool typed_resource(U now, RenderNode node, LiveResource& source) {
    std::lock_guard lock(resource_lock);
    const auto* resource = producer_resource(now, node);
    if (!resource || !resource->transform_valid) return false;
    source = *resource;
    return true;
}

struct Accepted {
    U frame = 0, manager = 0, node = 0, state = 0, caller = 0, pass = 0;
    uint32_t selector = 0;
};
inline thread_local Accepted pending;

inline bool trace_early_draw() {
    static const bool value = [] {
        const char* flag = std::getenv("NX_NATIVE_TERRAIN_TRACE_EARLY_DRAW");
        return flag && !std::strcmp(flag, "1") && depth_observation_enabled();
    }();
    return value;
}

inline bool trace_early_candidate() {
    return trace_early_draw() && pending.frame == sink().start && pending.pass && pending.pass == pass_stamp.sequence &&
           (pending.selector == 0 || pending.selector == 2) &&
           (pending.caller == 0x1461b08 || pending.caller == 0x1461b20 || pending.caller == 0x1461b38) &&
           verified_base_0(pending.frame, {pending.manager, pending.node});
}

inline void observe_early_draw(U node, U owner) {
    if (!trace_early_candidate() || node != pending.node) return;
    const U table = read_pointer(owner + 0x560);
    const U getter = read_pointer(table + 0x20);
    const U expected_table = read_pointer(nx::kModuleBase + 0x4ad11b8) + 0x10;
    const U base_address = read_pointer(owner + 0x5d0);
    int32_t slot = -1;
    uint8_t bank = 0;
    uint16_t bank_stride = 0;
    uint32_t size = 0;
    const bool read_fields = native_capture::read_metadata(&slot, node, sizeof slot) &&
                             native_capture::read_metadata(&bank, owner + 0x599, sizeof bank) &&
                             native_capture::read_metadata(&bank_stride, owner + 0x59a, sizeof bank_stride) &&
                             native_capture::read_metadata(&size, owner + 0x590, sizeof size);
    const int64_t index = int64_t(slot) + int64_t(bank) * bank_stride;
    const uint32_t stride = (size + 255u) & ~255u;
    const bool eligible = table && table == expected_table && getter == nx::kModuleBase + 0x380e150 &&
                          base_address && read_fields && size == 192 && index >= 0;
    const U address = eligible ? base_address + U(index) * stride : 0;
    Row row{64, pending.selector, pending.frame, pending.manager, node, pending.pass, address, size, getter};
    row.words[0] = eligible;
    row.words[1] = uint32_t(slot);
    row.words[2] = bank;
    row.words[3] = bank_stride;
    sink().add(row);
}

inline bool upstream_action() {
    static const bool value = [] {
        const char* flag = std::getenv("NX_NATIVE_TERRAIN_UPSTREAM_DEPTH");
        return flag && !std::strcmp(flag, "1") && authored_depth_enabled();
    }();
    return value;
}

inline bool upstream_catalog_enabled() {
    static const bool value = [] {
        const char* flag = std::getenv("NX_NATIVE_TERRAIN_UPSTREAM_CATALOG");
        return flag && !std::strcmp(flag, "1") && upstream_action();
    }();
    return value;
}

inline bool upstream_shape_probe() {
    static const bool value = [] {
        const char* flag = std::getenv("NX_NATIVE_TERRAIN_TRACE_UPSTREAM_SHAPES");
        return flag && !std::strcmp(flag, "1") && depth_observation_enabled();
    }();
    return value;
}

inline bool upstream_probe() {
    static const bool value = [] {
        const char* flag = std::getenv("NX_NATIVE_TERRAIN_TRACE_UPSTREAM");
        const bool observer = flag && !std::strcmp(flag, "1") && depth_observation_enabled();
        if (!observer && !upstream_shape_probe() && !upstream_action() && !present_trim_enabled()) return false;
        auto digest = [](U address, unsigned size) {
            U result = 14695981039346656037ull;
            for (unsigned i = 0; i < size; ++i) result = (result ^ nx::ld<uint8_t>(address + i)) * 1099511628211ull;
            return result;
        };
        return digest(nx::kModuleBase + 0x146b324, 0xe4) == 0xfdd924cdabc8fc34ull &&
               digest(nx::kModuleBase + 0x380e16c, 0x24) == 0x3653451e06148427ull;
    }();
    return value;
}

inline bool upstream_scope() {
    const bool depth_scope = pending.frame == sink().start && pending.selector == 2 &&
                             (!present_trim_enabled() || present_trim_depth_proof());
    const bool trim_scope = pending.selector == 0 && present_trim_recording(pending.frame);
    return upstream_probe() && (depth_scope || trim_scope) && pending.pass && pending.pass == pass_stamp.sequence &&
           (pending.caller == 0x1461b08 || pending.caller == 0x1461b20 || pending.caller == 0x1461b38);
}

inline bool upstream_candidate() {
    return upstream_scope() && verified_base_0(pending.frame, {pending.manager, pending.node});
}

struct UpstreamPair {
    U buffer = 0, child = 0, handle_address = 0, uniform_address = 0;
    U call_thunk = 0, uniform_thunk = 0, model_data = 0, entries = 0;
    uint8_t entry_flags = 0;
};

bool record_upstream_pair(const UpstreamPair& pair);
void observe_upstream_shape(const UpstreamPair& pair, uint32_t guards);

inline bool upstream_pair(const nx::CPU& cpu, U target, U model, U shader, UpstreamPair& pair) {
    if (!upstream_scope()) return false;
    const bool base_0 = verified_base_0(pending.frame, {pending.manager, pending.node});
    const bool shape_probe = upstream_shape_probe();
    const bool color_shapes = present_trim_shape_probe() && pending.selector == 0 && present_trim_recording(pending.frame);
    const bool widen = present_trim_expand_requested() && pending.selector == 0 &&
                       present_trim_recording(pending.frame) && eligible_color_node(pending.frame, {pending.manager, pending.node});
    const bool catalog = upstream_catalog_enabled();
    if (!base_0 && !shape_probe && !color_shapes && !catalog && !widen) return false;
    const U base = nx::kModuleBase;
    static const U expected_uniform = nx::hle_address("nvnCommandBufferBindUniformBuffer");
    static const U expected_call = nx::hle_address("nvnCommandBufferCallCommands");
    const U uniform_thunk = read_pointer(read_pointer(base + 0x4acf2e8));
    const U call_thunk = read_pointer(base + 0x4b62828);
    const U shape = read_pointer(model);
    const U model_data = read_pointer(read_pointer(model + 8) + 0x20);
    const U entries = read_pointer(model_data + 0xe10);
    const U buffer = read_pointer(read_pointer(shape + 0x18) + 0xb8);
    uint32_t banks = 0;
    int32_t index = -1;
    uint16_t shape_flags = 0;
    uint8_t entry_flags = 0;
    const bool controls = native_capture::read_metadata(&banks, shader + 0xa0, sizeof banks) &&
                          native_capture::read_metadata(&index, model + 0x18, sizeof index) &&
                          native_capture::read_metadata(&shape_flags, shape + 0x36, sizeof shape_flags);
    const U entry = controls && entries && index >= 0 ? entries + U(index) * 0x260 : 0;
    const bool have_entry = controls && entry &&
                            native_capture::read_metadata(&entry_flags, entry + 0x258, sizeof entry_flags);
    const U handle_address = have_entry ? entry + 0x250 : 0;
    const U child = read_pointer(handle_address);
    Row row{57, 0, pending.frame, pending.manager, pending.node, pending.pass, buffer, child, cpu.x[4]};
    row.words[0] = uint32_t(target == base + 0x380e16c) | (uint32_t(uniform_thunk == expected_uniform) << 1) |
                   (uint32_t(cpu.x[2] == 0 && cpu.x[3] == 1 && cpu.x[4] && cpu.x[5] == 192) << 2) |
                   (uint32_t(controls && banks == 0xffffff01u) << 3) |
                   (uint32_t(controls && (shape_flags & 0x20) && have_entry && (entry_flags & 1)) << 4) |
                   (uint32_t(buffer && buffer == cpu.x[1]) << 5) |
                   (uint32_t(call_thunk == expected_call) << 6) | (uint32_t(child != 0) << 7);
    row.words[1] = banks;
    row.words[2] = shape_flags;
    row.words[3] = entry_flags;
    row.words[4] = uint32_t(index);
    row.words[5] = GetCurrentThreadId();
    pair = {buffer, child, handle_address, cpu.x[4], call_thunk, uniform_thunk, model_data, entries, entry_flags};
    if (shape_probe || color_shapes) observe_upstream_shape(pair, row.words[0]);
    const bool action = upstream_action() || (pending.selector == 0 && present_trim_recording(pending.frame));
    const bool direct = (base_0 || catalog || widen) && action && row.words[0] == 0xff && record_upstream_pair(pair);
    if ((base_0 || direct || color_shapes) && in_window(row.frame)) sink().add(row);
    return direct;
}

struct Consumer {
    U caller;
    Accepted previous;
    bool capture_raw;
    explicit Consumer(U caller, bool capture_raw = true)
        : caller(caller), previous(std::exchange(pending, {})), capture_raw(capture_raw) {}
    void accept(U manager, U node, uint32_t selector, U state) {
        const U host_frame = frame();
        const U current_frame = pass_stamp.recording_frame(host_frame);
        if (!pass_stamp.sequence || !tracks_recording(current_frame)) return;
        pending = {current_frame, manager, node, state, caller, pass_stamp.sequence, selector};
        if (current_frame != host_frame && in_window(current_frame))
            sink().add(Row{69, selector, current_frame, host_frame, pass_stamp.sequence, manager, node, state, caller});
        if (!capture_raw) return;
        Row row{2, selector, current_frame, manager, node, 0x146b1e0, state, pass_stamp.sequence, caller};
        row.words[0] = GetCurrentThreadId();
        row.words[31] = 1;
        sink().add(row);
    }
    ~Consumer() { pending = previous; }
};

struct Call;
inline thread_local Call* active_call = nullptr;

struct Call {
    U sequence = 0;
    Accepted accepted;
    U command_buffer = 0;
    U handles = 0;
    U lr = 0;
    uint32_t count = 0;
    Call* previous = nullptr;
    Call(U buffer, U handle_address, U return_address, uint32_t call_count, bool capture) : previous(active_call) {
        active_call = nullptr;
        accepted = std::exchange(pending, {});
        if (!accepted.pass || accepted.pass != pass_stamp.sequence ||
                (pass_stamp.source && accepted.frame != pass_stamp.source) || !tracks_recording(accepted.frame)) return;
        sequence = next_sequence.fetch_add(1, std::memory_order_relaxed);
        command_buffer = buffer;
        count = call_count;
        handles = handle_address;
        lr = return_address;
        active_call = this;
        if (capture) report();
    }
    explicit Call(const nx::CPU& cpu) : Call(cpu.x[0], cpu.x[2], cpu.x[30], uint32_t(cpu.x[1]), true) {}
    void report() const {
        if (!in_window(accepted.frame)) return;
        Row row{8, accepted.selector, accepted.frame, sequence, accepted.manager, accepted.node,
                accepted.state, accepted.caller, accepted.pass};
        row.words[0] = GetCurrentThreadId();
        row.words[1] = count;
        sink().add(row);
    }
    ~Call() { active_call = previous; }
};
}  // namespace native_bypass
