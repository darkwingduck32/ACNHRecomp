#pragma once

#include "headless_cut_guard.h"
#include <mutex>

namespace nx::nvn::terminal_headless_cut {

using namespace ::terminal_headless_cut;
using terminal_witness::Word;

inline constexpr uint64_t slice_size = 0x870000;

struct RingTexture {
    uint64_t guest = 0;
    uint64_t gpu = 0;
    const Texture* object = nullptr;
    bool operator==(const RingTexture&) const = default;
};

struct Acquisition {
    uint64_t frame = 0;
    uint64_t guest = 0;
    const Window* window = nullptr;
    const MemoryPool* pool = nullptr;
    std::array<RingTexture, 3> textures{};
    int slot = -1;
};

inline std::mutex admission_lock;
inline Acquisition acquired;
inline uint64_t skipped_frame;

inline bool describe_ring(Acquisition& record, const Window& window) {
    if (window.active != 3 || window.textures.size() != 3 ||
        window.crop[0] || window.crop[1] || window.crop[2] != 1280 || window.crop[3] != 720 ||
        window.interval != 2)
        return false;
    for (size_t slot = 0; slot < record.textures.size(); ++slot) {
        const auto guest = window.textures[slot];
        const auto* texture = get<Texture>(guest);
        if (!texture || !texture->window || texture->format != 0x25 ||
            texture->width != 1600 || texture->height != 900 || texture->storage_size != slice_size)
            return false;
        uint64_t offset = 0;
        const auto* pool = pool_at_gpu(texture->gpu, &offset);
        if (!pool || !pool->memory || offset != slot * slice_size || pool->size < offset + slice_size ||
            (slot && record.pool != pool))
            return false;
        record.pool = pool;
        record.textures[slot] = {guest, texture->gpu, texture};
    }
    return true;
}

inline void note_acquire(const CPU& cpu, const Window* window, int slot) {
    const auto frame = terminal_witness::frame();
    if ((!active() && !forced()) || !in_scope(frame)) return;
    std::lock_guard lock(admission_lock);
    if (acquired.frame == frame) {
        acquired.window = nullptr;
        return;
    }
    acquired = {frame, cpu.x[0], window, nullptr, {}, slot};
    if (!window || terminal_witness::site(cpu.x[30]) != 0x37b92cc || slot < 0 || slot >= 3 ||
        !describe_ring(acquired, *window))
        acquired.window = nullptr;
}

inline bool matches_acquire(uint64_t frame, uint64_t texture) {
    if (acquired.frame != frame || !acquired.window || skipped_frame == frame ||
        acquired.textures[size_t(acquired.slot)].guest != texture)
        return false;
    const auto* window = get<Window>(acquired.guest);
    Acquisition current;
    return window == acquired.window && describe_ring(current, *window) &&
        current.pool == acquired.pool && current.textures == acquired.textures;
}

}  // namespace nx::nvn::terminal_headless_cut
