#pragma once

#include <array>
#include <cstdint>
#include <string_view>

namespace native_scene::menu_icon {

inline constexpr uint32_t tag = 0x50000000, tag_mask = 0xf0000000;
enum class Family : uint8_t { recipe, cooking, pocket, gardening };

constexpr uint32_t key(std::string_view name, Family type) {
    uint32_t hash = (2166136261u ^ uint32_t(type)) * 16777619u;
    for (const char code : name) hash = (hash ^ uint8_t(code)) * 16777619u;
    return tag | (hash & ~tag_mask);
}

constexpr uint32_t archive_key(std::string_view archive) {
    constexpr std::array<std::string_view, 4> prefixes{
        "Layout_DIYRecipeIcon_", "Layout_CookingIcon_", "Layout_MenuIcon_", "Layout_GardeningIcon_"
    };
    for (uint8_t i = 0; i < prefixes.size(); ++i) {
        const auto prefix = prefixes[i];
        if (archive.starts_with(prefix) && archive.size() > prefix.size())
            return key(archive.substr(prefix.size()), static_cast<Family>(i));
    }
    return 0;
}

constexpr bool is_icon(uint32_t texture) {
    return (texture & tag_mask) == tag;
}

} // namespace native_scene::menu_icon
