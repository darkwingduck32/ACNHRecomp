#pragma once

#include "windows_channel.h"
#include "frame_stream.h"

#include <cstring>
#include <sstream>
#include <string>
#include <utility>

namespace native_scene {
namespace scene_channel {

using win32_channel::Handle;
using win32_channel::prefix;

constexpr uint32_t signature = 0x3143534e;  // NSC1
constexpr size_t capacity = 8u * 1024 * 1024;
static_assert(capacity > 512 + NATIVE_SCENE_LIVE_MAX_INSTANCES *
    (sizeof(NativeSceneLiveInstance) + sizeof(uint32_t) + sizeof(float)) +
    frame_stream::max_bones * sizeof(NativeSceneLiveBone) + frame_stream::max_overlays * sizeof(NativeSceneLiveSprite));

struct SharedFrame {
    uint32_t signature;
    volatile LONG bytes;
    uint64_t id;
    uint32_t closed;
    DWORD publisher_pid;
    char payload[capacity];
};

class View {
public:
    explicit View(void* address = nullptr) : address_(static_cast<SharedFrame*>(address)) {}
    ~View() { if (address_) UnmapViewOfFile(address_); }
    View(const View&) = delete;
    View& operator=(const View&) = delete;
    void swap(View& other) noexcept { std::swap(address_, other.address_); }
    SharedFrame* get() const noexcept { return address_; }

private:
    SharedFrame* address_;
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

// A latest-frame mailbox. The game worker may skip a send while the reader
// copies a frame. Neither Vulkan work nor scene decoding holds the shared lock.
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
        Handle map(CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
                                      sizeof(SharedFrame), (key + L".map").c_str()));
        if (!map.get() || GetLastError() == ERROR_ALREADY_EXISTS)
            throw std::runtime_error("could not create typed scene channel mapping");
        View view(MapViewOfFile(map.get(), FILE_MAP_WRITE, 0, 0, sizeof(SharedFrame)));
        if (!view.get()) throw std::runtime_error("could not view typed scene channel mapping");
        view.get()->signature = signature;
        view.get()->publisher_pid = GetCurrentProcessId();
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
        {
            const Lock lock(mutex_.get(), 0);
            if (!lock) return false;
            auto& shared = *view_.get();
            // An abandoned mutex must expose either a complete payload or an empty slot.
            InterlockedExchange(&shared.bytes, 0);
            std::memcpy(shared.payload, scratch_.data(), scratch_.size());
            shared.id = frame.id;
            InterlockedExchange(&shared.bytes, static_cast<LONG>(scratch_.size()));
        }
        SetEvent(changed_.get());
        return true;
    }

    void finish() {
        {
            const scene_channel::Lock lock(mutex_.get(), 50);
            if (!lock) throw std::runtime_error("typed scene channel close timed out");
            view_.get()->closed = 1;
            closed_ = true;
        }
        SetEvent(changed_.get());
    }

private:
    scene_channel::Handle mutex_, map_, changed_;
    scene_channel::View view_;
    std::string scratch_;
    uint64_t submitted_{};
    bool closed_{};
};

struct SceneChannelRead {
    bool frame{};
    bool closed{};
};

class SceneChannelReader {
public:
    SceneChannelReader(std::wstring_view name, std::string_view digest)
        : prefix_(scene_channel::prefix(name)), digest_(digest) {
        if (!frame_stream::valid_digest(digest_)) throw std::invalid_argument("invalid scene channel catalog digest");
    }

    HANDLE notification() const noexcept { return changed_.get(); }
    bool completed() { return poll(nullptr).closed; }
    SceneChannelRead next(TypedSceneFrame& frame) { return poll(&frame); }

private:
    SceneChannelRead poll(TypedSceneFrame* frame) {
        using namespace scene_channel;
        if (!view_.get() && !connect()) return {};
        SceneChannelRead result;
        uint64_t source_id;
        {
            const Lock lock(mutex_.get(), 0);
            if (!lock) return {};
            const auto& shared = *view_.get();
            const LONG bytes = shared.bytes;
            if (shared.signature != signature || bytes < 0 || static_cast<size_t>(bytes) > capacity ||
                shared.closed > 1 || !shared.publisher_pid)
                throw std::invalid_argument("invalid typed scene channel header");
            if (!publisher_observed_) {
                Handle publisher(OpenProcess(SYNCHRONIZE, FALSE, shared.publisher_pid));
                publisher_gone_ = !publisher.get() && GetLastError() == ERROR_INVALID_PARAMETER;
                publisher_.swap(publisher);
                publisher_observed_ = true;
            }
            result.closed = shared.closed || publisher_gone_ ||
                            (publisher_.get() && WaitForSingleObject(publisher_.get(), 0) == WAIT_OBJECT_0);
            if (!frame || !bytes || shared.id <= delivered_) return result;
            source_id = shared.id;
            scratch_.assign(shared.payload, bytes);
        }
        std::istringstream source(std::move(scratch_), std::ios::in | std::ios::binary);
        FrameStreamReader encoded(source, digest_);
        if (encoded.info().count != 1 || encoded.info().first != source_id)
            throw std::invalid_argument("typed scene channel payload ID differs from its frame slot");
        result.frame = encoded.next(*frame);
        scratch_ = std::move(source).str();
        delivered_ = source_id;
        return result;
    }

    bool connect() {
        using namespace scene_channel;
        Handle map(OpenFileMappingW(FILE_MAP_READ, FALSE, (prefix_ + L".map").c_str()));
        if (!map.get() && GetLastError() == ERROR_FILE_NOT_FOUND) return false;
        if (!map.get()) throw std::runtime_error("could not open typed scene channel mapping");
        Handle mutex(OpenMutexW(SYNCHRONIZE | MUTEX_MODIFY_STATE, FALSE, (prefix_ + L".lock").c_str()));
        if (!mutex.get()) throw std::runtime_error("could not open typed scene channel lock");
        Handle changed(OpenEventW(SYNCHRONIZE, FALSE, (prefix_ + L".changed").c_str()));
        View view(MapViewOfFile(map.get(), FILE_MAP_READ, 0, 0, sizeof(SharedFrame)));
        if (!view.get()) throw std::runtime_error("could not view typed scene channel mapping");
        mutex_.swap(mutex);
        changed_.swap(changed);
        map_.swap(map);
        view_.swap(view);
        return true;
    }

    const std::wstring prefix_;
    const std::string digest_;
    scene_channel::Handle mutex_, map_, publisher_, changed_;
    scene_channel::View view_;
    std::string scratch_;
    uint64_t delivered_{};
    bool publisher_observed_{}, publisher_gone_{};
};

}  // namespace native_scene
