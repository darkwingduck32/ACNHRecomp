#pragma once

#include "../indoor_local_lights.h"
#include "room_probe_cluster_source.h"

namespace native_scene {

template<class Reader>
std::optional<IndoorLocalLights> read_indoor_local_lights(uint64_t module, uint64_t scene, const Reader& read) {
    const auto load = [&](auto& data, uint64_t address) { return read(&data, address, sizeof data); };
    const auto pointer = [&](uint64_t address) {
        uint64_t value{};
        return address && load(value, address) ? value : uint64_t{};
    };
    if (!module || !scene) return {};
    const auto services = pointer(pointer(module + 0x4ab2200));
    const auto map = services ? pointer(services + 0x50) : 0;
    if (!map || !pointer(map + 0x88)) return {};
    const auto cluster = pointer(map + 0x90);
    if (!cluster || pointer(cluster) != module + 0x48b15d0) return {};

    std::array<uint64_t, 5> sources{};
    std::array<uint32_t, 2> counts{};
    // main+0x14f8fb0 copies the grid and these four source banks into the Park lighting inputs.
    if (!load(sources, cluster + 0x290) || !load(counts, cluster + 0x3b0) ||
        counts[0] != indoor_light_cell_count || !counts[1] || counts[1] > max_indoor_local_lights ||
        std::ranges::find(sources, uint64_t{}) != sources.end())
        return {};

    IndoorLocalLights result{};
    std::array<float, 3> origin{}, cell_size{};
    std::array<int32_t, 3> dimensions{};
    if (!load(origin, scene + 0x324) || !load(cell_size, scene + 0x348) ||
        !load(dimensions, scene + 0x354) || dimensions[0] < 1 || dimensions[1] != 1 || dimensions[2] < 1 ||
        !load(result.cells, sources[0]))
        return {};
    result.grid = {origin[0], origin[2], cell_size[0], cell_size[2]};
    result.dimensions = {uint32_t(dimensions[0]), uint32_t(dimensions[2])};

    using Row = std::array<float, 4>;
    std::array<std::vector<Row>, 4> banks;
    for (size_t bank = 0; bank < banks.size(); ++bank) {
        banks[bank].resize(counts[1]);
        if (!read(banks[bank].data(), sources[bank + 1], sizeof(Row) * counts[1])) return {};
    }
    std::array<uint64_t, 5> checked_sources{};
    std::array<uint32_t, 2> checked_counts{};
    if (!load(checked_sources, cluster + 0x290) || checked_sources != sources ||
        !load(checked_counts, cluster + 0x3b0) || checked_counts != counts)
        return {};

    // Retain only lights referenced by the current grid. The game leaves dark and unused records in the banks.
    std::array<int32_t, max_indoor_local_lights> remap;
    remap.fill(-1);
    for (auto& cell : result.cells) {
        const auto count = cell[0];
        if (count < 0 || count > 7) return {};
        cell[0] = 0;
        for (int32_t i = 1; i <= count; ++i) {
            const auto index = cell[i];
            if (index < 0 || uint32_t(index) >= counts[1]) return {};
            const auto& rgb = banks[0][index];
            if (rgb[0] == 0.f && rgb[1] == 0.f && rgb[2] == 0.f) continue;
            auto& mapped = remap[index];
            if (mapped < 0) {
                mapped = static_cast<int32_t>(result.lights.size());
                result.lights.push_back({rgb, banks[1][index], banks[2][index], {banks[3][index][0], 0.f, 0.f, 0.f}});
            }
            cell[++cell[0]] = mapped;
        }
        std::fill(cell.begin() + cell[0] + 1, cell.end(), 0);
    }
    return valid_indoor_local_lights(result) ? std::optional{std::move(result)} : std::nullopt;
}

} // namespace native_scene
