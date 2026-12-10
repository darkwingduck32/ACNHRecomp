#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <mutex>
#include <optional>

namespace native_feedback::frame_clock {

enum class ClockSource : std::uint8_t { runtime_monotonic, device, other };

struct ClockEpoch {
    ClockSource source;
    std::uint64_t token;
    bool operator==(const ClockEpoch&) const = default;
};

struct TimePoint {
    ClockEpoch epoch;
    std::uint64_t ns;
};

struct Generation {
    std::uint64_t frame;
    std::uint64_t incarnation;
    bool operator==(const Generation&) const = default;
};

// The accepted scene generation, its coordinator execution, and the next guest reader.
struct FrameKey {
    std::uint64_t session;
    Generation scene;
    Generation execution;
    Generation reader;
    bool operator==(const FrameKey&) const = default;
};

struct CounterPair {
    std::uint64_t owner;
    std::uint64_t allocation;
    std::uint64_t incarnation;
    std::uint64_t begin_address;
    std::uint64_t end_address;
    bool operator==(const CounterPair&) const = default;
};

struct Owners {
    CounterPair outer;
    CounterPair scene;
    bool operator==(const Owners&) const = default;
};

enum class Stage : std::uint8_t { outer_begin, scene_begin, scene_end, outer_end };

struct Availability {
    FrameKey key;
    TimePoint ready;
};

inline constexpr bool valid_clock(ClockEpoch epoch) {
    return epoch.source == ClockSource::runtime_monotonic && epoch.token != 0;
}

inline constexpr bool valid_time(TimePoint time, ClockEpoch epoch) {
    return valid_clock(epoch) && time.epoch == epoch && time.ns &&
           time.ns <= std::uint64_t(std::numeric_limits<std::int64_t>::max());
}

inline constexpr bool valid_frame(const FrameKey& key) {
    return key.session && key.scene.frame && key.scene.incarnation && key.execution.incarnation &&
           key.reader.incarnation && key.execution.frame > key.scene.frame &&
           key.execution.frame - key.scene.frame == 1 && key.reader.frame > key.execution.frame &&
           key.reader.frame - key.execution.frame == 1;
}

inline constexpr bool valid_pair(const CounterPair& pair) {
    return pair.owner && pair.allocation && pair.incarnation && pair.begin_address &&
           pair.begin_address % alignof(std::uint64_t) == 0 &&
           pair.begin_address <= std::numeric_limits<std::uint64_t>::max() - 32 &&
           pair.end_address == pair.begin_address + 16;
}

inline constexpr bool valid_owners(const Owners& owners) {
    return valid_pair(owners.outer) && valid_pair(owners.scene) &&
           (owners.outer.begin_address + 32 <= owners.scene.begin_address ||
            owners.scene.begin_address + 32 <= owners.outer.begin_address);
}

// Positive TimeSpan values are converted by the pinned SDK to 19.2 MHz ticks, rounded up.
inline constexpr std::uint64_t convert_to_tick(std::uint64_t nanoseconds) {
    constexpr std::uint64_t numerator = 12;
    constexpr std::uint64_t denominator = 625;
    return (nanoseconds / denominator) * numerator +
           ((nanoseconds % denominator) * numerator + denominator - 1) / denominator;
}

class FrameClock;

// The accepted execution coordinator owns this builder; workers may offer a separate availability event.
class StageStamps {
public:
    StageStamps(const FrameKey& key, const Owners& owners, ClockEpoch clock)
        : key_(key), owners_(owners), clock_(clock), valid_(valid_frame(key) && valid_owners(owners) && valid_clock(clock)) {}

    bool stamp(const FrameKey& key, Stage stage, TimePoint time) {
        if (!valid_ || key != key_ || next_ == stamps_.size() || std::size_t(stage) != next_ ||
            !valid_time(time, clock_) || (next_ && time.ns < stamps_[next_ - 1])) {
            valid_ = false;
            return false;
        }
        stamps_[next_++] = time.ns;
        return true;
    }

private:
    friend class FrameClock;
    FrameKey key_;
    Owners owners_;
    ClockEpoch clock_;
    std::array<std::uint64_t, 4> stamps_{};
    std::size_t next_ = 0;
    bool valid_;
};

// A value copy selected before the first counter read. It holds both complete pairs.
class ReaderSnapshot {
public:
    const FrameKey& key() const { return key_; }
    const Owners& owners() const { return owners_; }

    std::optional<std::uint64_t> timestamp(std::uint64_t caller) const {
        switch (caller) {
            case 0x3b0efcc: return stamps_[std::size_t(Stage::outer_begin)];
            case 0x389c700: return stamps_[std::size_t(Stage::scene_begin)];
            case 0x389c664: return stamps_[std::size_t(Stage::scene_end)];
            case 0x3b0efe8: return stamps_[std::size_t(Stage::outer_end)];
            default: return std::nullopt;
        }
    }

private:
    friend class FrameClock;
    ReaderSnapshot(const FrameKey& key, const Owners& owners, const std::array<std::uint64_t, 4>& stamps)
        : key_(key), owners_(owners), stamps_(stamps) {}

    FrameKey key_;
    Owners owners_;
    std::array<std::uint64_t, 4> stamps_;
};

class FrameClock {
public:
    static constexpr std::size_t capacity = 4;

    FrameClock(std::uint64_t session, ClockEpoch clock) : session_(session), clock_(clock) {}

    bool reset(std::uint64_t next_session, ClockEpoch clock) {
        std::lock_guard lock(mutex_);
        if (next_session <= session_ || !valid_clock(clock)) return false;
        session_ = next_session;
        clock_ = clock;
        reader_watermark_ = 0;
        slots_ = {};
        return true;
    }

    bool publish(const StageStamps& source, const Availability& availability, TimePoint published) {
        std::lock_guard lock(mutex_);
        const auto& key = source.key_;
        if (!source.valid_ || source.next_ != source.stamps_.size() || key.session != session_ ||
            source.clock_ != clock_ || key != availability.key || !valid_time(availability.ready, clock_) ||
            !valid_time(published, clock_) || published.ns < availability.ready.ns ||
            published.ns < source.stamps_.back() || key.reader.frame <= reader_watermark_)
            return false;

        auto& slot = slots_[key.execution.frame % capacity];
        if (slot && slot->snapshot.key().reader.frame > reader_watermark_) return false;
        slot = Publication{ReaderSnapshot(key, source.owners_, source.stamps_), published.ns};
        return true;
    }

    // Call once at the reader's synchronization gate. An empty result latches legacy timing for the entire frame.
    std::optional<ReaderSnapshot> acquire_once(const FrameKey& key, const Owners& owners, TimePoint at) {
        std::lock_guard lock(mutex_);
        if (key.session != session_ || !key.reader.frame || key.reader.frame <= reader_watermark_) return std::nullopt;
        reader_watermark_ = key.reader.frame;
        const auto& slot = slots_[key.execution.frame % capacity];
        if (!valid_frame(key) || !slot || slot->snapshot.key() != key || slot->snapshot.owners() != owners ||
            !valid_time(at, clock_) || at.ns < slot->published_ns)
            return std::nullopt;
        return slot->snapshot;
    }

private:
    struct Publication {
        ReaderSnapshot snapshot;
        std::uint64_t published_ns;
    };

    std::mutex mutex_;
    std::uint64_t session_;
    ClockEpoch clock_;
    std::uint64_t reader_watermark_ = 0;
    std::array<std::optional<Publication>, capacity> slots_{};
};

}  // namespace native_feedback::frame_clock
