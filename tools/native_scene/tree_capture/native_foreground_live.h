#pragma once

#include "live_render.h"
#include "live_window.h"
#include "native_foreground.h"

#include <bitset>
#include <mutex>
#include <string_view>
#include <vector>

namespace native_foreground_live {
using native_foreground::Affine;
using native_foreground::U;

struct ObjectMesh { uint16_t item; uint32_t mesh; bool graded; std::string_view hanging_fruit{}; };
#include "live_foreground_catalog.h"

struct Frame {
    U id = UINT64_MAX, owner = 0, pool = 0;
    bool conflict = false;
    size_t objects = 0;
    std::vector<NativeSceneLiveInstance> instances;
    std::vector<float> grades;
};

inline std::mutex lock;
inline std::array<Frame, 3> frames;

inline bool enabled() {
    static const bool value = [] {
        const auto* setting = std::getenv("NX_NATIVE_SCENE_LIVE_FOREGROUND");
        return setting && std::string_view(setting) == "1";
    }();
    return value;
}

inline const ObjectMesh* first_mesh(uint16_t id) {
    return std::lower_bound(std::begin(foreground_meshes), std::end(foreground_meshes), id,
                            [](const auto& mesh, uint16_t key) { return mesh.item < key; });
}

inline bool hanging_fruit(const native_foreground::Registered& item, std::string_view model) {
    // The fruit registration copies its attachment index into the owner record and model slot.
    const auto index = nx::ld<uint8_t>(item.record + 0x6e);
    if (index >= 3 || index != nx::ld<uint8_t>(item.slot + 0x119) || !(nx::ld<U>(item.slot + 0x108) & 0x100))
        return false;
    std::array<char, 32> name{};
    native_capture::copy(name.data(), item.slot + 0x4c, name.size());
    return std::string_view(name.data(), std::ranges::find(name, '\0') - name.begin()) == model;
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
    frame.conflict = false;
    frame.objects = 0;
    frame.instances.clear();
    frame.grades.clear();
    std::bitset<native_foreground::capacity> included;
    native_foreground::visit(source, [](uint16_t) { return true; }, [&](const auto& item) {
        auto mesh = first_mesh(item.id);
        if (mesh == std::end(foreground_meshes) || mesh->item != item.id || included.test(item.index)) return;
        Affine matrix{};
        std::array<float, 3> position{};
        native_capture::copy(matrix.data(), item.slot + 8, sizeof(matrix));
        native_capture::copy(position.data(), item.slot + 0xb8, sizeof(position));
        if (nx::ld<float>(item.slot + 0xec) != 1 || !native_foreground::rigid(matrix)) return;
        if (!mesh->hanging_fruit.empty()) {
            // A hanging fruit's evaluated matrix includes motion relative to its registered position.
            if (!hanging_fruit(item, mesh->hanging_fruit)) return;
        } else if (position != std::array<float, 3>{matrix[3], matrix[7], matrix[11]}) {
            return;
        }
        included.set(item.index);
        ++frame.objects;
        for (; mesh != std::end(foreground_meshes) && mesh->item == item.id; ++mesh) {
            NativeSceneLiveInstance instance{mesh->mesh, {1, 1, 1, 1}, {}};
            std::copy(matrix.begin(), matrix.end(), instance.model);
            frame.instances.push_back(instance);
            // A neutral authored atlas row until the item's seasonal or variant source is known.
            frame.grades.push_back(mesh->graded ? 0.5f : NATIVE_SCENE_LIVE_NO_FOLIAGE);
        }
    });
    frame.conflict |= native_capture::frame() != id;
}

inline size_t append(U id, std::vector<NativeSceneLiveInstance>& instances, std::vector<float>& grades) {
    std::lock_guard guard(lock);
    const auto& frame = frames[id % frames.size()];
    if (frame.id != id || frame.conflict || !frame.objects ||
        frame.instances.size() + instances.size() > NATIVE_SCENE_LIVE_MAX_INSTANCES) return 0;
    grades.resize(instances.size(), NATIVE_SCENE_LIVE_NO_FOLIAGE);
    grades.insert(grades.end(), frame.grades.begin(), frame.grades.end());
    instances.insert(instances.end(), frame.instances.begin(), frame.instances.end());
    return frame.objects;
}
}
