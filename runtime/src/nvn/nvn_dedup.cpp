// Per-submit upload reuse (docs/nvn/DEBUG.md #30). A draw's buffers are copied from guest memory into the upload
// ring when it is replayed; the same camera block, scene constants and vertex buffers were copied again for every
// draw that bound them (~130 KB per draw, 50-70 MB per frame). Within one submit guest memory only changes through
// inline uniform updates (UpdateUniformBuffer, which invalidates what it overlaps) and compute results (ranges a
// dispatch writes are read from their written copy, nvn_written.cpp, and invalidated here): a copy made once can
// serve every later draw of the submit that binds the same bytes.
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "nvn_draw_state.h"

namespace nx::nvn::replay {

namespace {

struct SourceWrite {
    uintptr_t address;
    uint64_t size;
};

struct Copy {
    const uint8_t* source = nullptr;
    uint64_t size = 0, padded = 0;
    Upload upload{};
    uint32_t generation = 0, checked = 0;
};

// Within a submit, most reads repeat and writes concentrate on a few small ranges.
// Keep the copies in an open-addressed table. Check pending writes on reuse. The
// page stamps can only rule out overlap: colliding pages still compare exact ranges.
// Each replay worker resolves and invalidates copies in its own table.
struct Copies {
    static constexpr size_t initial_slots = 1024, max_pending_writes = 2048;
    static constexpr unsigned page_shift = 12;
    std::vector<Copy> slots = std::vector<Copy>(initial_slots);
    size_t occupied = 0;
    uint32_t generation = 1;
    std::vector<SourceWrite> writes;
    std::array<uint32_t, 1024> page_writes{};
    uint32_t wide_write = 0;

    size_t lookup(const uint8_t* p) const {
        uint64_t hash = uintptr_t(p);
        hash ^= hash >> 23;
        hash *= 0x9e3779b97f4a7c15ull;
        const size_t mask = slots.size() - 1;
        size_t index = (hash ^ (hash >> 32)) & mask;
        while (slots[index].generation == generation && slots[index].source != p)
            index = (index + 1) & mask;
        return index;
    }

    void grow() {
        std::vector<Copy> previous(slots.size() * 2);
        slots.swap(previous);
        for (const Copy& copy : previous)
            if (copy.generation == generation) slots[lookup(copy.source)] = copy;
    }

    bool may_overlap(const Copy& copy) const {
        const uintptr_t start = uintptr_t(copy.source);
        const uintptr_t first = start >> page_shift, last = (start + copy.size - 1) >> page_shift;
        if (copy.checked < wide_write || last - first > 4) return true;
        for (uintptr_t page = first; page <= last; ++page)
            if (copy.checked < page_writes[page % page_writes.size()]) return true;
        return false;
    }

    void validate(Copy& copy) const {
        if (copy.size && may_overlap(copy)) {
            const uintptr_t start = uintptr_t(copy.source);
            for (size_t i = copy.checked; i < writes.size(); ++i) {
                const SourceWrite& w = writes[i];
                const bool overlaps = start <= w.address ? w.address - start < copy.size : start - w.address < w.size;
                if (overlaps) {
                    copy.size = 0;
                    break;
                }
            }
        }
        copy.checked = uint32_t(writes.size());
    }

    void clear_writes() {
        writes.clear();
        page_writes.fill(0);
        wide_write = 0;
    }

    void invalidate(uintptr_t address, uint64_t size) {
        if (!size || !occupied) return;
        writes.push_back({address, size});
        const uint32_t serial = uint32_t(writes.size());
        const uintptr_t first = address >> page_shift, last = (address + size - 1) >> page_shift;
        if (last - first > 16) {
            wide_write = serial;
        } else {
            for (uintptr_t page = first; page <= last; ++page) page_writes[page % page_writes.size()] = serial;
        }
        // Bound the amount of history a single seldom-read address has to check.
        if (writes.size() == max_pending_writes) {
            for (Copy& copy : slots) {
                if (copy.generation != generation) continue;
                validate(copy);
                copy.checked = 0;
            }
            clear_writes();
        }
    }

    void reset() {
        if (++generation == 0) {
            std::fill(slots.begin(), slots.end(), Copy{});
            generation = 1;
        }
        occupied = 0;
        clear_writes();
    }
};
PerThread<Copies> g_cp;
PerThread<uint64_t> g_saved, g_copied, g_data, g_copies_n, g_big_pads;
}  // namespace

PerThread<uint64_t> g_upload_epoch{1};

Upload dedup_upload(const uint8_t* p, uint64_t size, uint64_t padded, uint64_t align) {
    write_back_before_read(p, size, "dedup");
    if (!p || !size) {
        Upload u = upload_alloc(padded, align);
        std::memset(u.ptr, 0, padded);
        return u;
    }
    static const bool off = std::getenv("NX_NO_DEDUP") != nullptr;
    Copies& copies = *g_cp;
    size_t index = copies.lookup(p);
    Copy& hit = copies.slots[index];
    if (!off && hit.generation == copies.generation && hit.size == size && hit.padded == padded &&
        hit.upload.offset % align == 0) {
        if (hit.checked != copies.writes.size()) copies.validate(hit);
        if (hit.size) {
            *g_saved += padded;
            return hit.upload;
        }
    }
    const uint32_t generation = copies.generation;
    Upload u = upload_alloc(padded, align);
    std::memcpy(u.ptr, p, size);
    if (padded > size) std::memset(u.ptr + size, 0, padded - size);
    // Allocating can retire uploads or wrap the ring, resetting its table.
    if (generation != copies.generation) index = copies.lookup(p);
    if (copies.slots[index].generation != copies.generation) {
        if ((copies.occupied + 1) * 4 >= copies.slots.size() * 3) {
            copies.grow();
            index = copies.lookup(p);
        }
        ++copies.occupied;
    }
    copies.slots[index] = {p, size, padded, u, copies.generation, uint32_t(copies.writes.size())};
    (*g_copied) += padded, (*g_data) += size, (*g_copies_n)++, (*g_big_pads) += padded >= 0x10000;
    return u;
}

void dedup_reset() {
    g_cp->reset();
    ++*g_upload_epoch;
}

void dedup_invalidate(const uint8_t* p, uint64_t size) {
    ++*g_upload_epoch;
    g_cp->invalidate(uintptr_t(p), size);
}

// c[0], the NVN driver's constants, as far as shaders read them (docs/nvn/TRANSLATOR.md): buffer descriptors
// {u64 GPU address; u32 size} of what is bound, which compute shaders search to find the buffer an address falls in
// (they wrote garbage with a zero table), and the maximum point size.
std::array<uint8_t, 0x1000> driver_constants(ShaderStage stage, int st) {
    std::array<uint8_t, 0x1000> c0{};
    auto put = [&](uint32_t at, const Range& r) {
        if (at + 12 > c0.size()) return;
        std::memcpy(c0.data() + at, &r.address, 8);
        uint32_t size = uint32_t(std::min<uint64_t>(r.size, 0xFFFFFFFFu));
        std::memcpy(c0.data() + at + 8, &size, 4);
    };
    if (stage == ShaderStage::Compute) {
        for (int n = 0; n < 16; n++) put(0x210 + 0x10 * n, (*g_state).uniforms[st][n]);
        for (int n = 0; n < 16; n++) put(0x310 + 0x10 * n, (*g_state).storage[st][n]);
    } else {
        int hw = stage == ShaderStage::Fragment ? 4 : 0;  // Maxwell stage numbers: vertex 0, fragment 4
        for (int n = 0; n < 16; n++) put(0x110 + 0x100 * hw + 0x10 * n, (*g_state).storage[st][n]);
        float max_point = 64.0f;
        std::memcpy(c0.data() + 0x610, &max_point, 4);
    }
    return c0;
}

void dedup_log() {
    if ((*g_copied) + (*g_saved))
        log("nvn: uploads copied %.1f MB (%.1f MB of data, %llu copies, %llu padded to 64 KB), reused %.1f MB",
            double((*g_copied)) / 1e6, double((*g_data)) / 1e6, (unsigned long long)(*g_copies_n), (unsigned long long)(*g_big_pads),
            double((*g_saved)) / 1e6);
    (*g_copied) = (*g_saved) = (*g_data) = (*g_copies_n) = (*g_big_pads) = 0;
}

}  // namespace nx::nvn::replay
