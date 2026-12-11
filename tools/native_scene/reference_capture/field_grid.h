#pragma once

#include "native_capture.h"
#include "live_window.h"

#include <bitset>
#include <optional>
#include <string_view>

void main_01267460(nx::CPU&);

namespace native_field_grid {

using native_capture::U;
using native_capture::read_metadata;

inline constexpr int width = 112, height = 96;
inline constexpr size_t cell_count = width * height;
inline constexpr U land_map_offset = 0x30ab00, outside_offset = 0x32faac;

struct Tile {
    uint16_t model, variation, rotation;
    uint16_t road_model, road_variation, road_rotation, elevation;
    bool operator==(const Tile&) const = default;
};
static_assert(sizeof(Tile) == 14);
using Tiles = std::array<Tile, cell_count>;
using Acres = std::array<uint16_t, 9 * 8>;
using Land = std::bitset<cell_count>;
using GroundDesigns = std::array<uint16_t, cell_count>;

struct FieldItem {
    uint16_t id;
    uint8_t flags, additional;
    uint32_t options;
};
static_assert(sizeof(FieldItem) == 8);
inline constexpr size_t item_width = 9 * 32, item_height = 6 * 32, item_count = item_width * item_height;
using FieldItems = std::array<FieldItem, 2 * item_count>;

struct Grid {
    U frame, map, accessor, data, base;
};

inline std::mutex grid_lock;
inline Grid observed{};
inline std::atomic<U> observed_frame{UINT64_MAX};

inline bool enabled() {
    static const bool active = [] {
        const char* setting = std::getenv("NX_NATIVE_SCENE_LIVE_FIELD_MAP");
        return setting && std::string_view(setting) == "1";
    }();
    return active;
}

inline bool main_island(U map, U base) {
    U vtable{};
    if (!read_metadata(&vtable, map, sizeof(vtable)) || vtable != base + 0x488db30)
        return false;
    std::array<int32_t, 2> first{}, last{};
    return read_metadata(first.data(), map + 0x18, sizeof(first)) &&
           read_metadata(last.data(), map + 0x28, sizeof(last)) &&
           first == std::array<int32_t, 2>{16, 16} && last == std::array<int32_t, 2>{127, 111};
}

inline std::optional<U> data_pointer(U accessor, U base) {
    std::array<U, 3> descriptor{};
    if (!read_metadata(descriptor.data(), accessor, sizeof(descriptor)) || descriptor[0] != base + 0x488bde8 ||
        !descriptor[1] || descriptor[1] > UINT64_MAX - outside_offset || descriptor[2] != land_map_offset)
        return std::nullopt;
    return descriptor[1] + land_map_offset;
}

inline bool read_land(U map, U base, Land& land) {
    U attributes{}, vtable{};
    if (!read_metadata(&attributes, map + 0x58, sizeof(attributes)) ||
        !read_metadata(&vtable, attributes, sizeof(vtable)) || vtable != base + 0x4893998)
        return false;
    struct Layout {
        std::array<uint32_t, 2> size;
        U resource;
        std::array<int32_t, 2> origin;
        uint32_t count, padding;
        U records;
    } layout{};
    static_assert(offsetof(Layout, records) == 0x20);
    if (!read_metadata(&layout, attributes + 0x18, sizeof(layout)) ||
        layout.size != std::array<uint32_t, 2>{width, height} ||
        layout.origin != std::array<int32_t, 2>{16, 16} || layout.count < cell_count)
        return false;
    constexpr size_t stride = 0x68, flags = 0x0d;
    thread_local std::vector<uint8_t> records(cell_count * stride);
    if (!read_metadata(records.data(), layout.records, records.size())) return false;
    // The land job walks its attribute rows from west to east. The primary
    // terrain records use the save's column-major order.
    for (size_t z = 0; z < height; ++z)
        for (size_t x = 0; x < width; ++x)
            land.set(x * height + z, records[(z * width + x) * stride + flags] & 1);
    return land.any();
}

inline void observe(U job, const nx::CPU& state, U stack, U base) {
    if (!enabled()) return;
    const U id = native_capture::frame();
    if (observed_frame.load(std::memory_order_relaxed) == id || !native_capture::live::frame_window().contains(id)) return;
    U map{};
    if (!read_metadata(&map, job + 0x100, sizeof(map)) || !main_island(map, base)) return;
    std::lock_guard guard(grid_lock);
    if (observed.data && observed.frame >= id) return;
    // This is the same field accessor used by the guest's tile lookup. Preserve
    // the caller registers when resolving the current game-owned save buffer.
    auto getter = state;
    getter.x[31] = stack;
    main_01267460(getter);
    const U accessor = getter.x[0];
    const auto data = data_pointer(accessor, base);
    if (!data) return;
    observed = {id, map, accessor, *data, base};
    observed_frame.store(id, std::memory_order_release);
}

inline std::optional<Grid> current_grid(U id) {
    if (observed_frame.load(std::memory_order_acquire) != id) return {};
    std::lock_guard guard(grid_lock);
    if (observed.frame != id) return {};
    return observed;
}

inline bool copy_layout(const Grid& grid, Acres& acres, Tiles& tiles) {
    return main_island(grid.map, grid.base) && data_pointer(grid.accessor, grid.base) == grid.data &&
           read_metadata(acres.data(), grid.data + (outside_offset - land_map_offset), sizeof(acres)) &&
           read_metadata(tiles.data(), grid.data, sizeof(tiles)) &&
           data_pointer(grid.accessor, grid.base) == grid.data && native_capture::frame() == grid.frame;
}

inline bool read(U id, const std::optional<Acres>& expected_acres, Tiles& tiles, Land& land) {
    const auto grid = current_grid(id);
    Acres acres{};
    return grid && copy_layout(*grid, acres, tiles) && (!expected_acres || acres == *expected_acres) &&
           read_land(grid->map, grid->base, land) &&
           data_pointer(grid->accessor, grid->base) == grid->data && native_capture::frame() == id;
}

inline bool read_items(U id, FieldItems& items) {
    constexpr U item_offset = 0x22f500;
    const auto grid = current_grid(id);
    return grid && grid->data >= land_map_offset && data_pointer(grid->accessor, grid->base) == grid->data &&
           read_metadata(items.data(), grid->data - land_map_offset + item_offset, sizeof(items)) &&
           data_pointer(grid->accessor, grid->base) == grid->data && native_capture::frame() == id;
}

inline bool read_ground_designs(U id, GroundDesigns& designs) {
    // This column-major save layer spans nine acres east to west and six
    // north to south. The terrain grid starts one acre in from its west edge.
    constexpr U design_offset = 0x32fb48 + 16 * height * sizeof(uint16_t);
    const auto grid = current_grid(id);
    return grid && data_pointer(grid->accessor, grid->base) == grid->data &&
           read_metadata(designs.data(), grid->data + (design_offset - land_map_offset), sizeof(designs)) &&
           data_pointer(grid->accessor, grid->base) == grid->data && native_capture::frame() == id;
}

}  // namespace native_field_grid
