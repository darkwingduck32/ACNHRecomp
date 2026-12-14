#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <string_view>

namespace native_scene::museum_rooms {

inline constexpr auto shells = std::to_array<std::string_view>({
    "IdrMuseumArt_0",
    "IdrMuseumCafe00",
    "IdrMuseumEnt00",
    "IdrMuseumEnt01",
    "IdrMuseumEnt02",
    "IdrMuseumEnt03",
    "IdrMuseumFish_0",
    "IdrMuseumFish_1",
    "IdrMuseumFish_2",
    "IdrMuseumFossil_0",
    "IdrMuseumFossil_1",
    "IdrMuseumFossil_2",
    "IdrMuseumInsect_0",
    "IdrMuseumInsect_1",
    "IdrMuseumInsect_2",
});

struct Structure {
    std::string_view model;
    std::string_view archive;
};

// Structure names and archive names are independently authored in BFRES.
inline constexpr auto structures = std::to_array<Structure>({
    {"IdrMuseumArt0Culling00", "IdrMuseumArt_0"},
    {"IdrMuseumArt0Structure00", "IdrMuseumArt_0"},
    {"IdrMuseumArt0Structure01", "IdrMuseumArt_0"},
    {"IdrMuseumCafe00_0Structure00", "IdrMuseumCafe00"},
    {"IdrMuseumEnt01R0Structure00", "IdrMuseumEnt01"},
    {"IdrMuseumEnt02R0Structure00", "IdrMuseumEnt02"},
    {"IdrMuseumEnt03R0Structure00", "IdrMuseumEnt03"},
    {"IdrMuseumFish0Roof00", "IdrMuseumFish_0"},
    {"IdrMuseumFish0Structure00", "IdrMuseumFish_0"},
    {"IdrMuseumFish0Structure01", "IdrMuseumFish_0"},
    {"IdrMuseumFish1Culling00", "IdrMuseumFish_1"},
    {"IdrMuseumFish1Structure00", "IdrMuseumFish_1"},
    {"IdrMuseumFish1Structure01", "IdrMuseumFish_1"},
    {"IdrMuseumFish1Structure02", "IdrMuseumFish_1"},
    {"IdrMuseumFish2Culling00", "IdrMuseumFish_2"},
    {"IdrMuseumFish2Obj04", "IdrMuseumFish2Obj"},
    {"IdrMuseumFish2Obj06", "IdrMuseumFish2Obj"},
    {"IdrMuseumFish2Obj14", "IdrMuseumFish2Obj"},
    {"IdrMuseumFish2Obj15", "IdrMuseumFish2Obj"},
    {"IdrMuseumFish2Structure00", "IdrMuseumFish_2"},
    {"IdrMuseumFish2Structure01", "IdrMuseumFish_2"},
    {"IdrMuseumFish2Structure02", "IdrMuseumFish_2"},
    {"IdrMuseumFish2Structure03", "IdrMuseumFish_2"},
    {"IdrMuseumFossil0Structure00", "IdrMuseumFossil_0"},
    {"IdrMuseumFossil1Structure00", "IdrMuseumFossil_1"},
    {"IdrMuseumFossil2Structure00", "IdrMuseumFossil_2"},
    {"IdrMuseumFossil2Structure01", "IdrMuseumFossil_2"},
    {"IdrMuseumInsect0DV00", "IdrMuseumInsect_0"},
    {"IdrMuseumInsect0DV01", "IdrMuseumInsect_0"},
    {"IdrMuseumInsect0DV02", "IdrMuseumInsect_0"},
    {"IdrMuseumInsect0Obj00", "IdrMuseumInsect0Obj"},
    {"IdrMuseumInsect0Obj01", "IdrMuseumInsect0Obj"},
    {"IdrMuseumInsect0Obj02", "IdrMuseumInsect0Obj"},
    {"IdrMuseumInsect0Obj03", "IdrMuseumInsect0Obj"},
    {"IdrMuseumInsect0Obj04", "IdrMuseumInsect0Obj"},
    {"IdrMuseumInsect0Obj05", "IdrMuseumInsect0Obj"},
    {"IdrMuseumInsect0Obj06", "IdrMuseumInsect0Obj"},
    {"IdrMuseumInsect0Obj07", "IdrMuseumInsect0Obj"},
    {"IdrMuseumInsect0Obj08", "IdrMuseumInsect0Obj"},
    {"IdrMuseumInsect0Obj09", "IdrMuseumInsect0Obj"},
    {"IdrMuseumInsect0Obj10", "IdrMuseumInsect0Obj"},
    {"IdrMuseumInsect0Obj11", "IdrMuseumInsect0Obj"},
    {"IdrMuseumInsect0Obj12", "IdrMuseumInsect0Obj"},
    {"IdrMuseumInsect0Obj13", "IdrMuseumInsect0Obj"},
    {"IdrMuseumInsect0Obj14", "IdrMuseumInsect0Obj"},
    {"IdrMuseumInsect0Obj15", "IdrMuseumInsect0Obj"},
    {"IdrMuseumInsect0Obj17", "IdrMuseumInsect0Obj"},
    {"IdrMuseumInsect0Obj18", "IdrMuseumInsect0Obj"},
    {"IdrMuseumInsect0Obj19", "IdrMuseumInsect0Obj"},
    {"IdrMuseumInsect0Structure00", "IdrMuseumInsect_0"},
    {"IdrMuseumInsect0Structure01", "IdrMuseumInsect_0"},
    {"IdrMuseumInsect0Structure02", "IdrMuseumInsect_0"},
    {"IdrMuseumInsect0Structure03", "IdrMuseumInsect_0"},
    {"IdrMuseumInsect1Culling00", "IdrMuseumInsect_1"},
    {"IdrMuseumInsect1DV00", "IdrMuseumInsect_1"},
    {"IdrMuseumInsect2Culling00", "IdrMuseumInsect_2"},
    {"IdrMuseumInsect2DV00", "IdrMuseumInsect_2"},
    {"IdrMuseumInsect2Structure00", "IdrMuseumInsect_2"},
    {"IdrMuseumInsect2Structure01", "IdrMuseumInsect_2"},
    {"IdrMuseumInsect2Structure02", "IdrMuseumInsect_2"},
    {"IdrMuseumInsect2Structure03", "IdrMuseumInsect_2"},
});

struct Water {
    std::string_view model, archive;
    uint32_t shape_mask;
};

inline constexpr auto waters = std::to_array<Water>({
    {"IdrMuseumFish2Water00", "IdrMuseumFish_2", 0x19},
    {"IdrMuseumInsect0Water00", "IdrMuseumInsect_0", 0x02},
});

inline constexpr const Water* water(std::string_view model) {
    const auto found = std::ranges::find(waters, model, &Water::model);
    return found == waters.end() ? nullptr : &*found;
}

inline constexpr std::string_view shell(std::string_view model) {
    if (!model.starts_with("IdrMuseum")) return {};
    const auto found = std::ranges::find(shells, model);
    return found == shells.end() ? std::string_view{} : *found;
}

inline constexpr bool fossil_display(std::string_view model) {
    constexpr std::string_view prefix = "IdrObjMuseumFossil", group = "Fossil";
    constexpr std::array<size_t, 3> display_count{9, 54, 10};
    constexpr size_t suffix = prefix.size() + 1 + group.size();
    if (model.size() != suffix + 2 || !model.starts_with(prefix) ||
        model.substr(prefix.size() + 1, group.size()) != group) return false;
    const size_t room = static_cast<size_t>(model[prefix.size()] - '0');
    const size_t tens = static_cast<size_t>(model[suffix] - '0');
    const size_t ones = static_cast<size_t>(model[suffix + 1] - '0');
    return room < display_count.size() && tens < 10 && ones < 10 && 10 * tens + ones < display_count[room];
}

inline constexpr std::string_view archive(std::string_view model) {
    if (!model.starts_with("IdrMuseum")) return {};
    if (const auto found = shell(model); !found.empty()) return found;
    if (const auto* found = water(model)) return found->archive;
    const auto structure = std::ranges::find(structures, model, &Structure::model);
    return structure == structures.end() ? std::string_view{} : structure->archive;
}

}  // namespace native_scene::museum_rooms
