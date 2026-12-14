#pragma once

#include "house_capture/chimney_smoke.h"
#include "wisp_flame.h"

#include <array>
#include <cstdint>
#include <numbers>
#include <optional>
#include <string_view>

namespace native_scene::reaction_particles {

inline constexpr uint64_t no_binding = UINT64_MAX;
inline constexpr std::string_view sprite_model = "Mnp_Billboard";
inline constexpr std::string_view love_sparkle_model = "Mnp_LoveSparkle";
inline constexpr std::string_view festivale_paper = "Env_Paper";
inline constexpr uint32_t festivale_paper_ordinal = 36, festivale_paper_program = 0x381;
inline constexpr uint64_t festivale_paper_model = 0x7666a6d7, festivale_paper_texture = 0xfc076d46;
inline constexpr uint32_t festivale_paper_model_index = 8;
inline constexpr float radians_per_degree = std::numbers::pi_v<float> / 180.f;
inline constexpr float max_uv_sway_degrees = 10.f;

inline constexpr uint32_t fishing_drip_ordinal = 0xa7, fishing_bite_ordinal = 0xa9, fishing_large_catch_ordinal = 0xaa;
inline constexpr uint32_t fishing_normal_catch_ordinal = 0xab, fishing_nibble_ordinal = 0xac;
inline constexpr uint32_t fishing_small_catch_ordinal = 0xad, fishing_tiny_catch_ordinal = 0xae;
inline constexpr uint32_t fishing_fight_ordinal = 0xaf, fishing_cast_ordinal = 0xb0, fishing_wait_ordinal = 0xb1;

inline constexpr bool fishing_ordinal(uint32_t ordinal) {
    return ordinal == fishing_drip_ordinal || (ordinal >= fishing_bite_ordinal && ordinal <= fishing_wait_ordinal);
}

inline constexpr bool reaction_ordinal(uint32_t ordinal) {
    return ordinal >= 0x3a7 && ordinal <= 0x400;
}

enum class BillboardPattern : uint32_t { fixed = 0, lifetime = 0x10, clamped = 0x20, repeating = 0x40, birth = 0x80 };
enum class BillboardAlpha { multiply, subtract };
enum class TearMotion { held, falling };
enum class ScareLayer { aura, face_shade, face_strokes };
enum class FishingParticle { ring, splash, droplet };
enum class AngryLayer { cheek, steam_start, steam };
enum class ChillLayer { ribbon, wisp, leaf };
enum class OopsLayer { falling_star, rebounding_star, triangle };
enum class LoveLayer { glow, heart, sparkles };
enum class SleepBubble { outline, burst };

inline constexpr uint64_t chill_wisp_model = 0x7d396b92, chill_leaf_model = 0xb13ad306;
inline constexpr uint32_t chill_wisp_model_index = 110, chill_leaf_model_index = 111;

inline constexpr uint64_t chill_model(ChillLayer layer) {
    switch (layer) {
        case ChillLayer::ribbon: return no_binding;
        case ChillLayer::wisp: return chill_wisp_model;
        case ChillLayer::leaf: return chill_leaf_model;
    }
    return no_binding;
}

inline constexpr uint64_t angry_cheek_model = 0xc0f4a849;
inline constexpr uint32_t angry_cheek_model_index = 4;

inline constexpr uint32_t scare_aura_phases = 7, scare_stroke_phases = 8;
inline constexpr uint32_t scare_aura_mirrors = 4, scare_aura_materials = scare_aura_phases * scare_aura_mirrors;
inline constexpr uint32_t thought_cloud_phases = 8;

inline constexpr uint32_t tear_seed_bands = 2, tear_age_bands = 3;
inline constexpr float tear_age_step = 10.f / tear_age_bands;
inline constexpr uint32_t smoke_seed_bands = 4, smoke_age_bands = 7;
inline constexpr float smoke_age_step = 3.f;

struct TumblingSpark {
    float view_origin, uv_scale;
    uint32_t palette_colors{};
    bool random_tile{}, red_opacity{};
};

struct AuthoredBillboard {
    uint32_t program, cells, columns, rows, width, height, scale_keys, alpha_keys;
    BillboardPattern pattern{BillboardPattern::clamped};
    BillboardAlpha alpha{BillboardAlpha::multiply};
    bool mirror_u{};
    bool birth_roll{};
    uint32_t color_keys{};
    bool velocity_aligned_palette{};
    uint32_t sampling{0x0202};
    bool opacity_mask{};
    bool damped_motion{};
    float origin_y{};
    uint32_t uv_sway_keys{};
    bool random_roll{};
    bool mirror_birth_yaw{};
    bool tumbling_paper{};
    std::optional<TumblingSpark> tumbling_spark{};
    std::optional<TearMotion> tears{};
    bool layered_smoke{};
    bool repeat_texture{};
    std::optional<ScareLayer> scare{};
    float depth_offset{};
    bool thought_cloud{};

    std::optional<FishingParticle> fishing{};
    float fishing_surface_offset{};
    std::optional<AngryLayer> angry{};
    float origin_x{};
    uint32_t palette_pairs{};
    std::optional<ChillLayer> chill{};
    std::optional<OopsLayer> oops{};
    std::optional<LoveLayer> love{};
    std::optional<SleepBubble> sleep_bubble{};
    bool cheering_lines{};
    bool excited_sparkle{};

    constexpr uint32_t material_count() const {
        if (oops && *oops != OopsLayer::triangle) return 1;
        if (palette_pairs) return palette_pairs;
        if (thought_cloud) return thought_cloud_phases;
        if (scare == ScareLayer::aura) return scare_aura_materials;
        if (scare == ScareLayer::face_strokes) return scare_stroke_phases;
        if (layered_smoke) return smoke_seed_bands * smoke_age_bands;
        if (tears) return tear_seed_bands * (*tears == TearMotion::falling ? tear_age_bands : 1);
        return cells * (mirror_birth_yaw ? 2 : 1);
    }
};

struct Emitter {
    uint32_t material;
    uint64_t primitive, primary, secondary;
    uint64_t tertiary{no_binding};
    std::optional<AuthoredBillboard> authored_billboard{};
};

struct Effect {
    std::string_view name;
    uint32_t ordinal, material_count, emitter_count;
    std::array<Emitter, 8> emitters;
};

inline constexpr Emitter shock_line{.material = 0, .primitive = no_binding, .primary = 0xb408baaf,
                                    .secondary = 0x06ec2a36, .tertiary = 0xdf70f86d};

inline constexpr Emitter fishing_droplets(uint32_t material, uint32_t program, bool damped_motion) {
    return {.material = material, .primitive = no_binding, .primary = 0xb06714cf, .secondary = no_binding,
            .authored_billboard = AuthoredBillboard{
                .program = program, .cells = 1, .columns = 1, .rows = 1, .width = 64, .height = 64,
                .scale_keys = 2, .alpha_keys = 3, .pattern = BillboardPattern::fixed,
                .opacity_mask = true, .damped_motion = damped_motion, .fishing = FishingParticle::droplet}};
}

inline constexpr uint64_t fishing_ring_texture = 0x22358290, fishing_ring_noise = 0x2041f8bc;
inline constexpr uint64_t fishing_nibble_noise = 0x7d9a8421;

inline constexpr Emitter fishing_ring(uint32_t material, uint32_t program, uint64_t texture, uint32_t color_keys,
                                      float offset, uint64_t noise = fishing_ring_noise) {
    return {.material = material, .primitive = no_binding, .primary = texture, .secondary = noise,
            .authored_billboard = AuthoredBillboard{
                .program = program, .cells = 1, .columns = 1, .rows = 1, .width = 128, .height = 128,
                .scale_keys = 2, .alpha_keys = 4, .pattern = BillboardPattern::fixed, .color_keys = color_keys,
                .sampling = 0, .opacity_mask = true, .fishing = FishingParticle::ring, .fishing_surface_offset = offset}};
}

inline constexpr Emitter fishing_splash(uint32_t material, uint32_t program, uint32_t sampling = 0x0101) {
    return {.material = material, .primitive = no_binding, .primary = 0x7eaa7482, .secondary = 0x1be03f71,
            .authored_billboard = AuthoredBillboard{
                .program = program, .cells = 1, .columns = 1, .rows = 1, .width = 128, .height = 128,
                .scale_keys = 6, .alpha_keys = 3, .pattern = BillboardPattern::fixed,
                .sampling = sampling, .fishing = FishingParticle::splash}};
}

inline constexpr Emitter cheerful_note(uint32_t material, uint32_t program, uint64_t texture) {
    return {.material = material, .primitive = no_binding, .primary = texture, .secondary = no_binding,
            .authored_billboard = AuthoredBillboard{
                .program = program, .cells = 1, .columns = 1, .rows = 1, .width = 128, .height = 128,
                .scale_keys = 5, .alpha_keys = 4, .pattern = BillboardPattern::fixed, .birth_roll = true,
                .color_keys = 2, .damped_motion = true, .origin_y = 1.f, .uv_sway_keys = 2}};
}

inline constexpr Emitter flourish_circle(uint32_t program, uint32_t alpha_keys) {
    return {.material = 0, .primitive = no_binding, .primary = 0x26804de3, .secondary = no_binding,
            .authored_billboard = AuthoredBillboard{
                .program = program, .cells = 1, .columns = 1, .rows = 1, .width = 128, .height = 128,
                .scale_keys = 1, .alpha_keys = alpha_keys, .pattern = BillboardPattern::fixed,
                .birth_roll = true, .sampling = 0x0101, .opacity_mask = true, .damped_motion = true,
                .random_roll = true}};
}

inline constexpr Emitter flourish_star(uint32_t program) {
    return {.material = 1, .primitive = no_binding, .primary = 0x532763c0, .secondary = no_binding,
            .authored_billboard = AuthoredBillboard{
                .program = program, .cells = 9, .columns = 3, .rows = 3, .width = 192, .height = 192,
                .scale_keys = 2, .alpha_keys = 4, .birth_roll = true, .color_keys = 3, .damped_motion = true,
                .mirror_birth_yaw = true}};
}

inline constexpr Effect sorrow(std::string_view name, uint32_t ordinal, TearMotion motion) {
    const bool falling = motion == TearMotion::falling;
    const AuthoredBillboard profile{
        .program = falling ? 0x1c1u : 0x3c7u, .cells = 1, .columns = 1, .rows = 1, .width = 64, .height = 64,
        .scale_keys = falling ? 4u : 1u, .alpha_keys = falling ? 4u : 2u, .pattern = BillboardPattern::fixed,
        .sampling = 0, .damped_motion = true, .tears = motion};
    return {name, ordinal, profile.material_count(), 1, {{
        {.material = 0, .primitive = no_binding, .primary = 0x2041f8bc, .secondary = 0xf1bc8dea,
         .authored_billboard = profile},
    }}};
}

inline constexpr Effect face_shade(std::string_view name, uint32_t ordinal, float offset) {
    return {name, ordinal, 1 + scare_stroke_phases, 2, {{
        {.material = 0, .primitive = no_binding, .primary = 0x321eb708, .secondary = no_binding,
         .authored_billboard = AuthoredBillboard{
             .program = 0x523, .cells = 1, .columns = 1, .rows = 1, .width = 128, .height = 128,
             .scale_keys = 1, .alpha_keys = 4, .pattern = BillboardPattern::fixed, .opacity_mask = true,
             .scare = ScareLayer::face_shade, .depth_offset = offset}},
        {.material = 1, .primitive = no_binding, .primary = 0xdffd0bd5, .secondary = no_binding,
         .authored_billboard = AuthoredBillboard{
             .program = 0x460, .cells = 1, .columns = 1, .rows = 1, .width = 128, .height = 128,
             .scale_keys = 1, .alpha_keys = 2, .pattern = BillboardPattern::fixed, .color_keys = 4,
             .scare = ScareLayer::face_strokes, .depth_offset = offset}},
    }}};
}

inline constexpr Emitter thought_cloud(uint32_t material, bool mirror) {
    return {.material = material, .primitive = no_binding, .primary = 0x3a5de411, .secondary = 0x5437a3ac,
            .tertiary = 0x6590e1f2, .authored_billboard = AuthoredBillboard{
                .program = 0x2ff, .cells = 1, .columns = 1, .rows = 1, .width = 128, .height = 128,
                .scale_keys = 1, .alpha_keys = 8, .pattern = BillboardPattern::fixed, .mirror_u = mirror,
                .birth_roll = true, .color_keys = 3, .sampling = 0, .opacity_mask = true, .damped_motion = true,
                .depth_offset = 4.f, .thought_cloud = true}};
}

inline constexpr Emitter thought_ring(uint32_t program) {
    return {.material = thought_cloud_phases * 2, .primitive = no_binding, .primary = 0xb8b58200,
            .secondary = no_binding, .authored_billboard = AuthoredBillboard{
                .program = program, .cells = 1, .columns = 1, .rows = 1, .width = 32, .height = 32,
                .scale_keys = 1, .alpha_keys = 4, .pattern = BillboardPattern::fixed, .birth_roll = true,
                .sampling = 0, .opacity_mask = true, .damped_motion = true, .depth_offset = 4.f}};
}

inline constexpr Emitter angry_cheek{
    .material = 0, .primitive = no_binding, .primary = 0xf5ef3fbb, .secondary = no_binding,
    .authored_billboard = AuthoredBillboard{
        .program = 0x46b, .cells = 1, .columns = 1, .rows = 1, .width = 128, .height = 64,
        .scale_keys = 1, .alpha_keys = 4, .pattern = BillboardPattern::fixed,
        .opacity_mask = true, .depth_offset = 1.5f, .angry = AngryLayer::cheek}};

inline constexpr Emitter angry_steam_start{
    .material = 0, .primitive = no_binding, .primary = 0xdf148548, .secondary = 0x321eb708,
    .authored_billboard = AuthoredBillboard{
        .program = 0x311, .cells = 1, .columns = 1, .rows = 1, .width = 256, .height = 256,
        .scale_keys = 3, .alpha_keys = 2, .pattern = BillboardPattern::fixed, .birth_roll = true,
        .depth_offset = 2.f, .angry = AngryLayer::steam_start}};

inline constexpr Emitter angry_steam(uint32_t program, uint32_t scale_keys) {
    return {.material = 1, .primitive = no_binding, .primary = 0xb40c5c21, .secondary = 0xb689563d,
            .authored_billboard = AuthoredBillboard{
                .program = program, .cells = 4, .columns = 4, .rows = 1, .width = 256, .height = 64,
                .scale_keys = scale_keys, .alpha_keys = 3, .birth_roll = true, .sampling = 0,
                .random_roll = true, .depth_offset = 2.f, .angry = AngryLayer::steam}};
}

inline constexpr Emitter broken_heart_half(float origin) {
    return {.material = 14, .primitive = no_binding, .primary = 0x4eaa6702, .secondary = no_binding,
            .authored_billboard = AuthoredBillboard{
                .program = 0x23c, .cells = 2, .columns = 2, .rows = 1, .width = 512, .height = 256,
                .scale_keys = 4, .alpha_keys = 6, .birth_roll = true, .color_keys = 4, .origin_y = .5f,
                .depth_offset = 4.f, .origin_x = origin}};
}

inline constexpr Emitter broken_heart_splinter{
    .material = 12, .primitive = no_binding, .primary = no_binding, .secondary = 0xb66b2404,
    .authored_billboard = AuthoredBillboard{
        .program = 0x147, .cells = 1, .columns = 1, .rows = 1, .width = 32, .height = 32,
        .scale_keys = 1, .alpha_keys = 1, .pattern = BillboardPattern::fixed, .birth_roll = true,
        .color_keys = 2, .sampling = 0, .random_roll = true, .depth_offset = 4.f, .palette_pairs = 2}};

// Effect ordinals, textures and primitives from the 3.0.3 Park_Static archive.
// Multiple emitters can share the same uploaded material.
inline constexpr Emitter chill_ribbon{
    .material = 0, .primitive = no_binding, .primary = 0x5fb2175c, .secondary = 0x6bcf3719,
    .authored_billboard = AuthoredBillboard{
        .program = 0x2a5, .cells = 1, .columns = 1, .rows = 1, .width = 512, .height = 256,
        .scale_keys = 1, .alpha_keys = 2, .pattern = BillboardPattern::fixed, .birth_roll = true,
        .depth_offset = -4.f, .chill = ChillLayer::ribbon}};
inline constexpr Emitter chill_wisp{
    .material = 1, .primitive = no_binding, .primary = 0x0e76abb4, .secondary = 0x0e76abb4,
    .authored_billboard = AuthoredBillboard{
        .program = 0x58e, .cells = 1, .columns = 1, .rows = 1, .width = 128, .height = 128,
        .scale_keys = 1, .alpha_keys = 2, .pattern = BillboardPattern::fixed, .birth_roll = true,
        .depth_offset = -4.f, .chill = ChillLayer::wisp}};
inline constexpr Emitter chill_leaf{
    .material = 2, .primitive = no_binding, .primary = 0x030c7da6, .secondary = no_binding,
    .authored_billboard = AuthoredBillboard{
        .program = 0x428, .cells = 1, .columns = 1, .rows = 1, .width = 128, .height = 128,
        .scale_keys = 1, .alpha_keys = 4, .pattern = BillboardPattern::fixed, .color_keys = 2,
        .damped_motion = true, .depth_offset = 8.f, .chill = ChillLayer::leaf}};

inline constexpr Emitter oops_star(bool rebound) {
    return {.material = rebound ? 1u : 0u, .primitive = no_binding, .primary = 0x2041f8bc, .secondary = 0x98764cf7,
            .authored_billboard = AuthoredBillboard{
                .program = rebound ? 0x2acu : 0x340u, .cells = 9, .columns = 3, .rows = 3, .width = 128, .height = 128,
                .scale_keys = 1, .alpha_keys = rebound ? 2u : 1u, .pattern = BillboardPattern::repeating,
                .birth_roll = !rebound, .sampling = 0x0101, .damped_motion = rebound, .depth_offset = 13.f,
                .oops = rebound ? OopsLayer::rebounding_star : OopsLayer::falling_star}};
}

inline constexpr Emitter oops_triangle{
    .material = 2, .primitive = no_binding, .primary = 0x81bbf9e3, .secondary = no_binding,
    .authored_billboard = AuthoredBillboard{
        .program = 0x259, .cells = 2, .columns = 2, .rows = 1, .width = 256, .height = 256,
        .scale_keys = 1, .alpha_keys = 1, .birth_roll = true, .opacity_mask = true, .depth_offset = 4.f,
        .oops = OopsLayer::triangle}};

inline constexpr Emitter love_glow{
    .material = 0, .primitive = no_binding, .primary = 0x51416fb4, .secondary = 0x7f8e0df5,
    .authored_billboard = AuthoredBillboard{
        .program = 0x330, .cells = 1, .columns = 1, .rows = 1, .width = 256, .height = 256,
        .scale_keys = 5, .alpha_keys = 4, .pattern = BillboardPattern::fixed, .color_keys = 3,
        .sampling = 0x0101, .love = LoveLayer::glow}};

inline constexpr Emitter love_heart(bool release) {
    return {.material = release ? 10u : 1u, .primitive = no_binding, .primary = 0x36e5b999, .secondary = no_binding,
            .authored_billboard = AuthoredBillboard{
                .program = release ? 0x182u : 0x322u, .cells = 9, .columns = 3, .rows = 3,
                .width = 768, .height = 768, .scale_keys = release ? 1u : 4u, .alpha_keys = 2,
                .pattern = release ? BillboardPattern::clamped : BillboardPattern::lifetime,
                .color_keys = release ? 2u : 0u, .depth_offset = 4.f, .love = LoveLayer::heart}};
}

inline constexpr Emitter love_sparkles{
    .material = 19, .primitive = no_binding, .primary = 0x6bcf3719, .secondary = no_binding,
    .authored_billboard = AuthoredBillboard{
        .program = 0x24c, .cells = 1, .columns = 1, .rows = 1, .width = 256, .height = 256,
        .scale_keys = 3, .alpha_keys = 3, .pattern = BillboardPattern::fixed, .color_keys = 2,
        .opacity_mask = true, .damped_motion = true, .depth_offset = -4.f, .love = LoveLayer::sparkles}};

inline constexpr Emitter sleep_bubble(bool sleepy, SleepBubble layer) {
    const bool outline = layer == SleepBubble::outline;
    const uint32_t extent = outline ? 32u : 256u;
    return {.material = outline ? 0u : 1u, .primitive = no_binding, .primary = 0x2041f8bc,
            .secondary = outline ? 0xb8b58200u : 0x4ecb9efeu, .authored_billboard = AuthoredBillboard{
                .program = (outline ? 0x1ffu : 0x1fdu) + uint32_t(sleepy),
                .cells = 1, .columns = 1, .rows = 1, .width = extent, .height = extent,
                .scale_keys = sleepy ? 6u : 7u, .alpha_keys = outline ? 4u : 3u,
                .pattern = BillboardPattern::fixed, .birth_roll = true, .sampling = 0,
                .damped_motion = true, .random_roll = true, .depth_offset = 5.f,
                .origin_x = outline ? .3f : 0.f, .sleep_bubble = layer}};
}

inline constexpr Emitter cheering_line(bool outer) {
    return {.material = outer ? 3u : 0u, .primitive = no_binding,
            .primary = outer ? 0xa21749eau : 0x44bebe85u, .secondary = no_binding,
            .authored_billboard = AuthoredBillboard{
                .program = 0xcb, .cells = outer ? 6u : 3u, .columns = outer ? 4u : 3u, .rows = 1,
                .width = outer ? 400u : 300u, .height = 350, .scale_keys = 1, .alpha_keys = 1,
                .pattern = outer ? BillboardPattern::birth : BillboardPattern::clamped,
                .color_keys = 3, .opacity_mask = true, .damped_motion = true, .origin_y = 1.f,
                .cheering_lines = true}};
}

inline constexpr std::array effects{
    Effect{"Mnp_HappyFlower", 0x3c8, 1, 2, {{
        {.material = 0, .primitive = 0x5f6dcea5, .primary = 0x46d2fa70, .secondary = 0x2761784f,
         .tertiary = 0x32f803e8},
        {.material = 0, .primitive = 0x5f6dcea5, .primary = 0x46d2fa70, .secondary = 0x2761784f,
         .tertiary = 0x32f803e8},
    }}},
    Effect{"Mnp_HappyRipple", 0x3c9, 2, 4, {{
        {0, no_binding, 0x2041f8bc, 0x776da03e},
        {1, no_binding, 0x2041f8bc, 0x3a3f24bf},
        {0, no_binding, 0x2041f8bc, 0x776da03e},
        {1, no_binding, 0x2041f8bc, 0x3a3f24bf},
    }}},
    Effect{"Mnp_Aha", 0x3a9, 5, 1, {{
        {.material = 0, .primitive = no_binding, .primary = 0x91c290f3, .secondary = no_binding,
         .authored_billboard = AuthoredBillboard{0x33a, 5, 3, 2, 512, 341, 2, 2}},
    }}},
    Effect{"Mnp_Question", 0x3db, 12, 1, {{
        {.material = 0, .primitive = no_binding, .primary = 0xd7516ed1, .secondary = no_binding,
         .authored_billboard = AuthoredBillboard{0x152, 12, 3, 4, 576, 768, 1, 3}},
    }}},
    Effect{"Mnp_ExciterdL", 0x3c2, 1, 1, {{
        {.material = 0, .primitive = no_binding, .primary = 0xa56cf0dd, .secondary = no_binding,
         .authored_billboard = AuthoredBillboard{
             .program = 0x1eb, .cells = 1, .columns = 1, .rows = 1, .width = 128, .height = 128,
             .scale_keys = 4, .alpha_keys = 4, .pattern = BillboardPattern::fixed, .color_keys = 2,
             .sampling = 0x0101, .damped_motion = true, .depth_offset = 4.f, .excited_sparkle = true}},
    }}},
    Effect{"Mnp_Cheering", 0x3b6, 9, 4,
           {cheering_line(false), cheering_line(false), cheering_line(true), cheering_line(true)}},
    Effect{"Mnp_Cheering_side", 0x3b7, 9, 2, {cheering_line(false), cheering_line(true)}},
    Effect{"Mnp_IdeaBulb", 0x3cd, 5, 3, {{
        {.material = 3, .primitive = no_binding, .primary = 0xfc076d46, .secondary = no_binding,
         .authored_billboard = AuthoredBillboard{
             .program = 0xe7, .cells = 1, .columns = 1, .rows = 1, .width = 64, .height = 64,
             .scale_keys = 1, .alpha_keys = 1, .pattern = BillboardPattern::fixed, .velocity_aligned_palette = true}},
        {.material = 4, .primitive = no_binding, .primary = 0xfc076d46, .secondary = no_binding,
         .authored_billboard = AuthoredBillboard{
             .program = 0xd8, .cells = 1, .columns = 1, .rows = 1, .width = 64, .height = 64,
             .scale_keys = 1, .alpha_keys = 2, .pattern = BillboardPattern::fixed, .color_keys = 2,
             .velocity_aligned_palette = true}},
        {.material = 0, .primitive = no_binding, .primary = 0x221543be, .secondary = no_binding,
         .authored_billboard = AuthoredBillboard{
             .program = 0x23b, .cells = 3, .columns = 3, .rows = 1, .width = 576, .height = 192,
             .scale_keys = 3, .alpha_keys = 3, .color_keys = 2}},
    }}},
    Effect{"Mnp_Laugh", 0x3cf, 6, 2, {{
        {.material = 0, .primitive = no_binding, .primary = 0xe5d5c260, .secondary = no_binding,
         .authored_billboard = AuthoredBillboard{
             .program = 0x2c7, .cells = 3, .columns = 1, .rows = 3, .width = 128, .height = 225,
             .scale_keys = 1, .alpha_keys = 1, .pattern = BillboardPattern::repeating,
             .alpha = BillboardAlpha::subtract, .birth_roll = true}},
        {.material = 3, .primitive = no_binding, .primary = 0xe5d5c260, .secondary = no_binding,
         .authored_billboard = AuthoredBillboard{
             .program = 0x2d0, .cells = 3, .columns = 1, .rows = 3, .width = 128, .height = 225,
             .scale_keys = 1, .alpha_keys = 1, .pattern = BillboardPattern::repeating,
             .alpha = BillboardAlpha::subtract, .mirror_u = true, .birth_roll = true}},
    }}},
    Effect{"Mnp_ShockedL", 0x3ee, 1, 3, {{shock_line, shock_line, shock_line}}},
    Effect{"Mnp_ShockedR", 0x3ef, 1, 3, {{shock_line, shock_line, shock_line}}},
    Effect{"Mnp_SmugFace", 0x3f5, 6, 1, {{
        {.material = 0, .primitive = no_binding, .primary = 0xa56cf0e3, .secondary = no_binding,
         .authored_billboard = AuthoredBillboard{
             .program = 0x187, .cells = 6, .columns = 3, .rows = 2, .width = 384, .height = 256,
             .scale_keys = 1, .alpha_keys = 1, .color_keys = 2,
             .opacity_mask = true, .damped_motion = true}},
    }}},
    Effect{"Mnp_Sneeze", 0x3f6, 1, 1, {{
        {.material = 0, .primitive = no_binding, .primary = 0xf66d0985, .secondary = no_binding,
         .authored_billboard = AuthoredBillboard{
             .program = 0x288, .cells = 1, .columns = 1, .rows = 1, .width = 128, .height = 128,
             .scale_keys = 4, .alpha_keys = 4, .pattern = BillboardPattern::fixed,
             .sampling = 0x0101, .opacity_mask = true, .damped_motion = true}},
    }}},
    Effect{"Mnp_Cheerful", 0x3b5, 4, 4, {{
        cheerful_note(0, 0x181, 0xa3aa1c60), cheerful_note(1, 0x180, 0x0102a7c5),
        cheerful_note(2, 0x180, 0x465190fb), cheerful_note(3, 0x180, 0xe8f90596),
    }}},
    Effect{"Mnp_Dance", 0x3bf, 19, 8, {{
        flourish_circle(0x294, 5), flourish_circle(0x295, 4), flourish_circle(0x295, 4),
        flourish_star(0x23d), flourish_star(0x23d), flourish_star(0x23d), flourish_star(0x23d), flourish_star(0x23e),
    }}},
    Effect{"Mnp_Confetti", 0x3b9, 1, 1, {{
        {.material = 0, .primitive = no_binding, .primary = 0xfc076d46, .secondary = no_binding,
         .authored_billboard = AuthoredBillboard{
             .program = 0x382, .cells = 1, .columns = 1, .rows = 1, .width = 64, .height = 64,
             .scale_keys = 4, .alpha_keys = 2, .pattern = BillboardPattern::fixed,
             .opacity_mask = true, .damped_motion = true, .tumbling_paper = true}},
    }}},
    Effect{"Mnp_Praise", 0x3d9, 8, 4, {{
        {.material = 0, .primitive = no_binding, .primary = 0xa56cf0e3, .secondary = no_binding,
         .authored_billboard = AuthoredBillboard{
             .program = 0x176, .cells = 6, .columns = 3, .rows = 2, .width = 384, .height = 256,
             .scale_keys = 4, .alpha_keys = 3, .pattern = BillboardPattern::repeating, .color_keys = 4,
             .opacity_mask = true, .damped_motion = true,
             .tumbling_spark = TumblingSpark{1.7f, 1.3f, 3, true}}},
        {.material = 6, .primitive = no_binding, .primary = 0x591cdd12, .secondary = 0xa4b2e745,
         .authored_billboard = AuthoredBillboard{
             .program = 0x1f3, .cells = 1, .columns = 1, .rows = 1, .width = 64, .height = 64,
             .scale_keys = 4, .alpha_keys = 3, .pattern = BillboardPattern::fixed, .color_keys = 5,
             .opacity_mask = true, .damped_motion = true,
             .tumbling_spark = TumblingSpark{1.7f, 1.9f, 3}}},
        {.material = 7, .primitive = no_binding, .primary = 0xb07fef26, .secondary = no_binding,
         .authored_billboard = AuthoredBillboard{
             .program = 0x1f4, .cells = 1, .columns = 1, .rows = 1, .width = 128, .height = 128,
             .scale_keys = 4, .alpha_keys = 3, .pattern = BillboardPattern::fixed,
             .color_keys = 3, .sampling = 0, .damped_motion = true,
             .tumbling_spark = TumblingSpark{.view_origin = 1.7f, .uv_scale = .3f, .red_opacity = true}}},
        {.material = 0, .primitive = no_binding, .primary = 0xa56cf0e3, .secondary = no_binding,
         .authored_billboard = AuthoredBillboard{
             .program = 0x30, .cells = 6, .columns = 3, .rows = 2, .width = 384, .height = 256,
             .scale_keys = 4, .alpha_keys = 3, .pattern = BillboardPattern::repeating, .color_keys = 4,
             .opacity_mask = true, .damped_motion = true,
             .tumbling_spark = TumblingSpark{1.7f, 1.3f, 3, true}}},
    }}},
    sorrow("Mnp_Cry_DropL", 0x3bb, TearMotion::held),
    sorrow("Mnp_Cry_DropR", 0x3bc, TearMotion::held),
    sorrow("Mnp_CryL", 0x3bd, TearMotion::falling),
    sorrow("Mnp_CryR", 0x3be, TearMotion::falling),
    Effect{"Mnp_Sigh", 0x3f2, 1 + smoke_seed_bands * smoke_age_bands, 2, {{
        {.material = 0, .primitive = no_binding, .primary = 0x5f31cdce, .secondary = no_binding,
         .authored_billboard = AuthoredBillboard{
             .program = 0xce, .cells = 1, .columns = 1, .rows = 1, .width = 16, .height = 64,
             .scale_keys = 3, .alpha_keys = 3, .pattern = BillboardPattern::fixed,
             .sampling = 0, .opacity_mask = true, .damped_motion = true, .repeat_texture = true}},
        {.material = 1, .primitive = no_binding, .primary = 0x1adbd3ec, .secondary = 0xc659c527,
         .authored_billboard = AuthoredBillboard{
             .program = 0x1ad, .cells = 1, .columns = 1, .rows = 1, .width = 256, .height = 256,
             .scale_keys = 3, .alpha_keys = 2, .pattern = BillboardPattern::fixed,
             .damped_motion = true, .layered_smoke = true}},
    }}},
    Effect{"Mnp_AddScaring", 0x3a8, scare_aura_materials, 1, {{
        {.material = 0, .primitive = no_binding, .primary = 0x1adbd3eb, .secondary = 0x87bfc6dd, .tertiary = 0x6590e1f2,
         .authored_billboard = AuthoredBillboard{
             .program = 0x36, .cells = 1, .columns = 1, .rows = 1, .width = 128, .height = 128,
             .scale_keys = 4, .alpha_keys = 4, .pattern = BillboardPattern::fixed, .color_keys = 4,
             .sampling = 0x0101, .opacity_mask = true, .scare = ScareLayer::aura, .depth_offset = -4.f}},
    }}},
    face_shade("Mnp_Shem_Line", 0x3ec, 2.f),
    face_shade("Mnp_Shem_Line_Skk", 0x3ed, .2f),
    Effect{"Mnp_AbsentMind", 0x3a7, thought_cloud_phases * 2 + 1, 6, {{
        thought_cloud(0, false), thought_ring(0x30b), thought_ring(0x30b),
        thought_cloud(thought_cloud_phases, true), thought_ring(0x30c), thought_ring(0x30c),
    }}},
    Effect{"Mnp_BrokenHeart", 0x3b4, 16, 6, {{
        {.material = 0, .primitive = no_binding, .primary = 0x36e5b999, .secondary = no_binding,
         .authored_billboard = AuthoredBillboard{
             .program = 0x29d, .cells = 9, .columns = 3, .rows = 3, .width = 768, .height = 768,
             .scale_keys = 1, .alpha_keys = 1, .sampling = 0x0101, .repeat_texture = true, .depth_offset = 4.f}},
        {.material = 9, .primitive = no_binding, .primary = 0xa9081b6b, .secondary = no_binding,
         .authored_billboard = AuthoredBillboard{
             .program = 0x2c6, .cells = 3, .columns = 3, .rows = 1, .width = 768, .height = 256,
             .scale_keys = 1, .alpha_keys = 1, .sampling = 0x0101, .repeat_texture = true, .depth_offset = 4.f}},
        broken_heart_splinter, broken_heart_splinter, broken_heart_half(-.5f), broken_heart_half(.5f),
    }}},
    Effect{"Mnp_Chill", 0x3b8, 3, 6, {{
        chill_ribbon, chill_ribbon, chill_ribbon, chill_wisp, chill_wisp, chill_leaf,
    }}},
    Effect{"Mnp_Oops", 0x3d6, 4, 5, {{
        oops_star(false), oops_star(true), oops_triangle, oops_triangle, oops_triangle,
    }}},
    Effect{"Mnp_Love", 0x3d0, 20, 5, {{love_glow, love_heart(true), love_sparkles, love_sparkles, love_heart(false)}}},
    Effect{"Mnp_Sleepy", 0x3f4, 2, 4, {{sleep_bubble(true, SleepBubble::outline), sleep_bubble(true, SleepBubble::burst),
                                         sleep_bubble(true, SleepBubble::outline), sleep_bubble(true, SleepBubble::burst)}}},
    Effect{"Mnp_Sleep", 0x3f3, 2, 2, {{sleep_bubble(false, SleepBubble::outline), sleep_bubble(false, SleepBubble::burst)}}},
    Effect{"Mnp_Angry", 0x3aa, 1, 1, {{angry_cheek}}},
    Effect{"Mnp_AngrySmokeHigh", 0x3ab, 5, 4, {{
        angry_steam_start, angry_steam(0x31c, 3), angry_steam_start, angry_steam(0x31e, 3),
    }}},
    Effect{"Mnp_AngrySmokeLow", 0x3ac, 5, 2, {{angry_steam_start, angry_steam(0x31d, 5)}}},
    Effect{"Fish_FishPreHit", fishing_nibble_ordinal, 2, 2, {{
        fishing_ring(0, 0xa, fishing_ring_texture, 2, .2f, fishing_nibble_noise),
        fishing_ring(1, 0x7, fishing_ring_texture, 3, .2f, fishing_nibble_noise),
    }}},
    Effect{"Fish_FishHit", fishing_bite_ordinal, 2, 3, {{
        {}, fishing_splash(0, 0x59d), fishing_ring(1, 0xf0, fishing_ring_texture, 3, .3f),
    }}},
    Effect{"Fish_FishLarge", fishing_large_catch_ordinal, 1, 8, {{
        {}, {}, {}, {}, {}, {}, {}, fishing_droplets(0, 0x32b, false),
    }}},
    Effect{"Fish_FishNormally", fishing_normal_catch_ordinal, 2, 7, {{
        {}, {}, {}, {}, {}, fishing_splash(0, 0x503, 0x0201), fishing_droplets(1, 0x32b, false),
    }}},
    Effect{"Fish_FishSmall", fishing_small_catch_ordinal, 2, 5, {{
        {}, {}, {}, fishing_splash(0, 0x503, 0x0201), fishing_droplets(1, 0x32b, false),
    }}},
    Effect{"Fish_FishSSmall", fishing_tiny_catch_ordinal, 1, 4, {{
        {}, {}, {}, fishing_droplets(0, 0x32b, false),
    }}},
    Effect{"Fish_FloatFight", fishing_fight_ordinal, 3, 3, {{
        fishing_ring(0, 0x8, fishing_ring_texture, 3, .3f),
        fishing_splash(1, 0x4c9),
        fishing_droplets(2, 0x32a, false),
    }}},
    Effect{"Fish_FloatIn", fishing_cast_ordinal, 3, 3, {{
        fishing_ring(0, 0x9, fishing_ring_texture, 3, .3f),
        fishing_splash(1, 0x4ca),
        fishing_droplets(2, 0x32a, false),
    }}},
    Effect{"Fish_BackDripping", fishing_drip_ordinal, 1, 1, {{fishing_droplets(0, 0x206, true)}}},
    Effect{"Fish_FloatInWait", fishing_wait_ordinal, 1, 4, {{
        {}, {}, {}, fishing_ring(0, 0xb, 0x0a2be061, 4, .6f),
    }}},
};

inline constexpr uint32_t max_materials = [] {
    uint32_t count{};
    for (const auto& effect : effects)
        if (effect.material_count > count) count = effect.material_count;
    return count;
}();
static_assert(max_materials <= 32);

inline constexpr uint32_t materials(std::string_view name) {
    if (name == "Mnp_HappyFlowerLayered" || name == "Mnp_HappySparkle" || name == love_sparkle_model) return 1;
    if (name == "Mnp_HappyRippleWarped") return 2;
    if (name == chimney_smoke::name || name == festivale_paper || name == wisp_flame::model) return 1;
    for (const auto& effect : effects)
        if (effect.name == name) return effect.material_count;
    return 0;
}

}  // namespace native_scene::reaction_particles
