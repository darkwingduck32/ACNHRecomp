#pragma once

#include <nx/runtime.h>

#include <array>
#include <charconv>
#include <cstdlib>
#include <string_view>

#ifdef NX_TERMINAL_NATIVE_READY
#include "present_feed.h"
#endif

namespace terminal_witness {
using Word = unsigned long long;

inline bool in_window(uint64_t frame) {
    static const auto window = [] {
        std::array<uint64_t, 2> frames{};
        const auto read = [](const char* name, uint64_t& value) {
            const char* env = std::getenv(name);
            if (!env) return false;
            const std::string_view text(env);
            const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
            return result.ec == std::errc{} && result.ptr == text.data() + text.size();
        };
        if (!read("NX_TERMINAL_FIRST", frames[0]) || !read("NX_TERMINAL_LAST", frames[1]) ||
            frames[0] > frames[1] || frames[1] - frames[0] >= 16)
            return std::array<uint64_t, 2>{1, 0};
        return frames;
    }();
    return frame >= window[0] && frame <= window[1];
}

inline uint64_t frame() { return nx::g_frame.load(std::memory_order_relaxed); }

inline void readiness(const char* phase, uint64_t f) {
#ifdef NX_TERMINAL_NATIVE_READY
    const auto before = native_presentation::prepared_frame.load(std::memory_order_acquire);
    const auto source = native_presentation::prepared_source.load(std::memory_order_relaxed);
    const auto after = native_presentation::prepared_frame.load(std::memory_order_acquire);
    const bool exact = before == f && before == after && f > 1 && source == f - 1;
    nx::log("terminal-readiness %s %llu %llu %llu %llu %u", phase, Word(f), Word(before),
            Word(source), Word(after), unsigned(exact));
#endif
}

inline uint64_t site(uint64_t pc) {
    const auto* module = nx::module_at(pc);
    return module && module->base == nx::kModuleBase ? pc - module->base : 0;
}

inline void window(const char* kind, uint64_t lr, uint64_t window, int index, uint64_t texture) {
    const auto f = frame();
    if (in_window(f))
        nx::log("terminal-witness %s %llu %llx %llx %d %llx", kind, Word(f), Word(site(lr)),
                Word(window), index, Word(texture));
}

struct Recorder {
    uint64_t frame = UINT64_MAX;
    uint64_t command_buffer = 0;
};
inline thread_local Recorder recorder;

inline void counter(const nx::CPU& c) {
    const uint64_t f = frame();
    if (!in_window(f) || site(c.x[30]) != 0x37b8e3c || c.x[1] != 0x10) return;
    recorder = {f, c.x[0]};
    nx::log("terminal-witness counter %llu %llx %llx", Word(f), Word(c.x[0]), Word(c.x[2]));
}

inline void draw_record(const nx::CPU& c, nx::nvn::Cmd& command) {
    const uint64_t f = frame();
    if (recorder.frame != f || c.x[0] != recorder.command_buffer ||
        command.n != 4 || command.i[0] != 6 || command.i[1] || command.i[2] || command.i[3] != 1)
        return;
    const uint64_t origin = site(c.x[30]);
    if (!origin) return;
    command.a[6] = origin;
    command.a[7] = c.x[0];
    command.a[8] = f;
    if (origin == 0x384a400)
        readiness("record", f);
}

}  // namespace terminal_witness
