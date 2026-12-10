#pragma once

#include "live_render.h"
#include "live_window.h"
#include "native_capture.h"

#include <algorithm>
#include <cmath>
#include <set>

namespace native_water_live {

using native_capture::U;
using Matrix = std::array<float, 12>;
inline constexpr uint32_t max_tiles = 4096;
inline constexpr std::array<float, 4> river_color{.17f, .50f, .81f, 1.0f};

inline bool enabled() {
    static const bool value = [] {
        const auto* setting = std::getenv("NX_NATIVE_SCENE_LIVE_RIVER");
        return setting && std::string_view(setting) == "1";
    }();
    return value;
}

struct Storage {
    uint32_t capacity, padding;
    U records;
    uint32_t count;
};
static_assert(offsetof(Storage, records) == 8 && offsetof(Storage, count) == 16);

inline bool read_storage(U owner, Storage& storage) {
    return owner && native_capture::read_metadata(&storage, owner + 0x6f8, offsetof(Storage, count) + sizeof(storage.count)) &&
           storage.records && storage.count <= storage.capacity && storage.count <= max_tiles;
}

struct Record {
    std::array<uint32_t, 2> prefix;
    int32_t x, z;
    float height;
    uint32_t active, surface_class, selector;
    std::array<uint32_t, 2> suffix;

    bool ordinary() const { return active == 1 && surface_class == 0 && selector == 0; }
    Matrix transform() const {
        return {10, 0, 0, float(x) * 10, 0, 1, 0, height, 0, 0, 10, float(z) * 10};
    }
};
static_assert(sizeof(Record) == 0x28 && offsetof(Record, x) == 8 && offsetof(Record, selector) == 28);

struct Tile {
    Matrix transform{};
    bool ready{};
};

struct FrameTiles {
    U id = UINT64_MAX, owner = 0, records = 0;
    bool conflicting = false;
    std::vector<Tile> tiles;
};

inline std::mutex tiles_lock;
inline std::array<FrameTiles, NATIVE_SCENE_LIVE_QUEUE_CAPACITY> frames;

inline void observe(U owner, U slot, U position_rows) {
    if (!enabled()) return;
    const auto id = native_capture::frame();
    if (!native_capture::live::frame_window().contains(id)) return;
    Storage storage{};
    Record record{};
    if (!read_storage(owner, storage) || slot >= storage.count || slot != storage.count - 1 ||
        !native_capture::read_metadata(&record, storage.records + slot * sizeof(Record), sizeof(record))) return;

    Matrix position{};
    const bool ordinary = record.ordinary();
    const bool matching = ordinary && std::isfinite(record.height) &&
                          native_capture::read_metadata(position.data(), position_rows, sizeof(position)) &&
                          position == record.transform();
    std::lock_guard lock(tiles_lock);
    auto& frame = frames[id % frames.size()];
    if (frame.id != id) {
        if (frame.id != UINT64_MAX && frame.id > id) return;
        frame.tiles.clear();
        frame.id = id;
        frame.owner = owner;
        frame.records = storage.records;
        frame.conflicting = false;
    }
    if (frame.owner != owner || frame.records != storage.records || (ordinary && !matching)) {
        frame.conflicting = true;
        return;
    }
    if (frame.tiles.size() <= slot) frame.tiles.resize(slot + 1);
    auto& tile = frame.tiles[slot];
    if (tile.ready && (!matching || tile.transform != position)) {
        frame.conflicting = true;
        return;
    }
    tile = {position, matching};
}

inline bool append(U id, uint32_t mesh, std::vector<NativeSceneLiveInstance>& instances) {
    if (!enabled()) return false;
    std::vector<Matrix> tiles;
    {
        std::lock_guard lock(tiles_lock);
        const auto& frame = frames[id % frames.size()];
        Storage storage{};
        if (frame.id != id || frame.conflicting || !read_storage(frame.owner, storage) ||
            frame.records != storage.records || storage.count < frame.tiles.size()) return false;
        std::vector<Record> records(storage.count);
        if (!native_capture::read_metadata(records.data(), storage.records, records.size() * sizeof(Record))) return false;
        Storage after{};
        if (!read_storage(frame.owner, after) || after.records != storage.records || after.count != storage.count) return false;
        for (size_t slot = 0; slot < records.size(); ++slot) {
            if (!records[slot].ordinary()) continue;
            if (slot >= frame.tiles.size() || !frame.tiles[slot].ready || !std::isfinite(records[slot].height) ||
                frame.tiles[slot].transform != records[slot].transform()) return false;
            tiles.push_back(frame.tiles[slot].transform);
        }
    }
    if (instances.size() > NATIVE_SCENE_LIVE_MAX_INSTANCES ||
        tiles.size() > NATIVE_SCENE_LIVE_MAX_INSTANCES - instances.size()) return false;
    const auto start = instances.size();
    std::set<Matrix> added;
    instances.reserve(start + tiles.size());
    for (const auto& transform : tiles) {
        if (!added.insert(transform).second) continue;
        NativeSceneLiveInstance instance{};
        instance.mesh = mesh;
        std::ranges::copy(river_color, instance.rgba);
        std::ranges::copy(transform, instance.model);
        instances.push_back(instance);
    }
    return instances.size() != start;
}

}  // namespace native_water_live
