#pragma once

#include <nx/runtime.h>

#include "platform.h"

#include <array>
#include <charconv>
#include <cstdlib>
#include <cstring>
#include <set>
#include <string_view>
#include <utility>
#include <vector>

namespace native_feedback {

struct Window {
    uint64_t first = 1;
    uint64_t last = 0;
};

inline bool number(const char* text, uint64_t& result) {
    if (!text)
        return false;
    const char* end = text + std::strlen(text);
    const auto parsed = std::from_chars(text, end, result);
    return parsed.ec == std::errc{} && parsed.ptr == end;
}

inline bool enabled(uint64_t frame = nx::g_frame.load(std::memory_order_relaxed)) {
    static const Window window = [] {
        Window requested;
        if (!number(std::getenv("NX_NATIVE_FEEDBACK_FIRST"), requested.first) ||
            !number(std::getenv("NX_NATIVE_FEEDBACK_LAST"), requested.last) ||
            requested.last < requested.first || requested.last - requested.first >= 120)
            return Window{};
        const auto* main = nx::module_at(nx::kModuleBase);
        constexpr std::pair<uint64_t, uint32_t> opcodes[] = {
#include "pins.h"
        };
        if (!main || std::strcmp(main->info->name, "main") || main->info->text_size < 0x389c700) {
            nx::log("native-feedback: runtime main pin failed");
            return Window{};
        }
        for (const auto& [offset, opcode] : opcodes) {
            if (nx::ld<uint32_t>(main->base + offset) != opcode) {
                nx::log("native-feedback: runtime opcode pin failed");
                return Window{};
            }
        }
        return requested;
    }();
    return frame >= window.first && frame <= window.last;
}

inline thread_local uint64_t slot = 0;

struct Slot {
    const uint64_t previous = slot;
    explicit Slot(uint64_t serial) { slot = serial; }
    ~Slot() { slot = previous; }
};

inline void event(const char* kind, uint64_t lr = 0, uint64_t a = 0, uint64_t b = 0,
                  uint64_t c = 0, uint64_t d = 0, uint64_t e = 0, uint64_t f = 0) {
    const auto frame = nx::g_frame.load(std::memory_order_relaxed);
    if (!enabled(frame))
        return;
    const auto* module = lr ? nx::module_at(lr) : nullptr;
    using Word = unsigned long long;
    nx::log("native-feedback %s %llu %llu %s+%llx %llx %llx %llx %llx %llx %llx",
            kind, Word(frame), Word(nx::plat::monotonic_ns()), module ? module->info->name : "-",
            Word(module ? lr - module->base : lr), Word(a), Word(b), Word(c), Word(d), Word(e), Word(f));
}

inline bool writeback_digest_enabled() {
    static const bool requested = [] {
        const auto* value = std::getenv("NX_NATIVE_FEEDBACK_WRITEBACK_DIGEST");
        return value && std::string_view(value) == "1";
    }();
    return requested;
}

struct WritebackDigest {
    uint64_t value = 14695981039346656037ull;

    void add(uint64_t offset, const uint8_t* bytes, unsigned size) {
        for (unsigned shift = 0; shift < 64; shift += 8) mix(uint8_t(offset >> shift));
        mix(uint8_t(size));
        for (unsigned i = 0; i < size; ++i) mix(bytes[i]);
    }

private:
    void mix(uint8_t byte) { value = (value ^ byte) * 1099511628211ull; }
};

struct ComputeTarget {
    uint64_t cpu, size, gpu, shader, binding;
};

inline bool hash_word(std::string_view hash, uint64_t& word) {
    if (hash.empty()) return false;
    const char* end = hash.data() + hash.size();
    const auto parsed = std::from_chars(hash.data(), end, word, 16);
    return parsed.ec == std::errc{} && parsed.ptr == end;
}

inline thread_local std::vector<ComputeTarget> pending_compute;

inline void compute_target(uint64_t cpu, uint64_t size, uint64_t gpu, std::string_view hash, uint64_t binding) {
    if (!enabled()) return;
    uint64_t shader = 0;
    if (hash_word(hash, shader))
        pending_compute.push_back({cpu, size, gpu, shader, binding});
}

inline void publish_compute_targets(uint64_t serial) {
    for (const auto& target : pending_compute)
        event("compute_target", 0, target.cpu, target.size, target.gpu, target.shader, target.binding, serial);
    pending_compute.clear();
}

inline uint64_t publish_sync_compute_targets() {
    static std::atomic<uint64_t> serial{uint64_t{1} << 63};
    const auto submission = serial.fetch_add(1, std::memory_order_relaxed);
    publish_compute_targets(submission);
    return submission;
}

struct GraphicsRead {
    uint64_t shader, stage_binding, image, levels, layers;
};

struct DrawUse;
inline thread_local DrawUse* active_draw = nullptr;

struct DrawUse {
    DrawUse* const previous = active_draw;
    std::array<GraphicsRead, 64> reads;
    size_t count = 0;
    bool overflow = false;

    DrawUse() {
        if (enabled()) active_draw = this;
    }

    ~DrawUse() { active_draw = previous; }

    void record(GraphicsRead read) {
        if (count < reads.size()) reads[count++] = read;
        else overflow = true;
    }

    void publish(uint64_t destination) const {
        if (!count || !destination) return;
        const auto frame = nx::g_frame.load(std::memory_order_relaxed);
        static thread_local uint64_t last_frame = 0;
        static thread_local std::set<std::array<uint64_t, 6>> seen;
        if (last_frame != frame) {
            seen.clear();
            last_frame = frame;
        }
        for (size_t index = 0; index < count; ++index) {
            const auto& read = reads[index];
            const std::array key{read.shader, read.stage_binding, read.image, destination, read.levels, read.layers};
            if (seen.size() >= 4096) {
                event("graphics_read_limit");
                return;
            }
            if (seen.insert(key).second)
                event("graphics_read", 0, read.shader, read.stage_binding, read.image, destination, read.levels, read.layers);
        }
    }
};

struct SampleUse;
inline thread_local SampleUse* active_sample = nullptr;

struct SampleUse {
    SampleUse* const previous = active_sample;
    uint64_t shader = 0, binding, texture;
    uint32_t stage;
    bool depth, compute, active = false, resolved = false;

    SampleUse(bool is_compute, std::string_view hash, uint64_t slot, uint64_t object, bool comparison,
              uint32_t shader_stage = 0)
        : binding(slot), texture(object), stage(shader_stage), depth(comparison), compute(is_compute) {
        if ((compute ? enabled() : stage && active_draw) && hash_word(hash, shader)) {
            active_sample = this;
            active = true;
        }
    }
    ~SampleUse() {
        if (!active) return;
        active_sample = previous;
        if (compute && !resolved) event("compute_sample_missing", 0, shader, binding, texture, 0, 0, depth);
    }
};

inline void sampled_image(uint64_t image, uint64_t format, uint64_t levels, uint64_t layers, bool rendered) {
    if (auto* sample = active_sample) {
        if (sample->compute) {
            event("compute_sample", 0, sample->shader, sample->binding, sample->texture, image, format, sample->depth);
            event("compute_view", 0, sample->shader, sample->binding, sample->texture, image, levels, layers);
            sample->resolved = true;
        } else if (rendered && active_draw) {
            active_draw->record({sample->shader, uint64_t(sample->stage) << 32 | sample->binding, image, levels, layers});
        }
    }
}

}  // namespace native_feedback
