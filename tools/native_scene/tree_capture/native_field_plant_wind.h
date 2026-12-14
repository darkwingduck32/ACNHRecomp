#pragma once

#include "native_capture.h"
#include "flower_contact_scale.h"
#include "../plant_wind.h"

#include <map>
#include <mutex>

namespace native_field_plant_wind {

using native_capture::U;
using namespace native_scene;

struct PlacementSample {
    std::optional<float> weight;
    bool evaluated;
};

struct Samples {
    U frame = UINT64_MAX;
    std::map<std::array<float, 12>, PlacementSample> weights;
    bool overflow{};
};

inline std::mutex lock;
inline std::array<Samples, 3> samples;

inline void observe(U site, U slot, U model_reference, U affine, U shape, U frame_pointer) {
    using native_capture::read_metadata;
    if (!slot || model_reference != slot + 0x38 || affine != slot + 8) return;
    const bool evaluated = site == 0x10d035c || site == 0x10d03e4;
    const bool original = site == 0x10d0288 || site == 0x10d02bc;
    if ((!evaluated && !original) || (evaluated && frame_pointer < 0x28) ||
        shape != (evaluated ? frame_pointer - 0x28 : slot + 0xdc)) return;
    std::array<char, 32> model{};
    if (!read_metadata(model.data(), slot + 0x4c, model.size())) return;
    const std::string_view name(model.data(), std::ranges::find(model, '\0') - model.begin());
    if (!field_plant(name)) return;
    PlantWindPlacement entry{};
    if (!read_metadata(entry.affine.data(), affine, sizeof(entry.affine)) ||
        !read_metadata(&entry.weight, shape + 4, sizeof(entry.weight)) || !valid_plant_wind_placement(entry)) return;
    if (name.starts_with("PltFlw")) native_flower_contact::apply_scale(slot, entry.affine);
    const U id = native_capture::frame();
    std::lock_guard guard(lock);
    auto& current = samples[id % samples.size()];
    if (current.frame != id) {
        current.frame = id;
        current.weights.clear();
        current.overflow = false;
    }
    if (current.overflow) return;
    const auto [item, added] = current.weights.try_emplace(entry.affine, PlacementSample{entry.weight, evaluated});
    auto& prior = item->second;
    if (!added && evaluated && !prior.evaluated) prior = {entry.weight, true};
    else if (!added && evaluated == prior.evaluated && prior.weight != entry.weight) prior.weight.reset();
    current.overflow = current.weights.size() > max_plant_wind_placements;
}

inline std::optional<PlantWindFrame> snapshot(U frame, U scene) {
    using native_capture::read_metadata;
    PlantWindFrame wind{};
    auto& environment = wind.environment;
    if (!scene || !read_metadata(&environment.weather, scene + 0x5f8, sizeof(float)) ||
        !read_metadata(&environment.time, scene + 0x610, sizeof(float)) ||
        !read_metadata(&environment.weight, scene + 0x614, sizeof(float)) ||
        !read_metadata(environment.phase_xz.data(), scene + 0x684, sizeof(environment.phase_xz)) ||
        !valid_plant_wind_environment(environment)) return {};
    std::lock_guard guard(lock);
    const auto& current = samples[frame % samples.size()];
    if (current.frame != frame || current.overflow) return {};
    wind.placements.reserve(current.weights.size());
    for (const auto& [affine, sample] : current.weights)
        if (sample.weight) wind.placements.push_back({affine, *sample.weight});
    if (wind.placements.empty()) return {};
    return wind;
}

}  // namespace native_field_plant_wind
