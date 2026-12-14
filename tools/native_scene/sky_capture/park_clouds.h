#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <span>

namespace native_scene {

enum class ParkCloudModel : uint32_t { standard, summer };

inline constexpr std::array park_cloud_names{"cloud_vr", "cloudSummer_vr"};
// The order follows shader sampling, independent of the BFRES sampler order.
inline constexpr std::array park_cloud_texture_names{"m_cloud_indirect", "m_Cumulonimbus_seed",
                                                     "VRCloudCommon", "m_cloud_seed"};
inline constexpr std::array<uint32_t, 4> park_cloud_source_slots{2, 1, 3, 0};
inline constexpr size_t park_cloud_weather_slot = 1;

struct ParkCloudState {
    using Row = std::array<float, 4>;
    ParkCloudModel model{};
    uint32_t reserved{};
    std::array<uint64_t, 4> fingerprints{};
    std::array<Row, 3> transform{};
    std::array<Row, 6> uv{};
    std::array<Row, 7> material{};
    Row edge_tint{};
    Row edge_direction{};
    Row edge_controls{};

    bool operator==(const ParkCloudState&) const = default;
};
static_assert(sizeof(ParkCloudState) == 344);

inline std::optional<size_t> park_cloud_seed_index(const ParkCloudState& cloud,
    const decltype(ParkCloudState::fingerprints)& original, std::span<const uint64_t> weather_seeds) {
    auto fixed = cloud.fingerprints;
    const auto seed = fixed[park_cloud_weather_slot];
    fixed[park_cloud_weather_slot] = original[park_cloud_weather_slot];
    if (!seed || fixed != original) return std::nullopt;
    if (seed == original[park_cloud_weather_slot]) return 0;
    const auto found = std::ranges::find(weather_seeds, seed);
    if (found == weather_seeds.end()) return std::nullopt;
    return 1 + static_cast<size_t>(found - weather_seeds.begin());
}

inline bool valid_park_clouds(const ParkCloudState& cloud) {
    const auto finite = [](const auto& row) {
        return std::ranges::all_of(row, [](float value) { return std::isfinite(value); });
    };
    return static_cast<uint32_t>(cloud.model) < park_cloud_names.size() && !cloud.reserved &&
           std::ranges::all_of(cloud.fingerprints, [](uint64_t value) { return value != 0; }) &&
           std::ranges::all_of(cloud.transform, finite) && std::ranges::all_of(cloud.uv, finite) &&
           std::ranges::all_of(cloud.material, finite) && finite(cloud.edge_tint) &&
           finite(cloud.edge_direction) && finite(cloud.edge_controls) &&
           cloud.material[0][3] >= 0.f && cloud.material[0][3] <= 1.f && cloud.edge_controls[2] >= 0.f;
}

}  // namespace native_scene
