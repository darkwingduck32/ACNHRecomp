#pragma once

#include <nx/runtime.h>

#include "../scene_status.h"

#include <atomic>
#include <charconv>
#include <chrono>
#include <cstdlib>
#include <optional>
#include <string_view>

namespace nx::nvn {
void account_commands(CPU&, size_t count);
inline void account_command(CPU& c) { account_commands(c, 1); }
}

namespace native_scene::exclusive {

inline bool setting(const char* name, std::string_view expected) {
    const char* value = std::getenv(name);
    return value && value == expected;
}

inline std::optional<uint64_t> takeover_after() {
    static const auto requested = []() -> std::optional<uint64_t> {
        const char* value = std::getenv("NX_NATIVE_SCENE_TAKEOVER_AFTER");
        if (!value || !std::getenv("NX_NATIVE_SCENE_CHANNEL") || !setting("NX_HEADLESS", "1") ||
            !setting("NX_LIVE", "0") || !setting("NX_ASYNC_GPU", "0") || !setting("NX_PIPELINED", "0") ||
            !setting("NX_REPLAY_THREAD", "0") || !setting("NX_PRESENT_THREAD", "0") ||
            !setting("NX_PARALLEL_REPLAY", "0") || !setting("NX_VISIBLE_GROUP", "0")) return std::nullopt;
        const std::string_view text(value);
        const char* end = text.data() + text.size();
        uint64_t frame = 0;
        const auto result = std::from_chars(text.data(), end, frame);
        if (result.ec != std::errc{} || result.ptr != end || frame == 1) return std::nullopt;
        return frame;
    }();
    return requested;
}

inline bool from_launch() { return takeover_after() == uint64_t{0}; }

inline bool handle_free() {
    static const bool enabled = from_launch() && setting("NX_NATIVE_SCENE_LIVE_PRODUCERS", "1") &&
                                setting("NX_NATIVE_SCENE_NO_HANDLES", "1");
    return enabled;
}

inline bool account_only() {
    static const bool enabled = handle_free() && setting("NX_NATIVE_SCENE_ACCOUNT_ONLY", "1");
    return enabled;
}

inline std::atomic<bool> armed;
inline std::atomic<uint64_t> omitted, stray_appends, discarded_lists, skipped_submits, counters, invalid_counters;
inline std::atomic<uint64_t> logical_handles, submitted_handles, legacy_list_accesses;
inline std::atomic<uint64_t> retired_recording_ends, nonempty_handle_arguments;
inline std::atomic<uint64_t> legacy_record_entries;
inline std::atomic<uint64_t> report_serial{uint64_t{1} << 32};
inline std::atomic<uint64_t> latest_scene, latest_scene_sent, latest_title, latest_save_completion;

inline bool without_live_scene(uint64_t frame) {
    const auto scene = latest_scene.load(std::memory_order_relaxed);
    return scene && frame >= scene && frame - scene >= scene_status::missing_frame_limit;
}

inline void note_save_completion(uint64_t frame) {
    auto previous = latest_save_completion.load(std::memory_order_relaxed);
    while (previous < frame && !latest_save_completion.compare_exchange_weak(previous, frame, std::memory_order_relaxed)) {}
}

using Word = unsigned long long;

inline void audit_empty_handles(const nx::CPU& c, const char* operation) {
    const auto count = uint32_t(c.x[1]);
    for (uint32_t index = 0; index < count; ++index) {
        const auto handle = nx::ld<uint64_t>(c.x[2] + sizeof(uint64_t) * index);
        if (handle && nonempty_handle_arguments.fetch_add(1, std::memory_order_relaxed) == 0)
            nx::log("native-exclusive unexpected handle argument %s %llx at %llx",
                    operation, Word(handle), Word(c.x[30]));
    }
}

inline void unexpected_list_access() {
    if (legacy_list_accesses.fetch_add(1, std::memory_order_relaxed) == 0)
        nx::log("native-exclusive unexpected command-list access");
}

inline void note_sent(uint64_t source) {
    if (from_launch()) latest_scene_sent.store(source, std::memory_order_release);
    if (source == takeover_after() && source && !armed.exchange(true, std::memory_order_release))
        nx::log("native-exclusive handoff %llu", Word(source));
}

inline void note_scene(uint64_t source) {
    auto previous = latest_scene.load(std::memory_order_relaxed);
    while (previous < source && !latest_scene.compare_exchange_weak(previous, source, std::memory_order_relaxed)) {}
}

// The verified call site does not consume the callback's return registers.
// A trial may retire only the primary scene pass that supplied an exact live frame.
class GuestScenePassTrial {
public:
    GuestScenePassTrial(uint64_t source, bool matched, unsigned auxiliary = 0)
        : source_(source), auxiliary_(auxiliary) {
        static const auto primary_mode = read_mode("NX_NATIVE_SCENE_SKIP_GUEST_PASS");
        static const auto auxiliary_mode = read_mode("NX_NATIVE_SCENE_SKIP_AUXILIARY_PASSES");
        const auto mode = auxiliary ? auxiliary_mode : primary_mode;
        if (mode == Mode::disabled || !matched || !from_launch() ||
            nx::g_frame.load(std::memory_order_relaxed) != source ||
            latest_scene_sent.load(std::memory_order_acquire) != source) return;
        mode_ = mode;
        started_ = Clock::now();
    }

    ~GuestScenePassTrial() {
        if (mode_ == Mode::disabled) return;
        const auto elapsed = std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - started_).count();
        const auto outcome = skipped() ? "skipped" : "guest";
        if (auxiliary_)
            nx::log("native-exclusive auxiliary pass %llu %u %s %llu", Word(source_), auxiliary_, outcome, Word(elapsed));
        else
            nx::log("native-exclusive scene pass %llu %s %llu", Word(source_), outcome, Word(elapsed));
    }

    bool skipped() const { return mode_ == Mode::skip; }

private:
    using Clock = std::chrono::steady_clock;
    enum class Mode { disabled, control, skip };
    static Mode read_mode(const char* name) {
        return setting(name, "1") ? Mode::skip : setting(name, "0") ? Mode::control : Mode::disabled;
    }
    const uint64_t source_;
    const unsigned auxiliary_;
    Mode mode_{Mode::disabled};
    Clock::time_point started_{};
};

template<class Draw>
void guest_depth_traversal(uint64_t source, bool matched, Draw draw) {
    static const bool skip = setting("NX_NATIVE_SCENE_SKIP_DEPTH_TRAVERSAL", "1");
    static const bool measure = skip || setting("NX_NATIVE_SCENE_SKIP_DEPTH_TRAVERSAL", "0");
    if (!measure || !matched || !from_launch() ||
        nx::g_frame.load(std::memory_order_relaxed) != source) {
        draw();
        return;
    }
    if (!skip) draw();
    nx::log("native-exclusive depth traversal %llu %s", Word(source), skip ? "skipped" : "guest");
}

inline bool active() {
    const auto frame = takeover_after();
    if (!frame) return false;
    if (*frame != 0)
        return armed.load(std::memory_order_acquire) && nx::g_frame.load(std::memory_order_relaxed) > *frame;
    static const bool launch = [] {
        nx::log("native-exclusive launch %llu", Word(nx::g_frame.load(std::memory_order_relaxed)));
        return true;
    }();
    return launch;
}

inline void report_frame() {
    const auto frame = Word(nx::g_frame.load(std::memory_order_relaxed));
    if (from_launch()) {
        static auto status = []() -> std::optional<scene_status::Writer> {
            const auto* name = _wgetenv(L"NX_NATIVE_SCENE_CHANNEL");
            if (!name || !*name) return std::nullopt;
            try {
                return std::optional<scene_status::Writer>(std::in_place, name);
            } catch (const std::exception& error) {
                nx::log("native scene status unavailable: %s", error.what());
                return std::nullopt;
            }
        }();
        if (status) status->update(frame, latest_scene.load(std::memory_order_relaxed),
                                   latest_title.load(std::memory_order_relaxed),
                                   latest_save_completion.load(std::memory_order_relaxed));
    }
    nx::log("native-exclusive frame %llu %llu %llu %llu %llu %llu %llu",
        frame, Word(omitted.load()), Word(stray_appends.load()),
        Word(discarded_lists.load()), Word(skipped_submits.load()), Word(counters.load()), Word(invalid_counters.load()));
    if (from_launch() && frame % 60 == 0)
        nx::log("native-exclusive command state %llu %llu %llu %llu", frame,
                Word(logical_handles.load()), Word(submitted_handles.load()), Word(legacy_list_accesses.load()));
    if (handle_free() && frame % 60 == 0)
        nx::log("native-exclusive handle-free state %llu %llu %llu", frame,
                Word(retired_recording_ends.load()), Word(nonempty_handle_arguments.load()));
    if (account_only() && frame % 60 == 0)
        nx::log("native-exclusive accounting state %llu %llu", frame, Word(legacy_record_entries.load()));
}

}  // namespace native_scene::exclusive
