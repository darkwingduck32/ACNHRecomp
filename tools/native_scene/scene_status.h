#pragma once

#include "windows_channel.h"

#include <cstdint>
#include <optional>

namespace native_scene::scene_status {

enum class Phase : uint64_t { waiting, starting, gameplay, loading, title, saved };

struct Status {
    Phase phase{};
    uint64_t frame{};
};

inline constexpr uint64_t missing_frame_limit = 4;

inline Phase source_phase(uint64_t frame, uint64_t latest_scene, uint64_t latest_title, uint64_t latest_save) {
    if (latest_title && (frame < latest_title || frame - latest_title < missing_frame_limit)) return Phase::title;
    if (!latest_scene) return latest_title ? Phase::loading : Phase::starting;
    if (frame >= latest_scene && frame - latest_scene >= missing_frame_limit) {
        if (latest_save && (frame < latest_save || frame - latest_save < missing_frame_limit)) return Phase::saved;
        return Phase::loading;
    }
    return Phase::gameplay;
}

// An older viewer still sees the original startup code. Keep its two phase bits in place.
constexpr uint64_t title_bit = uint64_t{1} << 63;
constexpr uint64_t saved_bit = uint64_t{1} << 62;

class Writer {
public:
    explicit Writer(std::wstring_view name) : box_(CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr,
        PAGE_READWRITE, 0, sizeof(LONG64), (win32_channel::prefix(name) + L".status").c_str())) {
        if (!box_ || !box_.replace(0, LONG64(Phase::starting)))
            throw std::runtime_error("could not reserve native scene status channel");
    }
    ~Writer() { box_.write(0); }

    void update(uint64_t frame, uint64_t latest_scene, uint64_t latest_title = 0, uint64_t latest_save = 0) {
        const auto phase = source_phase(frame, latest_scene, latest_title, latest_save);
        if (phase == phase_) return;
        phase_ = phase;
        auto tag = uint64_t(phase);
        if (phase == Phase::title) tag = title_bit | uint64_t(Phase::starting);
        if (phase == Phase::saved) tag = saved_bit | uint64_t(Phase::loading);
        box_.write(LONG64((frame << 2) | tag));
    }

private:
    win32_channel::AtomicMailbox box_;
    Phase phase_{Phase::starting};
};

class Reader {
public:
    explicit Reader(std::wstring_view name) : name_(win32_channel::prefix(name) + L".status") {}

    Status sample() {
        if (!box_) {
            box_.emplace(OpenFileMappingW(FILE_MAP_WRITE, FALSE, name_.c_str()));
            if (!*box_) {
                box_.reset();
                return {};
            }
        }
        const auto value = uint64_t(box_->read());
        auto phase = Phase(value & 3u);
        if (value & title_bit) phase = Phase::title;
        if (value & saved_bit) phase = Phase::saved;
        return {phase, (value & ~(title_bit | saved_bit)) >> 2};
    }

private:
    std::wstring name_;
    std::optional<win32_channel::AtomicMailbox> box_;
};

}  // namespace native_scene::scene_status
