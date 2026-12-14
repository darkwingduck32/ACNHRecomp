#pragma once

#include <string_view>

namespace native_scene {

constexpr bool authored_umbrella(std::string_view resource) {
    return resource.starts_with("Umbrella") && resource.size() > std::string_view("Umbrella").size() &&
           resource != "UmbrellaStandardmydesign";
}

}  // namespace native_scene
