#pragma once

#include "live_assets_channel.h"
#include "minimap_infrastructure.h"

#include <optional>

namespace native_scene::island_layout {

inline constexpr size_t tile_words = 112 * 96 * 7;
inline constexpr size_t acre_words = 9 * 8;
inline constexpr uint32_t shoreline_tag = 0xc0000000u;
inline constexpr uint32_t minimap_icon_tag = 0xc0000000u;
inline constexpr uint32_t revision_mask = 0x3fffffffu;

struct Layout {
    std::array<uint16_t, tile_words> tiles;
    std::array<uint16_t, acre_words> acres;
    minimap::Infrastructure infrastructure{};
    bool operator==(const Layout&) const = default;
};

struct Update {
    uint32_t revision;
    Layout layout;
};

// The producer republishes when the evaluated island data changes. Frame
// sprites reference a revision so the viewer can reject a stale atlas.
class Mailbox {
public:
    Mailbox(std::wstring_view channel, bool source)
        : name_(win32_channel::prefix(channel) + L".layout-v2"), source_(source) {
        if (source_) {
            win32_channel::Handle mutex(CreateMutexW(nullptr, FALSE, (name_ + L".lock").c_str()));
            if (!mutex.get() || GetLastError() == ERROR_ALREADY_EXISTS)
                throw std::runtime_error("could not reserve the island layout channel");
            win32_channel::Handle mapping(CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE,
                                                            0, sizeof(Update), name_.c_str()));
            if (!mapping.get() || GetLastError() == ERROR_ALREADY_EXISTS)
                throw std::runtime_error("could not publish the island layout channel");
            connect(mapping.get(), FILE_MAP_WRITE);
            mutex_.swap(mutex);
            mapping_.swap(mapping);
        }
    }
    ~Mailbox() { if (data_) UnmapViewOfFile(data_); }
    Mailbox(const Mailbox&) = delete;
    Mailbox& operator=(const Mailbox&) = delete;

    uint32_t publish(const Layout& layout) {
        if (!source_) throw std::logic_error("island layout reader cannot publish");
        const Guard guard(mutex_.get());
        if (!guard) return 0;
        if (data_->revision && data_->layout == layout) return data_->revision;
        if (revision_ >= revision_mask)
            throw std::length_error("island layout channel revision limit");
        data_->revision = 0;
        data_->layout = layout;
        data_->revision = ++revision_;
        return revision_;
    }

    std::optional<Update> updated(uint32_t previous) {
        if (!data_) {
            win32_channel::Handle mapping(OpenFileMappingW(FILE_MAP_READ, FALSE, name_.c_str()));
            if (!mapping.get() && GetLastError() == ERROR_FILE_NOT_FOUND) return {};
            if (!mapping.get()) throw std::runtime_error("could not read the island layout channel");
            win32_channel::Handle mutex(OpenMutexW(SYNCHRONIZE | MUTEX_MODIFY_STATE,
                                                 FALSE, (name_ + L".lock").c_str()));
            if (!mutex.get()) throw std::runtime_error("could not read the island layout lock");
            connect(mapping.get(), FILE_MAP_READ);
            mutex_.swap(mutex);
            mapping_.swap(mapping);
        }
        const Guard guard(mutex_.get());
        if (!guard || data_->revision <= previous || data_->revision > revision_mask) return {};
        return *data_;
    }

private:
    class Guard {
    public:
        explicit Guard(HANDLE mutex) : mutex_(mutex) {
            const auto result = WaitForSingleObject(mutex, 0);
            acquired_ = result == WAIT_OBJECT_0 || result == WAIT_ABANDONED;
            publishable_ = result == WAIT_OBJECT_0;
            if (!acquired_ && result != WAIT_TIMEOUT)
                throw std::runtime_error("could not synchronize the island layout channel");
        }
        ~Guard() { if (acquired_) ReleaseMutex(mutex_); }
        explicit operator bool() const noexcept { return publishable_; }

    private:
        HANDLE mutex_;
        bool acquired_{}, publishable_{};
    };

    void connect(HANDLE mapping, DWORD access) {
        data_ = static_cast<Update*>(MapViewOfFile(mapping, access, 0, 0, sizeof(Update)));
        if (!data_) throw std::runtime_error("could not map the island layout channel");
    }

    std::wstring name_;
    bool source_;
    win32_channel::Handle mutex_, mapping_;
    Update* data_{};
    uint32_t revision_{};
};

}  // namespace native_scene::island_layout
