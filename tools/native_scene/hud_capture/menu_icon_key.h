#pragma once

#include <array>
#include <cstdint>
#include <string_view>
#include <utility>

namespace native_scene::menu_icon {

inline constexpr uint32_t tag = 0x50000000, tag_mask = 0xf0000000;
// The furnishing seed keeps the original ROMFS icon selectors distinct.
enum class Family : uint8_t { recipe, cooking, pocket, gardening, furnishing = 5, bug, fish, sea_creature, daily_quest, wardrobe = 13 };

inline constexpr std::array critterpedia_prefixes{
    std::pair<std::string_view, Family>{"Layout_BookInsectIcon_", Family::bug},
    std::pair<std::string_view, Family>{"Layout_BookFishIcon_", Family::fish},
    std::pair<std::string_view, Family>{"Layout_BookDiveFishIcon_", Family::sea_creature},
};

constexpr bool is_critterpedia_archive(std::string_view archive) {
    for (const auto& [prefix, family] : critterpedia_prefixes)
        if (archive.starts_with(prefix) && archive.size() > prefix.size()) return true;
    return false;
}

constexpr uint32_t key(std::string_view name, Family type) {
    uint32_t hash = (2166136261u ^ uint32_t(type)) * 16777619u;
    for (const char code : name) hash = (hash ^ uint8_t(code)) * 16777619u;
    return tag | (hash & ~tag_mask);
}

constexpr uint32_t archive_key(std::string_view archive) {
    using Entry = std::pair<std::string_view, Family>;
    constexpr std::array prefixes{
        Entry{"Layout_DIYRecipeIcon_", Family::recipe}, Entry{"Layout_CookingIcon_", Family::cooking},
        Entry{"Layout_MenuIcon_", Family::pocket}, Entry{"Layout_GardeningIcon_", Family::gardening},
        Entry{"Layout_FtrIcon_", Family::furnishing}, Entry{"Layout_DailyQuestIcon_", Family::daily_quest},
        Entry{"Layout_ClosetIcon_", Family::wardrobe}
    };
    for (const auto& [prefix, family] : prefixes) {
        if (archive.starts_with(prefix) && archive.size() > prefix.size())
            return key(archive.substr(prefix.size()), family);
    }
    for (const auto& [prefix, family] : critterpedia_prefixes) {
        if (archive.starts_with(prefix) && archive.size() > prefix.size())
            return key(archive.substr(prefix.size()), family);
    }
    return 0;
}

constexpr bool is_icon(uint32_t texture) {
    return (texture & tag_mask) == tag;
}

} // namespace native_scene::menu_icon
