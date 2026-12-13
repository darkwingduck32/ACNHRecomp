#pragma once

#include "windows_channel.h"
#include "frame_stream.h"

#include <array>
#include <cstring>
#include <sstream>
#include <string>
#include <utility>

namespace native_scene {
namespace scene_channel {

using win32_channel::Handle;
using win32_channel::prefix;

constexpr uint32_t legacy_signature = 0x3143534e;  // NSC1
constexpr uint32_t signature = 0x3243534e;  // NSC2
constexpr size_t capacity = 8u * 1024 * 1024;
constexpr unsigned slot_count = 3;
static_assert(capacity > 512 + NATIVE_SCENE_LIVE_MAX_INSTANCES *
    (sizeof(NativeSceneLiveInstance) + sizeof(uint32_t) + sizeof(float)) +
    frame_stream::max_bones * sizeof(NativeSceneLiveBone) + frame_stream::max_overlays * sizeof(NativeSceneLiveSprite) +
    sizeof(uint32_t) + max_surface_emission_motion * sizeof(SurfaceEmissionMotion) +
    sizeof(uint32_t) + max_particle_material_motion * sizeof(ParticleMaterialMotion) +
    sizeof(HouseEntranceEnvironment) + sizeof(ParkSkyAtmosphere) + sizeof(ParkCloudState) + sizeof(SceneTone) +
    sizeof(VrMoonState) + sizeof(ParkProbeSkyState));

struct LegacyFrame {
    uint32_t signature;
    volatile LONG bytes;
    uint64_t id;
    uint32_t closed;
    DWORD publisher_pid;
    char payload[capacity];
};

struct FrameSlot {
    uint64_t generation;
    uint64_t id;
    volatile LONG bytes;
    char payload[capacity];
};

struct SharedFrames {
    uint32_t signature;
    DWORD publisher_pid;
    alignas(8) volatile LONG64 publication;
    std::array<FrameSlot, slot_count> slots;
};

// A publication commits the latest and preceding slots together. Zero denotes
// an absent slot. The generation distinguishes reuse of the same pair of slots.
constexpr uint64_t closed_flag = 16;
constexpr uint64_t generation_step = 32;
constexpr unsigned latest_slot(uint64_t publication) { return publication & 3; }
constexpr unsigned previous_slot(uint64_t publication) { return (publication >> 2) & 3; }
constexpr uint64_t generation(uint64_t publication) { return publication & ~(generation_step - 1); }

inline uint64_t published(SharedFrames& frames) {
    return static_cast<uint64_t>(InterlockedCompareExchange64(&frames.publication, 0, 0));
}

inline std::wstring slot_key(std::wstring_view prefix, unsigned slot) {
    return std::wstring(prefix) + L".slot" + std::to_wstring(slot);
}

class View {
public:
    explicit View(void* address = nullptr) : address_(address) {}
    ~View() { if (address_) UnmapViewOfFile(address_); }
    View(const View&) = delete;
    View& operator=(const View&) = delete;
    void swap(View& other) noexcept { std::swap(address_, other.address_); }
    void* get() const noexcept { return address_; }
    template<class T> T& as() const noexcept { return *static_cast<T*>(address_); }

private:
    void* address_;
};

class Lock {
public:
    Lock(HANDLE mutex, DWORD timeout) : mutex_(mutex) {
        const DWORD result = WaitForSingleObject(mutex, timeout);
        acquired_ = result == WAIT_OBJECT_0 || result == WAIT_ABANDONED;
        if (!acquired_ && result != WAIT_TIMEOUT)
            throw std::runtime_error("could not synchronize typed scene channel");
    }
    ~Lock() { if (acquired_) ReleaseMutex(mutex_); }
    Lock(const Lock&) = delete;
    Lock& operator=(const Lock&) = delete;
    explicit operator bool() const noexcept { return acquired_; }

private:
    HANDLE mutex_;
    bool acquired_{};
};

}  // namespace scene_channel

// The writer retains one consecutive predecessor. A reader copying any one
// slot leaves enough room to commit the next frame without waiting.
class SceneChannelWriter {
public:
    explicit SceneChannelWriter(std::wstring_view name) {
        using namespace scene_channel;
        const auto key = prefix(name);
        Handle mutex(CreateMutexW(nullptr, FALSE, (key + L".lock").c_str()));
        if (!mutex.get() || GetLastError() == ERROR_ALREADY_EXISTS)
            throw std::runtime_error("could not reserve typed scene channel");
        const Lock lock(mutex.get(), 50);
        if (!lock) throw std::runtime_error("could not initialize typed scene channel lock");
        Handle changed(CreateEventW(nullptr, FALSE, FALSE, (key + L".changed").c_str()));
        if (!changed.get() || GetLastError() == ERROR_ALREADY_EXISTS)
            throw std::runtime_error("could not create typed scene channel notification");
        for (unsigned slot = 1; slot <= slot_count; ++slot) {
            Handle handle(CreateMutexW(nullptr, FALSE, slot_key(key, slot).c_str()));
            if (!handle.get() || GetLastError() == ERROR_ALREADY_EXISTS)
                throw std::runtime_error("could not create typed scene channel slot");
            slots_[slot - 1].swap(handle);
        }
        Handle map(CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
                                      sizeof(SharedFrames), (key + L".map").c_str()));
        if (!map.get() || GetLastError() == ERROR_ALREADY_EXISTS)
            throw std::runtime_error("could not create typed scene channel mapping");
        View view(MapViewOfFile(map.get(), FILE_MAP_WRITE, 0, 0, sizeof(SharedFrames)));
        if (!view.get()) throw std::runtime_error("could not view typed scene channel mapping");
        view.as<SharedFrames>().signature = signature;
        view.as<SharedFrames>().publisher_pid = GetCurrentProcessId();
        mutex_.swap(mutex);
        changed_.swap(changed);
        map_.swap(map);
        view_.swap(view);
    }

    bool publish(const TypedSceneFrame& frame, std::string_view digest) {
        using namespace scene_channel;
        if (closed_ || frame.id <= submitted_)
            throw std::invalid_argument("typed scene channel frame IDs must increase while open");
        scratch_.clear();
        std::ostringstream buffer(std::move(scratch_), std::ios::out | std::ios::binary);
        FrameStreamWriter encoded(buffer, {frame.width, frame.height, frame.id, 1}, digest);
        encoded.append(frame);
        encoded.finish();
        scratch_ = std::move(buffer).str();
        if (scratch_.size() > capacity) throw std::length_error("typed scene frame exceeds channel capacity");
        submitted_ = frame.id;
        auto& shared = view_.as<SharedFrames>();
        const auto preceding = latest_slot(publication_);
        const auto previous = previous_slot(publication_);
        const auto serial = generation(publication_) + generation_step;
        const auto commit = [&](unsigned index) {
            const Lock lock(slots_[index - 1].get(), 0);
            if (!lock) return false;
            auto& slot = shared.slots[index - 1];
            // Keep an abandoned write from exposing a partly copied frame.
            InterlockedExchange(&slot.bytes, 0);
            std::memcpy(slot.payload, scratch_.data(), scratch_.size());
            slot.id = frame.id;
            slot.generation = serial;
            InterlockedExchange(&slot.bytes, static_cast<LONG>(scratch_.size()));
            const auto keep_previous = last_published_ == frame.id - 1 ? preceding : 0;
            publication_ = serial | index | (keep_previous << 2);
            InterlockedExchange64(&shared.publication, static_cast<LONG64>(publication_));
            last_published_ = frame.id;
            return true;
        };
        // Prefer to leave both advertised frames intact until commit.
        for (unsigned index = 1; index <= slot_count; ++index) {
            if (index != preceding && index != previous && commit(index)) {
                SetEvent(changed_.get());
                return true;
            }
        }
        if (previous && commit(previous)) {
            SetEvent(changed_.get());
            return true;
        }
        return false;
    }

    void finish() {
        InterlockedOr64(&view_.as<scene_channel::SharedFrames>().publication, scene_channel::closed_flag);
        closed_ = true;
        SetEvent(changed_.get());
    }

private:
    scene_channel::Handle mutex_, map_, changed_;
    std::array<scene_channel::Handle, scene_channel::slot_count> slots_;
    scene_channel::View view_;
    std::string scratch_;
    uint64_t submitted_{}, last_published_{}, publication_{};
    bool closed_{};
};

struct SceneChannelRead {
    bool frame{};
    bool closed{};
    bool recovered{};
};

class SceneChannelReader {
public:
    SceneChannelReader(std::wstring_view name, std::string_view digest)
        : prefix_(scene_channel::prefix(name)), digest_(digest) {
        if (!frame_stream::valid_digest(digest_)) throw std::invalid_argument("invalid scene channel catalog digest");
    }

    HANDLE notification() const noexcept { return changed_.get(); }
    unsigned transport_version() const noexcept { return view_.get() ? (legacy_ ? 1 : 2) : 0; }
    bool completed() { return poll(nullptr).closed; }
    SceneChannelRead next(TypedSceneFrame& frame) { return poll(&frame); }

private:
    SceneChannelRead poll(TypedSceneFrame* frame) {
        if (!view_.get() && !connect()) return {};
        const auto pending = legacy_ ? read_legacy(frame != nullptr) : read_slots(frame != nullptr);
        SceneChannelRead result{.closed = pending.closed, .recovered = pending.recovered};
        if (!pending.id) return result;
        std::istringstream source(std::move(scratch_), std::ios::in | std::ios::binary);
        FrameStreamReader encoded(source, digest_);
        if (encoded.info().count != 1 || encoded.info().first != pending.id)
            throw std::invalid_argument("typed scene channel payload ID differs from its frame slot");
        result.frame = encoded.next(*frame);
        scratch_ = std::move(source).str();
        delivered_ = pending.id;
        return result;
    }

    struct Pending {
        uint64_t id{};
        bool closed{}, recovered{};
    };

    bool publisher_exited() const {
        return publisher_gone_ || (publisher_.get() && WaitForSingleObject(publisher_.get(), 0) == WAIT_OBJECT_0);
    }

    Pending read_legacy(bool want_frame) {
        using namespace scene_channel;
        const Lock lock(mutex_.get(), 0);
        if (!lock) return {};
        const auto& shared = view_.as<LegacyFrame>();
        const LONG bytes = shared.bytes;
        if (bytes < 0 || static_cast<size_t>(bytes) > capacity || shared.closed > 1)
            throw std::invalid_argument("invalid typed scene channel header");
        Pending pending{.closed = shared.closed || publisher_exited()};
        if (want_frame && bytes && shared.id > delivered_) {
            pending.id = shared.id;
            scratch_.assign(shared.payload, bytes);
        }
        return pending;
    }

    Pending read_slots(bool want_frame) {
        using namespace scene_channel;
        auto& shared = view_.as<SharedFrames>();
        const bool exited = publisher_exited();
        for (unsigned attempt = 0; attempt < 2; ++attempt) {
            const auto snapshot = published(shared);
            const bool closed = exited || (snapshot & closed_flag);
            const auto latest = latest_slot(snapshot);
            const auto previous = previous_slot(snapshot);
            if (!want_frame || !latest) return {.closed = closed};
            if (latest == previous) throw std::invalid_argument("invalid typed scene channel slots");

            if (!closed && delivered_ && previous) {
                const Lock lock(slots_[previous - 1].get(), 0);
                if (lock && published(shared) == snapshot) {
                    const auto& frame = shared.slots[previous - 1];
                    const LONG bytes = frame.bytes;
                    // A producer abandoned during overwrite may leave an empty predecessor.
                    if (bytes > 0 && frame.generation == generation(snapshot) - generation_step &&
                        frame.id > delivered_ && frame.id - delivered_ == 1) {
                        if (static_cast<size_t>(bytes) > capacity)
                            throw std::invalid_argument("invalid typed scene channel frame size");
                        scratch_.assign(frame.payload, bytes);
                        return {.id = frame.id, .recovered = true};
                    }
                }
            }

            const Lock lock(slots_[latest - 1].get(), 0);
            if (!lock || published(shared) != snapshot) continue;
            const auto& frame = shared.slots[latest - 1];
            const LONG bytes = frame.bytes;
            if (bytes <= 0 || static_cast<size_t>(bytes) > capacity || !frame.id ||
                frame.generation != generation(snapshot))
                throw std::invalid_argument("invalid typed scene channel frame slot");
            if (frame.id <= delivered_) return {.closed = closed};
            scratch_.assign(frame.payload, bytes);
            return {.id = frame.id, .closed = closed};
        }
        return {};
    }

    bool connect() {
        using namespace scene_channel;
        Handle map(OpenFileMappingW(FILE_MAP_READ, FALSE, (prefix_ + L".map").c_str()));
        if (!map.get() && GetLastError() == ERROR_FILE_NOT_FOUND) return false;
        if (!map.get()) throw std::runtime_error("could not open typed scene channel mapping");
        Handle mutex(OpenMutexW(SYNCHRONIZE | MUTEX_MODIFY_STATE, FALSE, (prefix_ + L".lock").c_str()));
        if (!mutex.get()) throw std::runtime_error("could not open typed scene channel lock");
        const Lock lock(mutex.get(), 0);
        if (!lock) return false;
        Handle changed(OpenEventW(SYNCHRONIZE, FALSE, (prefix_ + L".changed").c_str()));
        if (!changed.get()) throw std::runtime_error("could not open typed scene channel notification");
        const View version(MapViewOfFile(map.get(), FILE_MAP_READ, 0, 0, sizeof(uint32_t)));
        if (!version.get()) throw std::runtime_error("could not view typed scene channel header");
        const auto format = version.as<uint32_t>();
        if (format != legacy_signature && format != signature)
            throw std::invalid_argument("unknown typed scene channel version");
        legacy_ = format == legacy_signature;
        if (!legacy_) {
            // Interlocked loads of the publication word require a writable view.
            Handle writable(OpenFileMappingW(FILE_MAP_WRITE, FALSE, (prefix_ + L".map").c_str()));
            if (!writable.get()) throw std::runtime_error("could not open typed scene channel publication");
            writable.swap(map);
            for (unsigned index = 1; index <= slot_count; ++index) {
                Handle slot(OpenMutexW(SYNCHRONIZE | MUTEX_MODIFY_STATE, FALSE, slot_key(prefix_, index).c_str()));
                if (!slot.get()) throw std::runtime_error("could not open typed scene channel slot");
                slots_[index - 1].swap(slot);
            }
        }
        View view(MapViewOfFile(map.get(), legacy_ ? FILE_MAP_READ : FILE_MAP_WRITE, 0, 0,
                                legacy_ ? sizeof(LegacyFrame) : sizeof(SharedFrames)));
        if (!view.get()) throw std::runtime_error("could not view typed scene channel mapping");
        const DWORD pid = legacy_ ? view.as<LegacyFrame>().publisher_pid : view.as<SharedFrames>().publisher_pid;
        if (!pid) throw std::invalid_argument("invalid typed scene channel publisher");
        Handle publisher(OpenProcess(SYNCHRONIZE, FALSE, pid));
        publisher_gone_ = !publisher.get() && GetLastError() == ERROR_INVALID_PARAMETER;
        publisher_.swap(publisher);
        mutex_.swap(mutex);
        changed_.swap(changed);
        map_.swap(map);
        view_.swap(view);
        return true;
    }

    const std::wstring prefix_;
    const std::string digest_;
    scene_channel::Handle mutex_, map_, publisher_, changed_;
    std::array<scene_channel::Handle, scene_channel::slot_count> slots_;
    scene_channel::View view_;
    std::string scratch_;
    uint64_t delivered_{};
    bool legacy_{}, publisher_gone_{};
};

}  // namespace native_scene
