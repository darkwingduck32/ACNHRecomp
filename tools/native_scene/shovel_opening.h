#pragma once

#include <array>
#include <cstdint>
#include <string_view>

namespace native_scene::shovel_opening {

enum class Surface { clump, palette_clump, dust, stamp };

struct Model {
    uint64_t id;
    uint32_t index, indices;
    std::string_view name, shape;
};

inline constexpr Model ground_lump{0xbc4a12c0, 137, 420, "groundlump05", "pCylinder1__lambert1"};
inline constexpr Model dust_sphere{0xb9e49703, 91, 2160, "distsphere", "BiDistSphere__PrimitiveMap"};

struct Material {
    std::string_view name;
    uint32_t ordinal, slot, program;
    Surface surface;
    uint64_t albedo, normal, palette;
    const Model* model;
};

// Snow-covered sand and soil reuse the corresponding authored materials below.
inline constexpr std::array materials{
    Material{"Scp_DigGrass", 0x4eb, 0, 0x478, Surface::palette_clump, 0x54b789a9, 0xa9a61d07, 0xd6367880, &ground_lump},
    Material{"Scp_DigSand", 0x4ec, 0, 0x487, Surface::clump, 0x54b789a9, 0x75b790ff, UINT64_MAX, &ground_lump},
    Material{"Scp_DigSnow", 0x4ee, 0, 0x47e, Surface::clump, 0x54b789a9, 0xa9a61d07, UINT64_MAX, &ground_lump},
    Material{"Scp_DigSoil", 0x4ef, 0, 0x485, Surface::palette_clump, 0x54b789a9, 0x75b790ff, 0x66f66cb1, &ground_lump},
    Material{"Scp_DigGrass", 0x4eb, 1, 0x47a, Surface::dust, 0x1adbd3e7, UINT64_MAX, UINT64_MAX, &dust_sphere},
    Material{"Scp_DigStampGrass", 0x4f1, 0, 0x289, Surface::stamp, 0x1adbd3e7, UINT64_MAX, UINT64_MAX, nullptr},
};

struct Effect {
    uint32_t count;
    const Material* clump;
};

inline constexpr std::array effects{
    Effect{3, &materials[0]}, Effect{3, &materials[1]}, Effect{3, &materials[1]},
    Effect{3, &materials[2]}, Effect{3, &materials[3]}, Effect{3, &materials[2]},
    Effect{2, nullptr}, Effect{2, nullptr}, Effect{2, nullptr},
    Effect{2, nullptr}, Effect{2, nullptr}, Effect{2, nullptr},
    Effect{3, nullptr},
};

inline constexpr const Effect* find(uint32_t ordinal) {
    return ordinal >= 0x4eb && ordinal <= 0x4f7 ? &effects[ordinal - 0x4eb] : nullptr;
}

inline constexpr const Material* material(std::string_view name, uint32_t slot) {
    for (const auto& asset : materials)
        if (asset.name == name && asset.slot == slot) return &asset;
    return nullptr;
}

inline constexpr const Material* material(const Effect& effect, uint32_t program) {
    if (program == 0x47a || program == 0x479) return &materials[4];
    if (program == 0x289) return &materials[5];
    return effect.clump && effect.clump->program == program ? effect.clump : nullptr;
}

}
