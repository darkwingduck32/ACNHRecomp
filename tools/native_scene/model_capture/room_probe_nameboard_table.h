#pragma once

#include "room_probe_nameboard_source.h"

#include <cstddef>
#include <cstring>
#include <string>

namespace nx {
std::string read_game_file(const std::string& relative_to_romfs);
}

namespace native_scene {

// The stage's original CRC32 key in MuseumNameboardInfo.bcsv.
inline constexpr uint32_t greenhouse_nameboard_stage_key = 0x789833bf;

struct GreenhouseNameboardRow {
    uint16_t id;
    size_t model;
    RoomProbePoint authored_position;
    float authored_yaw;
};

using GreenhouseNameboardRoster = std::vector<GreenhouseNameboardRow>;

template<class Reader>
std::optional<GreenhouseNameboardRoster> read_greenhouse_nameboard_roster(
    uint64_t table, const Reader& read) {
    const auto load = [&](auto& value, uint64_t address) { return read(&value, address, sizeof(value)); };
    struct Header {
        uint32_t rows, stride;
        uint16_t columns;
        uint8_t endian, version;
        uint32_t magic;
    } header{};
    static_assert(sizeof(Header) == 16);
    if (!table || !load(header, table) || !header.rows || header.rows > 1024 || header.stride != 104 ||
        header.columns != 13 || header.endian != 1 || header.version != 1 || header.magic != 0x42435356) return {};
    struct Column { uint32_t key, offset; };
    std::array<Column, 13> columns{};
    if (!load(columns, table + 28)) return {};
    // Exact offsets for the fields used by the original stage table loader.
    constexpr std::array<Column, 7> required{{{0x2c40799e, 4}, {0xdf33ee48, 8}, {0xe253c7f8, 12},
        {0xa5f3bd28, 16}, {0xbe776e71, 20}, {0x54706054, 34}, {0xfad4ff78, 36}}};
    for (const auto [key, offset] : required)
        if (std::ranges::count(columns, key, &Column::key) != 1 ||
            std::ranges::find(columns, key, &Column::key)->offset != offset) return {};
    GreenhouseNameboardRoster stage;
    for (uint32_t index = 0; index < header.rows; ++index) {
        const auto offset = 28 + sizeof(columns) + index * header.stride;
        const uint64_t row = table + offset;
        uint32_t row_offset{}, stage_key{};
        if (!load(row_offset, row) || row_offset != offset || !load(stage_key, row + 20)) return {};
        if (stage_key != greenhouse_nameboard_stage_key) continue;
        GreenhouseNameboardRow entry{};
        std::array<char, 65> name{};
        if (!load(entry.authored_yaw, row + 4) || !std::isfinite(entry.authored_yaw) ||
            !load(entry.authored_position, row + 8) || !finite_probe_coordinates(entry.authored_position) ||
            !load(entry.id, row + 34) || std::ranges::find(stage, entry.id, &GreenhouseNameboardRow::id) != stage.end() ||
            !load(name, row + 36)) return {};
        const auto end = std::ranges::find(name, '\0');
        if (end == name.end()) return {};
        const auto model = greenhouse_nameboard_model(std::string_view(name.data(), static_cast<size_t>(end - name.begin())));
        if (!model) return {};
        entry.model = *model;
        stage.push_back(entry);
    }
    if (stage.empty()) return {};
    return stage;
}

inline std::optional<GreenhouseNameboardRoster> decode_greenhouse_nameboard_roster(std::string_view bytes) {
    constexpr uint64_t base = 1;
    return read_greenhouse_nameboard_roster(base, [&](void* destination, uint64_t address, size_t size) {
        if (address < base || address - base > bytes.size() || size > bytes.size() - (address - base)) return false;
        std::memcpy(destination, bytes.data() + (address - base), size);
        return true;
    });
}

} // namespace native_scene
