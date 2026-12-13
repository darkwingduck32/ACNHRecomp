#pragma once

#include <array>
#include <cstdint>
#include <string_view>

namespace native_scene {

enum class AnimatedTextureTarget : uint8_t { albedo, emission };

struct AnimatedTextureProfile {
    std::string_view model, section, material;
    uint32_t shape, section_count, sampler, size;
    uint64_t shader;
    AnimatedTextureTarget target;

    constexpr bool emission() const { return target == AnimatedTextureTarget::emission; }
    constexpr std::string_view sampler_name() const { return emission() ? "_emi0" : "_a0"; }
    constexpr std::string_view shader_sampler() const { return emission() ? "_e0" : "_a0"; }
};

// Only profiles matching both the original material program and the evaluated shape can swap a texture.
inline constexpr std::array animated_texture_profiles{
    AnimatedTextureProfile{"FtrArcadegameShooting", "Monitor_low__mMonitor", "mMonitor", 2, 3, 0, 192,
                           0xb8e6ff5c6e7e2fc6ull, AnimatedTextureTarget::albedo},
    AnimatedTextureProfile{"FtrArcadegameMahjong", "Monitor_low__mMonitor", "mMonitor", 2, 3, 0, 192,
                           0xb8e6ff5c6e7e2fc6ull, AnimatedTextureTarget::albedo},
    AnimatedTextureProfile{"FtrArcadegameFight", "Monitor_low__mMonitor", "mMonitor", 2, 3, 0, 192,
                           0xb8e6ff5c6e7e2fc6ull, AnimatedTextureTarget::albedo},
    AnimatedTextureProfile{"FtrLegoArcadegame", "Display_low__mMonitor", "mMonitor", 1, 3, 0, 192,
                           0xb8e6ff5c6e7e2fc6ull, AnimatedTextureTarget::albedo},
    AnimatedTextureProfile{"FtrCrosswalksignal", "Body1_low__mReBody", "mReBody", 0, 2, 2, 192,
                           0x5b7050953465d64dull, AnimatedTextureTarget::emission},
    AnimatedTextureProfile{"FtrServer", "Back00_low__mBody", "mBody", 0, 2, 2, 384,
                           0x5b7050953465d64dull, AnimatedTextureTarget::emission},
};

inline constexpr const AnimatedTextureProfile* animated_texture_profile(std::string_view model) {
    for (const auto& profile : animated_texture_profiles)
        if (model == profile.model) return &profile;
    return nullptr;
}

struct AnimatedTextureBinding {
    uint32_t shape;
    uint32_t sampler;
    uint64_t fingerprint;

    bool operator==(const AnimatedTextureBinding&) const = default;
};

inline constexpr bool valid_animated_texture_binding(std::string_view model, const AnimatedTextureBinding& binding) {
    const auto* profile = animated_texture_profile(model);
    return profile && binding.shape == profile->shape && binding.sampler == profile->sampler && binding.fingerprint;
}

} // namespace native_scene
