#pragma once

#include "../animated_texture_binding.h"

#include <optional>

namespace native_scene {

// Called with live FMDL ownership and the admitted shape bit from the same evaluation.
// Texture identity comes from the validated current texture/view pair, then from its tiled bytes.
template<class Reader, class ActiveTexture, class Fingerprint>
std::optional<AnimatedTextureBinding> read_animated_texture_binding(const AnimatedTextureProfile& profile, uint64_t resource,
    uint64_t wrapper, bool admitted, const Reader& read, const ActiveTexture& active, const Fingerprint& fingerprint) {
    if (!resource || !wrapper || !admitted) return {};
    const auto load = [&](auto& value, uint64_t at) { return read(&value, at, sizeof(value)); };
    const auto name = [&](uint64_t at, std::string_view expected) {
        uint64_t pointer{};
        uint16_t size{};
        std::array<char, 64> buffer{};
        return load(pointer, at) && pointer && load(size, pointer) && size < buffer.size() &&
            size == expected.size() && read(buffer.data(), pointer + 2, size) &&
            std::string_view(buffer.data(), size) == expected;
    };
    uint64_t shapes{}, materials{}, owned{};
    uint16_t shapes_count{}, material_count{}, index{};
    uint32_t tag{};
    if (!load(owned, wrapper + 0xd8) || owned != resource || !load(tag, resource) || tag != 0x4c444d46 ||
        !name(resource + 8, profile.model) || !load(shapes_count, resource + 106) || shapes_count != profile.section_count ||
        !load(shapes, resource + 40) || !shapes || !load(material_count, resource + 108) ||
        material_count != profile.section_count ||
        !load(materials, wrapper + 0x120) || !materials) return {};
    const uint64_t shape = shapes + 96 * profile.shape;
    if (!load(tag, shape) || tag != 0x50485346 || !name(shape + 8, profile.section) ||
        !load(index, shape + 82) || index >= material_count) return {};
    const uint64_t evaluated = materials + uint64_t{index} * 0x80;
    uint64_t material{}, samplers{};
    uint8_t count{};
    if (!load(material, evaluated) || !material || !load(tag, material) || tag != 0x54414d46 ||
        !name(material + 8, profile.material) || !load(count, material + 157) || count != 4 ||
        !load(samplers, material + 72) || !samplers || !load(tag, samplers + 4) || tag != count ||
        !name(samplers + 32 + 16 * profile.sampler, profile.sampler_name())) return {};

    const auto texture = active(evaluated, profile.sampler);
    if (!texture) return {};
    const auto digest = fingerprint(texture);
    if (!digest || texture != active(evaluated, profile.sampler)) return {};
    return AnimatedTextureBinding{profile.shape, profile.sampler, digest};
}

} // namespace native_scene
