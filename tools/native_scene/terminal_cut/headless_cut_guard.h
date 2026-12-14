#pragma once

#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <string_view>

namespace terminal_headless_cut {

inline constexpr uint64_t first = 1380;
inline constexpr uint64_t last = 1382;
inline constexpr uint64_t recording_tag = 0x7465726d5f636f70ull;
inline constexpr std::string_view catalog =
    "1a1b0c484a958efdb287822653ecb1137a3e2210c86d941f8bb24ca528ef3844";

inline bool in_scope(uint64_t frame) { return frame >= first && frame <= last; }

inline bool setting(const char* name, std::string_view value) {
    const char* actual = std::getenv(name);
    return actual && value == actual;
}

inline bool active() { return setting("NX_TERMINAL_HEADLESS_CUT", "1"); }
inline bool forced() { return setting("NX_TERMINAL_HEADLESS_CUT", "force-stock"); }
inline bool recording_enabled() { return setting("NX_TERMINAL_RECORD_MARKER", "1"); }
inline bool retirement_enabled() { return setting("NX_TERMINAL_RETIRE_REPLAY", "1"); }

// An exact receipt for each predecessor in this single, fixed source-session window.
// The writer only calls this after the completed shared-memory publication succeeds.
inline std::atomic<uint32_t> sent_sources;
inline std::atomic<bool> live_snapshot_seen;

inline void note_sent(uint64_t source, std::string_view digest) {
    if (source >= first - 1 && source < last && digest == catalog)
        sent_sources.fetch_or(1u << (source - (first - 1)), std::memory_order_release);
}

inline bool source_sent(uint64_t source) {
    return source >= first - 1 && source < last &&
        (sent_sources.load(std::memory_order_acquire) & (1u << (source - (first - 1))));
}

inline void note_live_snapshot() { live_snapshot_seen.store(true, std::memory_order_release); }

}  // namespace terminal_headless_cut
