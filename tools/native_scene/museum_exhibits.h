#pragma once

#include "field_model_names.h"

#include <string_view>
#include <utility>

namespace native_scene::museum_exhibits {

enum class Wing { none, fish, insects, fossils, art };

inline constexpr std::pair<std::string_view, std::string_view> aliases[]{
    {"FishPirarukuMuseum", "FishPirarukMuseum"},
    {"DiveFishDungenessCrab", "DiveFIshDungenessCrab"},
};

inline constexpr std::string_view model_for_archive(std::string_view archive) {
    for (const auto& [stored, model] : aliases)
        if (archive == stored) return model;
    return archive;
}

inline constexpr std::string_view archive_for_model(std::string_view model) {
    for (const auto& [archive, stored] : aliases)
        if (model == stored) return archive;
    return model;
}

inline constexpr Wing wing(std::string_view model) {
    model = archive_for_model(model);
    if ((model.starts_with("Fish") && model.size() > 4 && !model.starts_with("FishShadow")) ||
        (model.starts_with("DiveFish") && model.size() > 8 && !model.starts_with("DiveFishShadow")))
        return Wing::fish;
    if (wild_insect_model(model) || model == "InsectSeminonukegaraMuseum" ||
        model == "InsectFunkorogashiMuseum" || model == "InsectAriMuseum")
        return Wing::insects;
    if (model.starts_with("FtrFossil") && model.size() > 9 && model != "FtrFossilPoster")
        return Wing::fossils;
    if ((model.starts_with("FtrArt") || model.starts_with("FtrSculpture")) && !model.ends_with("Fake"))
        return Wing::art;
    return Wing::none;
}

inline constexpr bool belongs_in(std::string_view facility, std::string_view model) {
    const auto exhibit = wing(model);
    if (exhibit == Wing::fish) {
        // The authored FishInsect00 and FishInsect01 layouts also place freshwater exhibits in these rooms.
        if (facility == "IdrMuseumInsect_0")
            return model == "FishKoi" || model == "FishNishikigoi" || model == "FishMedaka" || model == "FishBeta";
        if (facility == "IdrMuseumInsect_1")
            return model == "FishNishikigoi" || model == "FishKaeru";
        return facility.starts_with("IdrMuseumFish_");
    }
    return (exhibit == Wing::insects && facility.starts_with("IdrMuseumInsect_")) ||
           (exhibit == Wing::fossils && facility.starts_with("IdrMuseumFossil_")) ||
           (exhibit == Wing::art && facility == "IdrMuseumArt_0");
}

}  // namespace native_scene::museum_exhibits
