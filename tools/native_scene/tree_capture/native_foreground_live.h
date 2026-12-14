#pragma once

#include "live_render.h"
#include "live_window.h"
#include "native_foreground.h"
#include "flower_contact_scale.h"
#include "../field_excavation.h"
#include "../tree_fruits.h"
#include "../harvested_produce.h"
#include "../rooted_crops.h"

#include <bitset>
#include <mutex>
#include <optional>
#include <string_view>
#include <vector>

namespace native_foreground_live {
using native_foreground::Affine;
using native_foreground::U;

struct ObjectMesh {
    uint16_t item;
    uint32_t mesh;
    bool graded;
    std::string_view hanging_fruit{}, planted_flower{};
    float petal_row = -1.f;
};

struct CropMesh {
    uint16_t item;
    uint32_t mesh;
    std::string_view model;
    bool graded;
};
#include "live_foreground_catalog.h"

struct WinterPlant {
    std::array<char, 33> name;
    Affine matrix;
};

struct ItemPlacement {
    std::string_view model;
    Affine matrix;
    const ObjectMesh* fallback;
};

struct ExcavationPlacement {
    std::string_view model;
    Affine matrix;
};

struct RootedCropPlacement {
    std::array<char, 33> model{};
    Affine matrix;
    Affine soil;
    float palette;
    std::optional<float> season;
};

struct Frame {
    U id = UINT64_MAX, owner = 0, pool = 0;
    bool conflict = false;
    size_t objects = 0;
    std::vector<NativeSceneLiveInstance> instances;
    std::vector<float> grades;
    std::vector<ItemPlacement> items;
    std::vector<ExcavationPlacement> excavation;
    std::vector<RootedCropPlacement> crops;
};

inline std::mutex lock;
inline std::array<Frame, 3> frames;
inline std::array<std::vector<WinterPlant>, frames.size()> winter_frames;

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

inline bool slot_model(U slot, std::string_view model) {
    std::array<char, 32> name{};
    native_capture::copy(name.data(), slot + 0x4c, name.size());
    return std::string_view(name.data(), std::ranges::find(name, '\0') - name.begin()) == model;
}

inline bool visible_fruit(const native_foreground::Registered& item, std::string_view model, bool airborne) {
    if (!slot_model(item.slot, model)) return false;
    const auto index = nx::ld<uint8_t>(item.record + 0x6e);
    const auto flags = nx::ld<U>(item.slot + 0x108);
    // The owner and model slot keep matching attachment indices until the game releases the fruit.
    if (flags & 0x100) return !airborne && index < 3 && index == nx::ld<uint8_t>(item.slot + 0x119);
    // Loose fruit keeps its existing slot. The airborne bit clears after the landing animation.
    return index == UINT8_MAX && bool(flags & 0x10) == airborne;
}

inline bool scale_held_item(U slot, Affine& matrix) {
    const auto scale = nx::ld<float>(slot + 0xec);
    if (!(scale > 0.f && scale <= 4.f)) return false;
    for (size_t row = 0; row < 3; ++row)
        for (size_t axis = 0; axis < 3; ++axis) matrix[row * 4 + axis] *= scale;
    return true;
}

template<class Visit>
inline void visit_flowers(const native_foreground::Pool& source, U stack, Visit visit) {
    // The foreground owner's type 2 registrations index a second model pool.
    const auto pool = nx::ld<U>(stack + 0x338);
    if (!pool || pool == source.pool) return;
    const auto used = nx::ld<uint32_t>(pool + 0x46790);
    if (used > native_foreground::capacity) return;
    std::bitset<native_foreground::capacity> included;
    for (uint32_t i = 0; i < source.count; ++i) {
        const auto record = source.owner + 0x278 + 0x78 * i;
        if (nx::ld<uint32_t>(record + 0x60) != 2 || (nx::ld<uint16_t>(record + 0x68) & 0x48) != 0x48) continue;
        const auto id = nx::ld<uint16_t>(record);
        const auto mesh = first_mesh(id);
        if (mesh == std::end(foreground_meshes) || mesh->item != id || mesh->planted_flower.empty()) continue;
        const auto index = nx::ld<uint32_t>(record + 0x58);
        if (index >= used || included.test(index)) continue;
        const auto slot = pool + 0x278 + 0x120 * index;
        if (nx::ld<uint32_t>(slot + 0xfc) == 4 || nx::ld<uint16_t>(slot) != id ||
            nx::ld<U>(slot + 0xb0) != nx::ld<U>(record + 0x18) || !slot_model(slot, mesh->planted_flower)) continue;
        included.set(index);
        visit(slot, mesh);
    }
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
    frame.items.clear();
    frame.excavation.clear();
    frame.crops.clear();
    auto& winter = winter_frames[id % frames.size()];
    winter.clear();
    const auto append_section = [&](uint32_t mesh, const Affine& matrix, float grade) {
        NativeSceneLiveInstance instance{mesh, {1, 1, 1, 1}, {}};
        std::copy(matrix.begin(), matrix.end(), instance.model);
        frame.instances.push_back(instance);
        frame.grades.push_back(grade);
    };
    const auto emit = [&](const ObjectMesh* mesh, const Affine& matrix, float grade) {
        ++frame.objects;
        const auto item = mesh->item;
        for (; mesh != std::end(foreground_meshes) && mesh->item == item; ++mesh) {
            const auto row = mesh->petal_row >= 0.f ? mesh->petal_row : grade;
            append_section(mesh->mesh, matrix, mesh->graded ? row : NATIVE_SCENE_LIVE_NO_FOLIAGE);
        }
    };
    std::bitset<native_foreground::capacity> included;
    const auto fruit_placement = [&](const auto& item, const native_scene::TreeFruit& fruit, bool temporary) {
        if (included.test(item.index)) return;
        // Temporary attachment 0xfd is the hand-held prop and uses the evaluated item scale.
        const bool held = temporary && nx::ld<uint8_t>(item.record + 0x6e) == 0xfd &&
            (nx::ld<U>(item.slot + 0x108) & 0x200000u) && slot_model(item.slot, fruit.model);
        if (!held && !visible_fruit(item, fruit.model, temporary)) return;
        Affine matrix{};
        native_capture::copy(matrix.data(), item.slot + 8, sizeof(matrix));
        if (!native_foreground::rigid(matrix) || (held && !scale_held_item(item.slot, matrix))) return;
        const auto fallback = first_mesh(item.id);
        included.set(item.index);
        ++frame.objects;
        frame.items.push_back({fruit.model, matrix, fallback != std::end(foreground_meshes) &&
            fallback->item == item.id && fallback->hanging_fruit == fruit.model ? fallback : nullptr});
    };
    const bool winter_plants = native_foreground::winter_plants_enabled();
    native_foreground::visit(source, [](uint16_t) { return true; }, [&](const auto& item) {
        if (included.test(item.index)) return;
        if (nx::ld<U>(item.slot + 0x108) & 0x80000000u) {
            using namespace native_scene::field_excavation;
            // Buried contents retain their own item ID. Both models have evaluated foreground poses.
            const auto model = item.id == 60025 ? hole_open : hole_closed;
            if (slot_model(item.slot, model)) {
                Affine matrix{};
                native_capture::copy(matrix.data(), item.slot + 8, sizeof(matrix));
                if (native_foreground::rigid(matrix)) {
                    included.set(item.index);
                    ++frame.objects;
                    frame.excavation.push_back({model, matrix});
                }
                return;
            }
        }
        if (const auto* fruit = native_scene::tree_fruit(item.id)) {
            fruit_placement(item, *fruit, false);
            return;
        }
        if (winter_plants) {
            const auto model = native_foreground::winter_plant(item.slot);
            if (model.front()) {
                Affine matrix{};
                native_capture::copy(matrix.data(), item.slot + 8, sizeof(matrix));
                if (native_foreground::rigid(matrix)) {
                    included.set(item.index);
                    ++frame.objects;
                    winter.push_back({model, matrix});
                    return;
                }
            }
        }
        auto mesh = first_mesh(item.id);
        if (mesh == std::end(foreground_meshes) || mesh->item != item.id || !mesh->planted_flower.empty()) return;
        Affine matrix{};
        std::array<float, 3> position{};
        native_capture::copy(matrix.data(), item.slot + 8, sizeof(matrix));
        native_capture::copy(position.data(), item.slot + 0xb8, sizeof(position));
        if (nx::ld<float>(item.slot + 0xec) != 1 || !native_foreground::rigid(matrix) ||
            position != std::array<float, 3>{matrix[3], matrix[7], matrix[11]}) return;
        included.set(item.index);
        // A neutral authored atlas row until the item's seasonal or variant source is known.
        emit(mesh, matrix, 0.5f);
    });
    native_foreground::visit(source, [](uint16_t item) { return native_scene::tree_fruit(item) != nullptr; },
        [&](const auto& item) { fruit_placement(item, *native_scene::tree_fruit(item.id), true); }, 0x0c);
    const auto secondary_pool = nx::ld<U>(stack + 0x338);
    for (const auto pool : {source.pool, secondary_pool == source.pool ? U{} : secondary_pool}) {
        if (!pool) continue;
        const auto used = nx::ld<uint32_t>(pool + 0x46790);
        if (used > native_foreground::capacity) continue;
        for (uint32_t i = 0; i < used; ++i) {
            const auto slot = pool + 0x278 + 0x120 * i;
            const auto* produce = native_scene::harvested_produce_item(nx::ld<uint16_t>(slot));
            // The pickup reserves a render slot while the produce follows the hand. Zero scale hides it.
            if (!produce || nx::ld<uint32_t>(slot + 0xfc) == 4 || !(nx::ld<U>(slot + 0x108) & 0x200000u) ||
                !slot_model(slot, produce->model)) continue;
            Affine matrix{};
            native_capture::copy(matrix.data(), slot + 8, sizeof(matrix));
            if (!native_foreground::rigid(matrix) || !scale_held_item(slot, matrix)) continue;
            frame.items.push_back({produce->model, matrix, nullptr});
            ++frame.objects;
        }
    }
    visit_flowers(source, stack, [&](U slot, const ObjectMesh* mesh) {
        Affine matrix{};
        native_capture::copy(matrix.data(), slot + 8, sizeof(matrix));
        const auto grade = nx::ld<float>(slot + 0xe4);
        if (!native_foreground::rigid(matrix) || !(grade >= 0.f && grade <= 1.f)) return;
        native_flower_contact::apply_scale(slot, matrix);
        emit(mesh, matrix, grade);
    });
    if (winter_plants) {
        // Type-1 registrations carry the evaluated growth/yield model and the plot's authored grade inputs.
        native_foreground::visit(source, [](uint16_t) { return true; }, [&](const auto& item) {
            if (included.test(item.index)) return;
            RootedCropPlacement crop{};
            const auto slot = item.slot;
            native_capture::copy(crop.model.data(), slot + 0x4c, crop.model.size() - 1);
            const std::string_view name(crop.model.data());
            if (native_scene::rooted_crop_archive(name).empty() || name == native_scene::rooted_crop_soil) return;
            native_capture::copy(crop.matrix.data(), slot + 8, sizeof(crop.matrix));
            crop.palette = nx::ld<float>(slot + 0xdc);
            if (!native_foreground::rigid(crop.matrix) || !(crop.palette >= 0.f && crop.palette <= 1.f)) return;
            const auto flags = nx::ld<U>(slot + 0x108);
            const auto season = nx::ld<float>(slot + 0xe4);
            if ((flags & (U{1} << 22)) && season >= 0.f && season <= 1.f) crop.season = season;
            crop.soil = crop.matrix;
            if (nx::ld<int8_t>(slot + 0x11a) >= 0) {
                native_flower_contact::apply_scale(slot, crop.matrix);
                // PlantStep deforms the crop above the soil without deforming its mound.
                if (!(flags & (U{1} << 36))) crop.soil = crop.matrix;
            } else {
                const auto scale = nx::ld<float>(slot + 0xec);
                if (!(scale > 0.f && scale <= 4.f)) return;
                for (size_t row = 0; row < 3; ++row)
                    for (size_t axis = 0; axis < 3; ++axis) crop.matrix[row * 4 + axis] *= scale;
                crop.soil = crop.matrix;
            }
            included.set(item.index);
            ++frame.objects;
            frame.crops.push_back(crop);
        }, 0x48);
    }
#ifdef NX_LIVE_CROP_CATALOG
    if (!winter_plants) native_foreground::visit(source, [](uint16_t) { return true; }, [&](const auto& item) {
        auto mesh = std::lower_bound(std::begin(crop_meshes), std::end(crop_meshes), item.id,
                                     [](const CropMesh& entry, uint16_t key) { return entry.item < key; });
        if (mesh == std::end(crop_meshes) || mesh->item != item.id || included.test(item.index)) return;
        std::array<char, 32> name{};
        native_capture::copy(name.data(), item.slot + 0x4c, name.size());
        const std::string_view model(name.data(), std::ranges::find(name, '\0') - name.begin());
        while (mesh != std::end(crop_meshes) && mesh->item == item.id && mesh->model != model) ++mesh;
        if (mesh == std::end(crop_meshes) || mesh->item != item.id || mesh->model != model) return;
        Affine matrix{};
        native_capture::copy(matrix.data(), item.slot + 8, sizeof(matrix));
        const auto palette = nx::ld<float>(item.slot + 0xdc);
        if (!native_foreground::rigid(matrix) || !(palette >= 0.f && palette <= 1.f)) return;
        included.set(item.index);
        ++frame.objects;
        for (; mesh != std::end(crop_meshes) && mesh->item == item.id && mesh->model == model; ++mesh)
            append_section(mesh->mesh, matrix, mesh->graded ? palette : NATIVE_SCENE_LIVE_NO_FOLIAGE);
        if constexpr (crop_soil_mesh != UINT32_MAX) {
            // The soil under each rooted crop has its own authored seasonal ramp.
            const auto season = nx::ld<float>(item.slot + 0xe4);
            if (season >= 0.f && season <= 1.f) append_section(crop_soil_mesh, matrix, season);
        }
    }, 0x48);
#endif
    frame.conflict |= native_capture::frame() != id;
}

using ModelReference = std::optional<uint32_t>(*)(std::string_view);

inline size_t append(U id, std::vector<NativeSceneLiveInstance>& instances, std::vector<float>& grades,
                     ModelReference winter_reference = nullptr, ModelReference item_reference = nullptr,
                     ModelReference excavation_reference = nullptr, ModelReference crop_reference = nullptr) {
    std::lock_guard guard(lock);
    const auto& frame = frames[id % frames.size()];
    if (frame.id != id || frame.conflict || !frame.objects ||
        frame.instances.size() + instances.size() > NATIVE_SCENE_LIVE_MAX_INSTANCES) return 0;
    grades.resize(instances.size(), NATIVE_SCENE_LIVE_NO_FOLIAGE);
    grades.insert(grades.end(), frame.grades.begin(), frame.grades.end());
    instances.insert(instances.end(), frame.instances.begin(), frame.instances.end());
    for (const auto& item : frame.items) {
        if (instances.size() == NATIVE_SCENE_LIVE_MAX_INSTANCES) break;
        auto mesh = item_reference ? item_reference(item.model) : std::nullopt;
        if (!mesh && item.fallback) mesh = item.fallback->mesh;
        if (!mesh) continue;
        NativeSceneLiveInstance instance{*mesh, {1, 1, 1, 1}, {}};
        std::ranges::copy(item.matrix, instance.model);
        instances.push_back(instance);
        grades.push_back(NATIVE_SCENE_LIVE_NO_FOLIAGE);
    }
    if (excavation_reference) for (const auto& entry : frame.excavation) {
        if (instances.size() == NATIVE_SCENE_LIVE_MAX_INSTANCES) break;
        if (const auto mesh = excavation_reference(entry.model)) {
            NativeSceneLiveInstance instance{*mesh, {1, 1, 1, 1}, {}};
            std::ranges::copy(entry.matrix, instance.model);
            instances.push_back(instance);
            grades.push_back(NATIVE_SCENE_LIVE_NO_FOLIAGE);
        }
    }
    if (winter_reference) for (const auto& plant : winter_frames[id % frames.size()]) {
        if (instances.size() == NATIVE_SCENE_LIVE_MAX_INSTANCES) break;
        if (const auto mesh = winter_reference(plant.name.data())) {
            NativeSceneLiveInstance instance{*mesh, {1, 1, 1, 1}, {}};
            std::ranges::copy(plant.matrix, instance.model);
            instances.push_back(instance);
            grades.push_back(NATIVE_SCENE_LIVE_NO_FOLIAGE);
        }
    }
    if (crop_reference) {
        const auto place = [&](std::string_view model, const Affine& matrix, float grade) {
            if (instances.size() == NATIVE_SCENE_LIVE_MAX_INSTANCES) return;
            if (const auto mesh = crop_reference(model)) {
                NativeSceneLiveInstance instance{*mesh, {1, 1, 1, 1}, {}};
                std::ranges::copy(matrix, instance.model);
                instances.push_back(instance);
                grades.push_back(grade);
            }
        };
        for (const auto& crop : frame.crops) {
            place(crop.model.data(), crop.matrix, crop.palette);
            if (crop.season) place(native_scene::rooted_crop_soil, crop.soil, *crop.season);
        }
    }
    return frame.objects;
}
}
