#pragma once

#include "live_render.h"
#include "live_window.h"
#include "native_foreground.h"

#include <algorithm>
#include <bitset>
#include <cmath>
#include <string_view>

namespace native_tree_live {
using native_capture::U;
using native_foreground::Affine;
using native_foreground::rigid;
// FgMainParam maps the mature hardwood and five mature fruit trees to PltTreeOak4.
inline constexpr std::array<uint16_t, 6> mature_oaks{60000, 60001, 60002, 60104, 60105, 60106};
inline constexpr size_t foliage_row_offset = 0xe4;

struct Pose {
    Affine model{};
    float foliage_row = 0;
};

struct Frame {
    U id = UINT64_MAX;
    U owner = 0;
    U pool = 0;
    uint32_t count = 0;
    bool conflict = false;
    std::array<Pose, native_foreground::capacity> poses{};
};

inline std::mutex lock;
inline std::array<Frame, 3> frames;

inline bool enabled() {
    static const bool value = [] {
        const auto* request = std::getenv("NX_NATIVE_SCENE_LIVE_OAKS");
        return request && std::string_view(request) == "1";
    }();
    return value;
}

inline void observe(U owner, U stack) {
    if (!enabled()) return;
    const U id = native_capture::frame();
    if (!native_capture::live::frame_window().contains(id)) return;
    const auto source = native_foreground::open(owner, stack);
    if (!source.pool) return;
    std::lock_guard guard(lock);
    auto& frame = frames[id % frames.size()];
    if (frame.id == id) {
        frame.conflict |= frame.owner != owner || frame.pool != source.pool;
        return;
    }
    if (frame.id != UINT64_MAX && frame.id > id) return;
    frame.id = id;
    frame.owner = owner;
    frame.pool = source.pool;
    frame.count = 0;
    frame.conflict = false;
    std::bitset<native_foreground::capacity> included;
    const bool winter_plants = native_foreground::winter_plants_enabled();
    native_foreground::visit(source, [](uint16_t item) {
        return std::ranges::find(mature_oaks, item) != mature_oaks.end();
    }, [&](const auto& item) {
        if (winter_plants && native_foreground::winter_plant(item.slot).front()) return;
        if (included.test(item.index)) {
            frame.conflict = true;
            return;
        }
        included.set(item.index);
        Affine matrix{};
        std::array<float, 3> position{};
        native_capture::copy(matrix.data(), item.slot + 8, sizeof(matrix));
        native_capture::copy(position.data(), item.slot + 0xb8, sizeof(position));
        if (nx::ld<float>(item.slot + 0xec) != 1 || !rigid(matrix) ||
            position != std::array<float, 3>{matrix[3], matrix[7], matrix[11]}) {
            frame.conflict = true;
            return;
        }
        frame.poses[frame.count++] = {matrix, nx::ld<float>(item.slot + foliage_row_offset)};
    });
    frame.conflict |= native_capture::frame() != id;
}

inline bool append(U id, uint32_t first_mesh, uint32_t mesh_count,
                   std::vector<NativeSceneLiveInstance>& instances,
                   std::vector<uint32_t>& palette_offsets,
                   std::vector<float>* foliage_rows = nullptr) {
    if (!enabled() || !mesh_count || first_mesh > UINT32_MAX - (mesh_count - 1) ||
        palette_offsets.size() != instances.size() ||
        (foliage_rows && foliage_rows->size() != instances.size())) return false;
    std::lock_guard guard(lock);
    const auto& frame = frames[id % frames.size()];
    if (frame.id != id || frame.conflict || native_capture::frame() != id ||
        instances.size() > NATIVE_SCENE_LIVE_MAX_INSTANCES ||
        uint64_t(frame.count) * mesh_count > NATIVE_SCENE_LIVE_MAX_INSTANCES - instances.size()) return false;
    if (foliage_rows && !std::all_of(frame.poses.begin(), frame.poses.begin() + frame.count, [](const Pose& pose) {
        // The guest's per-cell offset can cross the calendar seam. The sampler repeats V.
        return pose.foliage_row >= -1 && pose.foliage_row <= 2;
    })) return false;
    const size_t added = size_t(frame.count) * mesh_count;
    instances.reserve(instances.size() + added);
    palette_offsets.reserve(palette_offsets.size() + added);
    if (foliage_rows) foliage_rows->reserve(foliage_rows->size() + added);
    for (uint32_t i = 0; i < frame.count; ++i) {
        const auto& pose = frame.poses[i];
        for (uint32_t mesh = 0; mesh < mesh_count; ++mesh) {
            NativeSceneLiveInstance instance{first_mesh + mesh, {1, 1, 1, 1}, {}};
            std::copy(pose.model.begin(), pose.model.end(), instance.model);
            instances.push_back(instance);
            palette_offsets.push_back(UINT32_MAX);
            if (foliage_rows) foliage_rows->push_back(pose.foliage_row);
        }
    }
    return true;
}
}
