#pragma once

#include "model_capture/furniture_source.h"
#include "particle_material_motion.h"
#include "terrain_material/grass_scene.h"

#include <nx/runtime.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <span>
#include <vector>

namespace native_reaction_particles {

using Address = uint64_t;
using Attribute = std::array<float, 4>;
using Vector = std::array<float, 3>;
using native_scene::reaction_particles::AngryLayer;
using native_scene::reaction_particles::AuthoredBillboard;
using native_scene::reaction_particles::BillboardAlpha;
using native_scene::reaction_particles::BillboardPattern;
using native_scene::reaction_particles::ChillLayer;
using native_scene::reaction_particles::Effect;
using native_scene::reaction_particles::Emitter;
using native_scene::reaction_particles::effects;
using native_scene::reaction_particles::FishingParticle;
using native_scene::reaction_particles::fishing_ordinal;
using native_scene::reaction_particles::max_uv_sway_degrees;
using native_scene::reaction_particles::no_binding;
using native_scene::reaction_particles::OopsLayer;
using native_scene::reaction_particles::LoveLayer;
using native_scene::reaction_particles::radians_per_degree;
using native_scene::reaction_particles::reaction_ordinal;
using native_scene::reaction_particles::ScareLayer;
using native_scene::reaction_particles::scare_aura_mirrors;
using native_scene::reaction_particles::scare_aura_phases;
using native_scene::reaction_particles::smoke_age_bands;
using native_scene::reaction_particles::smoke_age_step;
using native_scene::reaction_particles::smoke_seed_bands;
using native_scene::reaction_particles::sprite_model;
using native_scene::reaction_particles::TearMotion;
using native_scene::reaction_particles::tear_age_bands;
using native_scene::reaction_particles::tear_age_step;
using native_scene::reaction_particles::tear_seed_bands;
inline constexpr size_t max_particles = 128, emitter_limit = 64;

struct ParticlePlacement {
    uint32_t mesh, effect, material;
    Attribute rgba;
    std::array<float, 12> model;
    Vector billboard_scale;
    float roll;
    bool billboard;
    bool view_aligned_model{};
    bool direction_aligned_model{};
    Vector billboard_direction{};
    Vector billboard_stretch{};
    float origin_y{}, uv_roll{}, origin_x{};
    std::optional<Vector> billboard_rotation;
    float view_offset{};
    float distance_limit{};
    float minimum_size_distance{};
    Address emitter_source{};
    std::optional<native_scene::ParticleMaterialParameters> material_motion;
};

inline std::mutex capture_lock;
inline uint64_t observed_frame = UINT64_MAX;
inline std::array<ParticlePlacement, max_particles> observed;
inline size_t observed_count{};

inline bool read(void* destination, Address source, size_t bytes) {
    SIZE_T copied{};
    return source && ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(source),
                                       destination, bytes, &copied) && copied == bytes;
}

inline bool read_attributes(Address emitter, size_t slot, std::span<Attribute> values) {
    return read(values.data(), nx::ld<Address>(emitter + slot), values.size_bytes());
}

struct BillboardCurve {
    std::array<Attribute, 8> keys;
    uint32_t count;

    Attribute evaluate(float progress) const {
        const auto active = std::span(keys).first(count);
        const auto next = std::ranges::find_if(active, [&](const auto& key) { return progress <= key[3]; });
        if (next == active.begin()) return active.front();
        if (next == active.end()) return active.back();
        const auto& previous = *(next - 1);
        const float t = (progress - previous[3]) / ((*next)[3] - previous[3]);
        return {std::lerp(previous[0], (*next)[0], t), std::lerp(previous[1], (*next)[1], t),
                std::lerp(previous[2], (*next)[2], t), progress};
    }
};

inline bool read_billboard_curve(Address address, BillboardCurve& curve, uint32_t count, uint32_t signed_components = 0) {
    if (!count || count > curve.keys.size()) return false;
    const auto keys = std::span(curve.keys).first(count);
    if (!read(keys.data(), address, keys.size_bytes())) return false;
    float previous_time = -1.f;
    for (const auto& key : keys) {
        if (key[3] <= previous_time || key[3] > 1.f || !std::ranges::all_of(key, [](float v) { return std::isfinite(v); }))
            return false;
        for (size_t lane = 0; lane < key.size(); ++lane)
            if (key[lane] < 0.f && !(signed_components & (1u << lane))) return false;
        previous_time = key[3];
    }
    curve.count = count;
    return true;
}

inline bool read_billboard_color(Address address, BillboardCurve& curve, uint32_t count) {
    if (count) return read_billboard_curve(address, curve, count);
    curve.count = 1;
    const auto color = std::span(curve.keys.front()).first<3>();
    return read(color.data(), address, color.size_bytes()) &&
           std::ranges::all_of(color, [](float value) { return std::isfinite(value) && value >= 0.f; });
}

struct DampedMotion {
    Vector acceleration;
    float drag, stretch;

    Vector displacement(const Attribute& velocity, float age) const {
        float velocity_time = age;
        float acceleration_time = .5f * age * age;
        if (drag != 1.f) {
            const float log_drag = std::log(drag);
            const float drag_delta = std::expm1(age * log_drag);
            velocity_time = -drag_delta / (1.f - drag);
            acceleration_time = (age - drag_delta / log_drag) / (1.f - drag);
        }
        return {std::fma(acceleration[0], acceleration_time, velocity[0] * velocity_time),
                std::fma(acceleration[1], acceleration_time, velocity[1] * velocity_time),
                std::fma(acceleration[2], acceleration_time, velocity[2] * velocity_time)};
    }
};

struct BillboardAngularMotion {
    std::array<Attribute, 3> angular;
    uint32_t flip_axes;

    Vector rotation(const Attribute& birth, const Attribute& seed, float age) const {
        const float drag = angular[1][3];
        const float time = drag == 1.f ? age : -std::expm1(age * std::log(drag)) / (1.f - drag);
        constexpr std::array<size_t, 3> other{1, 2, 0}, signs{2, 0, 1};
        Vector result{};
        for (size_t axis = 0; axis < 3; ++axis) {
            const auto rate = angular[1][axis] + (seed[axis] + seed[other[axis]] - 1.f) * angular[2][axis];
            const auto sign = (flip_axes & (0x10000u << axis)) && seed[signs[axis]] >= .5f ? -1.f : 1.f;
            result[axis] = (birth[axis] + rate * time) * sign + (seed[axis] - .5f) * angular[0][axis];
        }
        return result;
    }
};

inline std::optional<BillboardAngularMotion> read_billboard_angular_motion(Address resource, uint32_t flags) {
    BillboardAngularMotion motion{.flip_axes = flags & 0x70000};
    if (!read(motion.angular.data(), resource + 0x710, sizeof(motion.angular)) ||
        !(motion.angular[1][3] > 0.f && motion.angular[1][3] <= 1.f)) return std::nullopt;
    for (const auto& controls : motion.angular)
        if (!std::ranges::all_of(controls, [](float v) { return std::isfinite(v) && std::abs(v) <= 8.f; }))
            return std::nullopt;
    return motion;
}

struct BillboardPlayback {
    std::array<uint32_t, 32> tiles;
    uint32_t size;
    float ticks_per_tile;
    BillboardCurve scale_curve, alpha_curve, color_curve;
    BillboardCurve uv_sway;
    BillboardCurve opacity_curve;
    BillboardCurve star_mask_curve;
    float brightness, roll_variance;
    float color_duration{}, color_phase_randomness{};
    BillboardPattern pattern;
    std::optional<DampedMotion> motion;
    std::optional<BillboardAngularMotion> angular_motion;
    std::array<Attribute, 6> palette;
    uint32_t palette_count{};
    float paper_opacity{1.f};
    float thought_base{};
    bool random_tile{};
    std::array<uint32_t, 29> bubble_tiles{};
    float bubble_ticks_per_tile{};

    uint32_t tile(float age, float progress, float seed) const {
        if (pattern == BillboardPattern::fixed) return 0;
        if (pattern == BillboardPattern::lifetime)
            return tiles[std::min(uint32_t(progress * size), size - 1)];
        if (pattern == BillboardPattern::birth) {
            const float selection = seed * 7.345489978790283203125f;
            return tiles[std::min(uint32_t((selection - std::floor(selection)) * size), size - 1)];
        }
        const auto start = random_tile ? std::trunc((seed - std::floor(seed)) * float(size)) : 0.f;
        const auto tick = std::trunc(age * (1.f / ticks_per_tile)) + start;
        const auto slot = pattern == BillboardPattern::repeating ? uint32_t(std::fmod(tick, float(size))) :
                          uint32_t(std::min(tick, float(size - 1)));
        return tiles[slot];
    }

    uint32_t bubble_tile(float age) const {
        if (bubble_ticks_per_tile == 0.f) return 0;
        const auto index = static_cast<size_t>(std::min(age / bubble_ticks_per_tile, float(bubble_tiles.size() - 1)));
        return bubble_tiles[index];
    }

    std::array<float, 2> half_scale(float progress) const {
        const auto scale = scale_curve.evaluate(progress);
        // Stock generates unit-width quads. The native decoder's shared quads span two units.
        return {0.5f * scale[0], 0.5f * scale[1]};
    }

    float alpha(float progress) const {
        if (opacity_curve.count) return opacity_curve.evaluate(progress)[0];
        return alpha_curve.evaluate(progress)[0];
    }
};

inline std::optional<BillboardPlayback> read_billboard_playback(Address resource, const AuthoredBillboard& profile) {
    const auto& spark = profile.tumbling_spark;
    const bool random_tile = spark && spark->random_tile;
    const auto pattern = static_cast<uint32_t>(profile.pattern) | (random_tile ? 0x02000000u : 0u);
    // The randomized start flag has no effect when there is no tile sequence.
    const uint32_t pattern_modes = profile.pattern == BillboardPattern::fixed ? 0xf0u : 0x020000f0u;
    const auto flags = nx::ld<uint32_t>(resource + 0x50);
    const float color_duration = nx::ld<float>(resource + 0x80);
    if (nx::ld<uint32_t>(resource + 0x954) != profile.program ||
        (profile.angry == AngryLayer::cheek &&
         nx::ld<uint64_t>(resource + 0x910) != native_scene::reaction_particles::angry_cheek_model) ||
        (profile.chill && nx::ld<uint64_t>(resource + 0x910) != chill_model(*profile.chill)) ||
        (flags & pattern_modes) != pattern ||
        (random_tile && !(nx::ld<uint32_t>(resource + 0x54) & 1u)) ||
        (profile.pattern == BillboardPattern::birth && (nx::ld<uint32_t>(resource + 0x54) & 1u)) ||
        nx::ld<uint32_t>(resource + 0x60) != profile.color_keys ||
        nx::ld<uint32_t>(resource + 0x64) != profile.alpha_keys ||
        nx::ld<uint32_t>(resource + 0x70) != profile.scale_keys ||
        (profile.color_keys && color_duration != 0.f &&
         ((!profile.cheering_lines && profile.fishing != FishingParticle::ring) ||
          !(color_duration > 0.f && color_duration <= 3600.f))) ||
        nx::ld<float>(resource + 0x84) != 0.f || nx::ld<float>(resource + 0x90) != 0.f ||
        nx::ld<float>(resource + 0xd0) != profile.origin_x || nx::ld<float>(resource + 0xd4) != profile.origin_y ||
        nx::ld<float>(resource + 0xd8) != (spark ? spark->view_origin : profile.fishing_surface_offset) ||
        (profile.depth_offset != 0.f && nx::ld<float>(resource + 0xdc) != profile.depth_offset) ||
        nx::ld<float>(resource + 0x308) != float(profile.columns) ||
        nx::ld<float>(resource + 0x30c) != float(profile.rows)) return std::nullopt;
    BillboardPlayback result{};
    // The wait ripple and Cheering can use a color duration independent of particle lifetime.
    result.color_duration = profile.color_keys ? color_duration : 0.f;
    if (profile.cheering_lines && color_duration > 0.f) {
        result.color_phase_randomness = nx::ld<float>(resource + 0x94);
        if (!(result.color_phase_randomness >= 0.f && result.color_phase_randomness <= 1.f)) return std::nullopt;
    }
    if (profile.layered_smoke) {
        result.angular_motion = read_billboard_angular_motion(resource, flags);
        const auto keys = nx::ld<uint32_t>(resource + 0x6c);
        if (!result.angular_motion || nx::ld<float>(resource + 0x8c) != 0.f ||
            !read_billboard_curve(resource + 0x540, result.opacity_curve, keys) ||
            !std::ranges::all_of(std::span(result.opacity_curve.keys).first(keys),
                                 [](const Attribute& key) { return key[0] <= 1.f; })) return std::nullopt;
    } else if (profile.tumbling_paper || spark) {
        result.angular_motion = read_billboard_angular_motion(resource, flags);
        if (!result.angular_motion) return std::nullopt;
        result.palette_count = profile.tumbling_paper ? uint32_t(result.palette.size()) : spark->palette_colors;
        const auto colors = std::span(result.palette).first(result.palette_count);
        if (nx::ld<uint32_t>(resource + 0x68) != colors.size() ||
            (!colors.empty() && !read(colors.data(), resource + 0x4c0, colors.size_bytes()))) return std::nullopt;
        for (const auto& color : colors)
            if (color[3] != 0.f || !std::ranges::all_of(color, [](float v) { return v >= 0.f && v <= 1.f; }))
                return std::nullopt;
        if (profile.tumbling_paper) {
            result.paper_opacity = nx::ld<float>(resource + 0x54c);
            if (!(result.paper_opacity >= 0.f && result.paper_opacity <= 1.f)) return std::nullopt;
        }
    } else if (profile.chill == ChillLayer::leaf) {
        result.angular_motion = read_billboard_angular_motion(resource, flags);
        if (!result.angular_motion) return std::nullopt;
    }
    if (profile.oops && *profile.oops != OopsLayer::triangle) {
        const bool rebound = *profile.oops == OopsLayer::rebounding_star;
        if (nx::ld<uint32_t>(resource + 0x74) != (rebound ? 2u : 1u) ||
            !read_billboard_curve(resource + 0x680, result.star_mask_curve, rebound ? 2u : 1u, 1u) ||
            nx::ld<float>(resource + 0x540) != .02f) return std::nullopt;
        for (const auto& layer : std::span(result.star_mask_curve.keys).first(result.star_mask_curve.count))
            if (layer[0] != -.1f || layer[1] > .1f || layer[2] != .7f) return std::nullopt;
        if (rebound) {
            result.angular_motion = read_billboard_angular_motion(resource, flags);
            if (!result.angular_motion) return std::nullopt;
        }
    }
    if (profile.birth_roll) {
        // These camera-facing primitives only rotate around the view axis.
        std::array<Attribute, 3> angular_controls{};
        if ((flags & 0x70000) || !read(angular_controls.data(), resource + 0x710, sizeof(angular_controls)))
            return std::nullopt;
        if (profile.random_roll) {
            result.roll_variance = angular_controls[0][2];
            if (!(result.roll_variance >= 0.f && result.roll_variance <= 2.f * std::numbers::pi_v<float>))
                return std::nullopt;
            angular_controls[0][2] = 0.f;
        }
        if (std::ranges::any_of(angular_controls, [](const Attribute& controls) {
            return controls[0] != 0.f || controls[1] != 0.f || controls[2] != 0.f;
        })) return std::nullopt;
    }
    result.pattern = profile.pattern;
    result.random_tile = random_tile;
    if (profile.damped_motion) {
        Attribute gravity{};
        const float drag = nx::ld<float>(resource + 0xc0);
        const float stretch = nx::ld<float>(resource + 0x5f0);
        if (!read(gravity.data(), resource + 0xb0, sizeof(gravity)) ||
            !std::ranges::all_of(gravity, [](float value) { return std::isfinite(value); }) ||
            !(drag > 0.f && drag <= 1.f) || !(stretch >= 0.f && stretch <= (spark ? 3.f : 1.f))) return std::nullopt;
        result.motion = DampedMotion{{gravity[0] * gravity[3], gravity[1] * gravity[3], gravity[2] * gravity[3]},
                                    drag, spark ? 0.f : stretch};
    }
    if (profile.pattern != BillboardPattern::fixed) {
        Attribute pattern{};
        if (!read(pattern.data(), resource + 0x110, sizeof(pattern)) ||
            !(pattern[0] >= 1 && pattern[0] <= float(result.tiles.size()) && pattern[0] == std::trunc(pattern[0])) ||
            !(pattern[1] >= 1 && pattern[1] < float(INT32_MAX) && pattern[1] == std::trunc(pattern[1]))) return std::nullopt;
        result.size = uint32_t(pattern[0]);
        result.ticks_per_tile = pattern[1];
        if (!read(result.tiles.data(), resource + 0x120, result.size * sizeof(result.tiles.front())) ||
            !std::ranges::all_of(std::span(result.tiles).first(result.size),
                                [&](uint32_t tile) { return tile < profile.cells; })) return std::nullopt;
    }
    if (profile.sleep_bubble == native_scene::reaction_particles::SleepBubble::burst) {
        // The secondary texture has its own clamped sequence. The preceding two values are UV controls.
        const auto tile_count = nx::ld<float>(resource + 0x1a0);
        const auto span = nx::ld<float>(resource + 0x1a4);
        if ((flags & 0xf00u) != 0x200u || tile_count != float(result.bubble_tiles.size()) ||
            !(span >= 1.f && span <= 16.f) ||
            nx::ld<std::array<float, 2>>(resource + 0x358) != std::array{2.f, 2.f} ||
            !read(result.bubble_tiles.data(), resource + 0x1b0, sizeof(result.bubble_tiles)) ||
            !std::ranges::all_of(result.bubble_tiles, [](uint32_t tile) { return tile < 4; }))
            return std::nullopt;
        result.bubble_ticks_per_tile = span;
    }
    result.brightness = nx::ld<float>(resource + 0x3b0);
    if (!read_billboard_curve(resource + 0x600, result.scale_curve, profile.scale_keys, profile.chill == ChillLayer::leaf) ||
        !read_billboard_curve(resource + 0x440, result.alpha_curve, profile.alpha_keys)) return std::nullopt;
    if (profile.palette_pairs) {
        // These records are discrete colors indexed by one seed, rather than age keys.
        if (nx::ld<uint32_t>(resource + 0x68) != profile.palette_pairs) return std::nullopt;
        result.color_curve.keys[0] = {1.f, 1.f, 1.f, 0.f};
        result.color_curve.count = 1;
    } else if (!read_billboard_color(resource + (profile.sleep_bubble ? 0x9f0 : 0x3c0),
                                     result.color_curve, profile.color_keys)) {
        if (profile.love != LoveLayer::sparkles || nx::ld<float>(resource + 0x3cc) != 0.f ||
            nx::ld<float>(resource + 0x3dc) != 0.f ||
            !read_billboard_color(resource + 0x3d0, result.color_curve, 1)) return std::nullopt;
    }
    if (profile.excited_sparkle) {
        // VfxGeneralShader v01431 reads the first material lanes. The CPU
        // evaluated birth streams supply the independent per-particle values.
        result.scale_curve.count = 1;
        result.alpha_curve.count = 1;
        result.color_curve.count = 1;
    }
    if (profile.thought_cloud) {
        result.thought_base = result.color_curve.keys.front()[0];
        const auto base = result.thought_base;
        Vector secondary{};
        if (!(base > 0.f && base < 1.f) || result.brightness != 1.f ||
            !read(secondary.data(), resource + 0x4c0, sizeof(secondary)) || secondary != Vector{base, base, base} ||
            nx::ld<uint32_t>(resource + 0x6c) != 5 || nx::ld<float>(resource + 0x8c) != 0.f)
            return std::nullopt;
    }
    if (profile.tumbling_paper) {
        // Confetti's live burst writer reuses the first X lane for its spawn count.
        // The duplicated Y and Z lanes still carry the authored opacity controls.
        const auto active = std::span(result.alpha_curve.keys).first(result.alpha_curve.count);
        for (auto& key : active) {
            if (key[1] != key[2] || key[1] > 1.f) return std::nullopt;
            key[0] = key[1];
        }
    }
    if (profile.uv_sway_keys &&
        (nx::ld<uint32_t>(resource + 0x74) != profile.uv_sway_keys ||
         !read_billboard_curve(resource + 0x680, result.uv_sway, profile.uv_sway_keys) ||
         !std::ranges::all_of(std::span(result.uv_sway.keys).first(result.uv_sway.count),
                              [](const Attribute& key) { return key[1] <= max_uv_sway_degrees; }))) return std::nullopt;
    // The subtractive program shares the regular soft-depth pass when the game evaluates its threshold to zero.
    const float alpha_limit = (profile.fishing == FishingParticle::droplet || result.star_mask_curve.count) ? 5.f :
                              profile.alpha == BillboardAlpha::subtract ? 0.f : 1.f;
    if (!std::ranges::all_of(std::span(result.alpha_curve.keys).first(result.alpha_curve.count),
                             [&](const Attribute& key) { return key[0] <= alpha_limit; }) ||
        !std::isfinite(result.brightness) || result.brightness < 0.f) return std::nullopt;
    return result;
}

struct BillboardFrame {
    float age, alpha;
    Vector scale;
    Vector rgb;
    float subframe{};
    std::optional<std::array<Attribute, 3>> projection_axes;
    std::optional<std::array<Attribute, 3>> local_basis;
    float emitter_alpha{1.f};
    float particle_alpha{1.f};
};

inline std::optional<BillboardFrame> read_billboard_frame(Address emitter, Address resource,
                                                          const AuthoredBillboard& profile) {
    // main+0x227be8 writes the active dynamic uniform buffer during emitter evaluation.
    const auto index = nx::ld<uint32_t>(emitter + 0x30);
    if (index >= 3) return std::nullopt;
    const auto buffer = nx::ld<Address>(emitter + 0x750 + sizeof(Address) * index);
    std::array<Attribute, 4> dynamic{};
    if (!read(dynamic.data(), buffer, sizeof(dynamic))) return std::nullopt;
    float particle_alpha = dynamic[0][3];
    if (profile.layered_smoke) {
        if (dynamic[0][3] != 1.f || dynamic[1] != Attribute{1.f, 1.f, 1.f, 1.f}) return std::nullopt;
        particle_alpha = dynamic[1][3];
    } else if (profile.alpha == BillboardAlpha::subtract) {
        const float multiplier = nx::ld<float>(resource + 0x540);
        if (!(multiplier >= 0.f && multiplier <= 1.f) || !(dynamic[1][3] >= 0.f && dynamic[1][3] <= 1.f))
            return std::nullopt;
        particle_alpha = multiplier * dynamic[1][3];
    }
    const float emitter_alpha = dynamic[3][0];
    const float age = dynamic[2][0], scale_x = dynamic[3][1], scale_y = dynamic[3][2];
    if (!std::isfinite(age) || !(particle_alpha >= 0.f && particle_alpha <= 1.f) ||
        !(emitter_alpha >= 0.f && emitter_alpha <= 1.f) ||
        !std::isfinite(scale_x) || scale_x < 0.f || !std::isfinite(scale_y) || scale_y < 0.f) return std::nullopt;
    const Vector rgb{dynamic[0][0], dynamic[0][1], dynamic[0][2]};
    if (!std::ranges::all_of(rgb, [](float v) { return std::isfinite(v) && v >= 0.f; })) return std::nullopt;
    if (profile.chill && *profile.chill != ChillLayer::leaf &&
        (rgb != Vector{1.f, 1.f, 1.f} || dynamic[1][3] != 1.f || nx::ld<float>(resource + 0x540) != 1.f))
        return std::nullopt;
    if (profile.oops && *profile.oops != OopsLayer::triangle &&
        (rgb != Vector{1.f, 1.f, 1.f} || dynamic[1] != Attribute{1.f, 1.f, 1.f, 1.f} ||
         nx::ld<Vector>(resource + 0x3c0) != nx::ld<Vector>(resource + 0x9f0) ||
         nx::ld<Vector>(resource + 0x4c0) != nx::ld<Vector>(resource + 0xa00))) return std::nullopt;
    if (profile.love == LoveLayer::glow &&
        (rgb != Vector{1.f, 1.f, 1.f} || dynamic[1] != Attribute{1.f, 1.f, 1.f, 1.f})) return std::nullopt;
    if (profile.velocity_aligned_palette &&
        (rgb != Vector{1.f, 1.f, 1.f} || dynamic[1] != Attribute{1.f, 1.f, 1.f, 1.f} ||
         nx::ld<float>(resource + 0x3b0) != 1.f)) return std::nullopt;
    if (profile.thought_cloud && dynamic[1] != Attribute{1.f, 1.f, 1.f, 1.f}) return std::nullopt;
    if (profile.palette_pairs && !std::ranges::equal(std::span(dynamic[1]).first<3>(), rgb)) return std::nullopt;
    if (profile.angry == AngryLayer::steam) {
        Vector live{}, authored{};
        if (!read(live.data(), resource + 0x4c0, sizeof(live)) ||
            !read(authored.data(), resource + 0xa00, sizeof(authored)) || live != authored ||
            !std::ranges::all_of(std::span(dynamic[1]).first<3>(), [](float v) { return v == 1.f; }))
            return std::nullopt;
    }
    const float scale_z = dynamic[3][3];
    std::optional<std::array<Attribute, 3>> projection_axes;
    if (profile.angry == AngryLayer::cheek) {
        // The stock semicircle uses the evaluated axes from the particle's second transform.
        auto& axes = projection_axes.emplace();
        if (!std::isfinite(scale_z) || scale_z < 0.f || !read(axes.data(), buffer + 0x80, sizeof(axes)))
            return std::nullopt;
        const Vector lengths{std::hypot(axes[0][0], axes[0][1], axes[0][2]),
                             std::hypot(axes[1][0], axes[1][1], axes[1][2]),
                             std::hypot(axes[2][0], axes[2][1], axes[2][2])};
        if (!std::ranges::all_of(lengths, [](float length) { return std::isfinite(length) && length > 0.f; }))
            return std::nullopt;
        for (auto& row : axes)
            for (size_t column = 0; column < lengths.size(); ++column)
                row[column] /= lengths[column];
    }
    std::optional<std::array<Attribute, 3>> local_basis;
    if (profile.chill || profile.oops || profile.love || profile.sleep_bubble || profile.excited_sparkle) {
        // These programs apply the current local emitter rows to their live birth positions.
        auto& rows = local_basis.emplace();
        if (!read(rows.data(), buffer + 0x40, sizeof(rows))) return std::nullopt;
    }
    const float subframe = dynamic[2][3];
    if (profile.damped_motion && !(subframe >= 0.f && subframe <= 1.f)) return std::nullopt;
    return BillboardFrame{age, particle_alpha * emitter_alpha, {scale_x, scale_y, scale_z}, rgb, subframe,
                          projection_axes, local_basis, emitter_alpha, particle_alpha};
}

inline uint64_t sprite_texture(Address emitter) {
    const auto resource = nx::ld<Address>(emitter + 0xa0);
    if (!resource || nx::ld<uint64_t>(resource + 0x8c0) != no_binding ||
        nx::ld<uint64_t>(resource + 0xa60) != no_binding || nx::ld<uint64_t>(resource + 0xa80) != no_binding) return 0;
    const auto sampling = nx::ld<uint32_t>(resource + 0xa48);
    if ((sampling != 0 && sampling != 0x0101 && sampling != 0x0202) ||
        nx::ld<uint64_t>(resource + 0xa50) || nx::ld<uint64_t>(resource + 0xa58)) return 0;
    // The standard one-map shader uses a zeroed custom material block.
    std::array<uint8_t, 0x24> material_flags{};
    if (!read(material_flags.data(), resource + 0xaa0, material_flags.size()) ||
        std::ranges::any_of(material_flags, [](uint8_t flag) { return flag != 0; })) return 0;
    const auto texture = nx::ld<uint64_t>(resource + 0xa40);
    return texture == no_binding ? 0 : texture;
}

inline bool joy_sparkle_resource(Address resource) {
    return resource && nx::ld<uint32_t>(resource + 0x954) == 0x18a &&
           nx::ld<uint64_t>(resource + 0x8c0) == no_binding &&
           nx::ld<uint64_t>(resource + 0xa40) == 0x6bcf3719 &&
           nx::ld<uint64_t>(resource + 0xa60) == no_binding && nx::ld<uint64_t>(resource + 0xa80) == no_binding;
}

inline bool read_particle_uv_offsets(Address emitter, std::span<Attribute> values) {
    // NwFX custom slot 0 is copied to stage-0 storage binding 1 after the evaluator (main+0x21ee2c).
    return (nx::ld<uint8_t>(emitter + 0x8bc) & 1) && nx::ld<uint32_t>(emitter + 0x8b8) == 2 &&
           nx::ld<uint64_t>(emitter + 0x8c0) >= values.size_bytes() &&
           read(values.data(), nx::ld<Address>(emitter + 0x8b0), values.size_bytes());
}

inline std::optional<size_t> sample_joy_sparkles(Address emitter, Address resource, uint32_t effect,
                                                 std::span<ParticlePlacement> output) {
    const auto count = std::min({size_t(nx::ld<uint32_t>(emitter + 0x28)), output.size(), emitter_limit});
    const auto active = nx::ld<uint32_t>(emitter + 0x30);
    const auto palette_count = nx::ld<uint32_t>(resource + 0x60);
    const auto flags = nx::ld<uint32_t>(resource + 0x50);
    // v01442 uses lifetime phases and one full texture cell on both emitters.
    if (!count || active >= 3 || palette_count < 2 || palette_count > 3 ||
        flags != 0x20000001 || nx::ld<uint32_t>(resource + 0x64) != 4 ||
        nx::ld<uint32_t>(resource + 0x70) != 3 || nx::ld<float>(resource + 0x84) != 0.f ||
        nx::ld<float>(resource + 0x90) != 0.f || nx::ld<std::array<float, 2>>(resource + 0xd0) != std::array{0.f, 0.f} ||
        nx::ld<Attribute>(resource + 0x300) != Attribute{1.f, 1.f, 1.f, 1.f}) return {};

    const auto buffer = nx::ld<Address>(emitter + 0x750 + sizeof(Address) * active);
    const auto drag = nx::ld<float>(resource + 0xc0);
    const auto brightness = nx::ld<float>(resource + 0x3b0);
    std::array<Attribute, 4> dynamic{};
    std::array<Attribute, 3> palette{};
    Attribute gravity{};
    BillboardCurve alpha, scale;
    const auto angular = read_billboard_angular_motion(resource, flags);
    if (!read(dynamic.data(), buffer, sizeof(dynamic)) || !std::isfinite(dynamic[2][0]) ||
        !(dynamic[2][3] >= 0.f && dynamic[2][3] <= 1.f) ||
        !(dynamic[0][3] >= 0.f && dynamic[0][3] <= 1.f) || !(dynamic[3][0] >= 0.f && dynamic[3][0] <= 1.f) ||
        !(drag > 0.f && drag <= 1.f) || !(brightness >= 0.f && std::isfinite(brightness)) || !angular ||
        !read(gravity.data(), resource + 0xb0, sizeof(gravity)) ||
        !read(palette.data(), resource + 0x3c0, palette_count * sizeof(Attribute)) ||
        !read_billboard_curve(resource + 0x440, alpha, 4) || !read_billboard_curve(resource + 0x600, scale, 3) ||
        !std::ranges::all_of(std::span(alpha.keys).first<4>(), [](const auto& key) { return key[0] <= 1.f; })) return {};
    const DampedMotion motion{{gravity[0] * gravity[3], gravity[1] * gravity[3], gravity[2] * gravity[3]}, drag, 0.f};

    std::array<Attribute, emitter_limit> position, velocity, size, seed, rotation, row_x, row_y, row_z, custom_uv;
    // The evaluator and draw streams agree throughout the live Joy witness. Read the evaluator's births.
    if (!read_attributes(emitter, 0x1d0, {position.data(), count}) ||
        !read_attributes(emitter, 0x1d8, {velocity.data(), count}) ||
        !read_attributes(emitter, 0x1e8, {size.data(), count}) ||
        !read_attributes(emitter, 0x1f0, {seed.data(), count}) ||
        !read_attributes(emitter, 0x1f8, {rotation.data(), count}) ||
        !read_attributes(emitter, 0x108, {row_x.data(), count}) ||
        !read_attributes(emitter, 0x110, {row_y.data(), count}) ||
        !read_attributes(emitter, 0x118, {row_z.data(), count}) ||
        !read_particle_uv_offsets(emitter, {custom_uv.data(), count})) return {};

    static const auto mesh = native_furniture_source::reaction_reference("Mnp_HappySparkle", 0);
    if (!mesh) return {};
    size_t accepted{};
    for (size_t i = 0; i < count; ++i) {
        const float lifetime = std::trunc(position[i][3]);
        const float elapsed = dynamic[2][0] - velocity[i][3];
        if (!std::isfinite(lifetime) || !(elapsed >= 0.f && elapsed < lifetime) ||
            !std::ranges::all_of(seed[i], [](float value) { return value >= 0.f && value < 1.f; })) continue;
        const float phase = elapsed / lifetime;
        const auto& color = palette[uint32_t(seed[i][0] * palette_count)];
        const auto growth = scale.evaluate(phase);
        ParticlePlacement particle{.mesh = *mesh, .effect = effect, .material = UINT32_MAX, .billboard = true};
        for (size_t channel = 0; channel < 3; ++channel)
            particle.rgba[channel] = color[channel] * dynamic[0][channel] * brightness;
        particle.rgba[3] = 1.f;
        const float u_offset = nx::ld<float>(resource + 0x2e0) * custom_uv[i][0];
        if (!std::isfinite(u_offset)) continue;
        auto& shading = particle.material_motion.emplace();
        shading.primary_uv[2] = u_offset;
        shading.opacity = {1.f, 0.f, alpha.evaluate(phase)[0] * dynamic[0][3], dynamic[3][0]};
        particle.billboard_scale = {0.5f * growth[0] * size[i][0] * dynamic[3][1],
                                    0.5f * growth[1] * size[i][1] * dynamic[3][2], 1.f};
        particle.billboard_rotation = angular->rotation(rotation[i], seed[i], elapsed);
        const auto offset = motion.displacement(velocity[i], elapsed + dynamic[2][3]);
        const auto rows = std::array{row_x[i], row_y[i], row_z[i]};
        for (size_t row = 0; row < rows.size(); ++row) {
            auto& center = particle.model[4 * row + 3];
            center = rows[row][3];
            for (size_t axis = 0; axis < 3; ++axis)
                center += rows[row][axis] * std::fma(offset[axis], size[i][3], position[i][axis]);
        }
        const auto finite = [](float value) { return std::isfinite(value) && std::abs(value) < 100000.f; };
        if (std::ranges::all_of(particle.model, finite) && std::ranges::all_of(particle.rgba, finite) &&
            std::ranges::all_of(particle.billboard_scale, finite) &&
            std::ranges::all_of(*particle.billboard_rotation, finite)) output[accepted++] = particle;
    }
    return accepted;
}

struct JoyLayerFrame {
    bool flower;
    uint32_t mesh;
    std::array<Attribute, 4> dynamic;
    BillboardCurve scale, pigment, threshold, opacity, texture_mix;
    Attribute primary_scale, secondary_scale, mask_scale;
    Attribute primary_atlas, secondary_atlas, mask_atlas;
    std::array<uint32_t, 4> primary_tiles{}, secondary_tiles{};
    std::array<Attribute, emitter_limit> uv;
    DampedMotion motion;
    BillboardAngularMotion angular;
    float brightness{}, scroll_u{}, mask_rotation{}, warp_u{}, warp_v{};
};

inline std::optional<JoyLayerFrame> read_joy_layer(Address emitter, Address resource, const Emitter& binding,
                                                   uint32_t effect, size_t count) {
    const auto program = nx::ld<uint32_t>(resource + 0x954);
    const bool flower = effect == 0 && program == 0x17d;
    const bool ripple = effect == 1 && (program == 0x46 || program == 0x47 || program == 0x49);
    if (!flower && !ripple) return {};
    JoyLayerFrame joy{.flower = flower};
    const auto active = nx::ld<uint32_t>(emitter + 0x30);
    const auto flags = nx::ld<uint32_t>(resource + 0x50);
    const auto scale_keys = nx::ld<uint32_t>(resource + 0x70);
    const auto mix_keys = nx::ld<uint32_t>(resource + 0x74);
    if (active >= 3 || flags != (flower ? 0x40881u : 1u) ||
        nx::ld<uint32_t>(resource + 0x64) != 3 || nx::ld<uint32_t>(resource + 0x6c) != (flower ? 2u : 3u) ||
        nx::ld<float>(resource + 0x84) != 0.f || nx::ld<float>(resource + 0x8c) != 0.f ||
        nx::ld<float>(resource + 0x90) != 0.f || nx::ld<float>(resource + 0x5e8) != 0.f ||
        nx::ld<float>(resource + 0x5f4) != 1.f ||
        !read_billboard_curve(resource + 0x600, joy.scale, scale_keys) ||
        !read_billboard_curve(resource + 0x440, joy.threshold, 3) ||
        !read_billboard_curve(resource + 0x540, joy.opacity, flower ? 2u : 1u) ||
        !read_billboard_curve(resource + 0x680, joy.texture_mix, mix_keys) ||
        !read_particle_uv_offsets(emitter, {joy.uv.data(), count})) return {};

    const auto buffer = nx::ld<Address>(emitter + 0x750 + sizeof(Address) * active);
    const auto angular = read_billboard_angular_motion(resource, flags);
    const auto gravity = nx::ld<Attribute>(resource + 0xb0);
    const auto drag = nx::ld<float>(resource + 0xc0);
    if (!angular || !(drag > 0.f && drag <= 1.f) || !read(joy.dynamic.data(), buffer, sizeof(joy.dynamic)) ||
        !std::ranges::all_of(joy.dynamic, [](const auto& lanes) {
            return std::ranges::all_of(lanes, [](auto value) { return std::isfinite(value); });
        })) return {};
    joy.angular = *angular;
    joy.motion = {{gravity[0] * gravity[3], gravity[1] * gravity[3], gravity[2] * gravity[3]}, drag, 0.f};
    joy.brightness = nx::ld<float>(resource + 0x3b0);
    joy.primary_scale = nx::ld<Attribute>(resource + 0x2e0);
    joy.secondary_scale = nx::ld<Attribute>(resource + 0x330);
    joy.mask_scale = nx::ld<Attribute>(resource + 0x380);
    joy.primary_atlas = nx::ld<Attribute>(resource + 0x300);
    joy.secondary_atlas = nx::ld<Attribute>(resource + 0x350);
    joy.mask_atlas = nx::ld<Attribute>(resource + 0x3a0);
    joy.scroll_u = nx::ld<float>(resource + 0x2c0);
    joy.mask_rotation = nx::ld<float>(resource + 0x398);
    joy.warp_u = nx::ld<float>(resource + 0x100);
    joy.warp_v = nx::ld<float>(resource + 0x104);
    for (const auto& atlas : {joy.primary_atlas, joy.secondary_atlas, joy.mask_atlas})
        if (!std::ranges::all_of(atlas, [](float v) { return v == 1.f || v == 2.f; })) return {};
    if (flower) {
        if (nx::ld<uint32_t>(resource + 0x60) != 5 || !(nx::ld<uint32_t>(resource + 0x54) & 1) ||
            nx::ld<float>(resource + 0x110) != 4.f || nx::ld<float>(resource + 0x1a0) != 4.f ||
            !read_billboard_curve(resource + 0x3c0, joy.pigment, 5) ||
            !read(joy.primary_tiles.data(), resource + 0x120, sizeof(joy.primary_tiles)) ||
            !read(joy.secondary_tiles.data(), resource + 0x1b0, sizeof(joy.secondary_tiles))) return {};
        static const auto mesh = native_furniture_source::reaction_reference("Mnp_HappyFlowerLayered", 0);
        if (!mesh) return {};
        joy.mesh = *mesh;
    } else {
        if (nx::ld<uint32_t>(resource + 0x60) != 3 || binding.material >= 2 ||
            !read(joy.pigment.keys.data(), resource + 0x3c0, 3 * sizeof(Attribute))) return {};
        static const std::array references{
            native_furniture_source::reaction_reference("Mnp_HappyRippleWarped", 0),
            native_furniture_source::reaction_reference("Mnp_HappyRippleWarped", 1),
        };
        if (!references[binding.material]) return {};
        joy.mesh = *references[binding.material];
    }
    return joy;
}

inline Attribute joy_uv_transform(Attribute scale, Attribute atlas, uint32_t tile, float shift_u) {
    const auto columns = uint32_t(atlas[2]);
    const auto row = tile / columns, col = tile % columns;
    const float tile_u = atlas[0] / atlas[2], tile_v = atlas[1] / atlas[3];
    return {scale[0] * tile_u, scale[1] * tile_v,
            (0.5f * (1.f - scale[0]) + float(col)) * tile_u + shift_u,
            (0.5f * (1.f - scale[1]) + float(row)) * tile_v};
}

inline void apply_joy_layer(const JoyLayerFrame& joy, size_t i, float elapsed, float phase, const Attribute& seed,
                            ParticlePlacement& item) {
    auto& shading = item.material_motion.emplace();
    const auto& uv = joy.uv[i];
    const auto& dynamic = joy.dynamic;
    const auto mix = joy.texture_mix.evaluate(phase);
    shading.opacity = {joy.flower ? mix[0] : 1.f, joy.threshold.evaluate(phase)[0] * dynamic[0][3],
                       joy.opacity.evaluate(phase)[0] * dynamic[1][3], dynamic[3][0]};
    if (joy.flower) {
        const uint32_t tile = std::min(uint32_t(seed[0] * 4), 3u);
        shading.primary_uv = joy_uv_transform(joy.primary_scale, joy.primary_atlas, joy.primary_tiles[tile],
                                              joy.primary_scale[0] * uv[0]);
        shading.secondary_uv = joy_uv_transform(joy.secondary_scale, joy.secondary_atlas, joy.secondary_tiles[tile],
                                                joy.secondary_scale[0] * uv[1]);
        shading.mask_uv = joy_uv_transform(joy.mask_scale, joy.mask_atlas, 0, joy.mask_scale[0] * uv[2]);
        // The stock rotation is in quad coordinates with Y up. The texture transport has V down.
        shading.texture_mix = {mix[1], (1.f + seed[2]) * joy.mask_rotation, 0.f, 0.f};
        const float pigment = joy.pigment.evaluate(phase)[0] * dynamic[0][0] * joy.brightness;
        item.rgba = {pigment, pigment, pigment, 1.f};
    } else {
        shading.primary_uv = joy_uv_transform(joy.primary_scale, joy.primary_atlas, 0,
                                              joy.primary_scale[0] * uv[0] - joy.scroll_u * elapsed);
        shading.secondary_uv = joy_uv_transform(joy.secondary_scale, joy.secondary_atlas, 0,
                                                joy.secondary_scale[0] * uv[1]);
        shading.texture_mix = {0.f, 0.f, mix[0] * joy.warp_u, mix[0] * joy.warp_v};
        const auto& pigment = joy.pigment.keys[std::min(uint32_t(seed[0] * 3), 2u)];
        item.rgba = {pigment[0] * dynamic[0][0] * joy.brightness, pigment[1] * dynamic[0][1] * joy.brightness,
                     pigment[2] * dynamic[0][2] * joy.brightness, 1.f};
    }
    item.mesh = joy.mesh;
}

inline Vector unit_axis(Vector axis);
inline Vector cross(Vector a, Vector b);
inline float dot(Vector a, Vector b);
inline std::array<Vector, 2> rotated_billboard_axes(const Vector& rotation);

struct LoveSparkleMaterial {
    uint32_t mesh;
    std::array<Attribute, 2> palette;
    float u_scale;
};

inline std::optional<LoveSparkleMaterial> read_love_sparkle_material(Address emitter, Address resource,
                                                                   std::span<Attribute> offsets) {
    // v01456 chooses a discrete primary color with the first birth seed and uses one full texture cell.
    if (nx::ld<uint32_t>(resource + 0x954) != 0x24c || nx::ld<uint32_t>(resource + 0x60) != 2 ||
        nx::ld<uint32_t>(resource + 0xa48) != 0x0202 ||
        nx::ld<std::array<float, 2>>(resource + 0x308) != std::array{1.f, 1.f} ||
        !read_particle_uv_offsets(emitter, offsets)) return {};
    LoveSparkleMaterial result{};
    result.u_scale = nx::ld<float>(resource + 0x2e0);
    if (!std::isfinite(result.u_scale) || !read(result.palette.data(), resource + 0x3c0, sizeof(result.palette))) return {};
    for (const auto& color : result.palette)
        if (!std::ranges::all_of(std::span(color).first<3>(), [](float v) { return v >= 0.f && v <= 1.f; })) return {};

    static const auto mesh = native_furniture_source::reaction_reference(native_scene::reaction_particles::love_sparkle_model, 0);
    if (!mesh) return {};
    result.mesh = *mesh;
    return result;
}

inline void apply_love_sparkle_material(ParticlePlacement& item, const LoveSparkleMaterial& material,
                                        const BillboardFrame& frame, float brightness, float curve_alpha, float seed,
                                        float custom_u) {
    const float offset = custom_u * material.u_scale;
    if (!(seed >= 0.f && seed < 1.f) || !std::isfinite(offset)) return;
    const auto& color = material.palette[uint32_t(seed * material.palette.size())];
    item.mesh = material.mesh;
    for (size_t channel = 0; channel < 3; ++channel)
        item.rgba[channel] = color[channel] * frame.rgb[channel] * brightness;
    item.rgba[3] = 1.f;
    auto& shading = item.material_motion.emplace();
    shading.primary_uv[2] = offset;
    shading.opacity[2] = curve_alpha * frame.particle_alpha;
    shading.opacity[3] = frame.emitter_alpha;
}

inline size_t sample_emitter(Address emitter, const Emitter& binding, uint32_t effect,
                             std::span<const std::optional<uint32_t>> references,
                             std::span<ParticlePlacement> output, bool sprite = false) {
    const auto resource = nx::ld<Address>(emitter + 0xa0);
    if (!resource || nx::ld<uint64_t>(resource + 0x8c0) != binding.primitive ||
        nx::ld<uint64_t>(resource + 0xa40) != binding.primary ||
        nx::ld<uint64_t>(resource + 0xa60) != binding.secondary ||
        nx::ld<uint64_t>(resource + 0xa80) != binding.tertiary) return 0;
    const auto count = std::min({size_t(nx::ld<uint32_t>(emitter + 0x28)), output.size(), emitter_limit});
    if (!count) return 0;
    const auto joy = read_joy_layer(emitter, resource, binding, effect, count);
    std::optional<BillboardPlayback> playback;
    BillboardFrame billboard_frame{nx::ld<float>(emitter + 0x44), 1.f, {1.f, 1.f, 1.f}, {1.f, 1.f, 1.f}};
    static const bool trace = std::getenv("NX_REACTION_WITNESS") != nullptr;
    if (binding.authored_billboard) {
        playback = read_billboard_playback(resource, *binding.authored_billboard);
        const auto evaluated = read_billboard_frame(emitter, resource, *binding.authored_billboard);
        if (!playback || !evaluated) {
            if (trace)
                std::fprintf(stderr, "live reaction billboard frame=%llu resource=%u evaluated=%u\n",
                             static_cast<unsigned long long>(nx::g_frame.load(std::memory_order_relaxed)),
                             unsigned(playback.has_value()), unsigned(evaluated.has_value()));
            return 0;
        }
        billboard_frame = *evaluated;
    }
    if (joy) billboard_frame.age = joy->dynamic[2][0];
    if (!std::isfinite(billboard_frame.age)) return 0;

    const auto fishing = binding.authored_billboard ? binding.authored_billboard->fishing : std::nullopt;
    const auto angry = binding.authored_billboard ? binding.authored_billboard->angry : std::nullopt;
    const auto chill = binding.authored_billboard ? binding.authored_billboard->chill : std::nullopt;
    const auto oops = binding.authored_billboard ? binding.authored_billboard->oops : std::nullopt;
    const auto love = binding.authored_billboard ? binding.authored_billboard->love : std::nullopt;
    std::array<Attribute, emitter_limit> custom_uv;
    auto love_sparkle = love == LoveLayer::sparkles
        ? read_love_sparkle_material(emitter, resource, std::span(custom_uv).first(count)) : std::nullopt;
    const bool water_ring = fishing == FishingParticle::ring;
    const bool billboard = joy || (binding.primitive == no_binding && !water_ring);
    const bool layered = billboard && binding.tertiary != no_binding;
    const bool ripple = billboard && binding.secondary != no_binding && !layered;
    Attribute tint{1, 1, 1, 1};
    if (billboard && !playback) {
        if (!read(tint.data(), resource + 0x9f0, sizeof(tint))) return 0;
        if (binding.secondary != no_binding) tint[3] *= nx::ld<float>(resource + 0xa0c);
        if (!std::ranges::all_of(tint, [](float v) { return std::isfinite(v) && v >= 0 && v <= 1; })) return 0;
        if (layered) std::fill_n(tint.begin(), 3, 1.f); // The layered texture already contains the authored colors.
    }

    // The authored billboard's CPU evaluator has written the birth by this point.
    // Its draw streams can still hold prior contents until the first particle upload.
    // Position.w carries lifespan and velocity.w carries birth time in both stream sets.
    const auto position_stream = playback || joy ? 0x1d0 : 0xc8;
    std::array<Attribute, emitter_limit> positions, velocities, scales, basis_x, basis_y, basis_z;
    if (!read_attributes(emitter, position_stream, {positions.data(), count}) ||
        !read_attributes(emitter, position_stream + 0x08, {velocities.data(), count}) ||
        !read_attributes(emitter, position_stream + 0x18, {scales.data(), count})) return 0;
    const bool billboard_roll = binding.authored_billboard && binding.authored_billboard->birth_roll;
    const bool velocity_aligned = binding.authored_billboard && binding.authored_billboard->velocity_aligned_palette;
    const bool cheering_lines = binding.authored_billboard && binding.authored_billboard->cheering_lines;
    const bool excited_sparkle = binding.authored_billboard && binding.authored_billboard->excited_sparkle;
    const float minimum_size_distance = excited_sparkle ? nx::ld<float>(resource + 0x744) : 0.f;
    if (excited_sparkle && minimum_size_distance != 50.f) return 0;
    const auto rotation_stream = position_stream + 0x28;
    const auto* angular = playback && playback->angular_motion ? &*playback->angular_motion : nullptr;
    const bool random_tile = playback && (playback->random_tile || playback->pattern == BillboardPattern::birth);
    const bool random_color_phase = playback && playback->color_phase_randomness != 0.f;
    const auto palette_pairs = binding.authored_billboard ? binding.authored_billboard->palette_pairs : 0u;
    const auto tears = binding.authored_billboard ? binding.authored_billboard->tears : std::nullopt;
    const bool layered_smoke = binding.authored_billboard && binding.authored_billboard->layered_smoke;
    const bool scare_aura = binding.authored_billboard && binding.authored_billboard->scare == ScareLayer::aura;
    const auto scare_mirror = scare_aura ? nx::ld<uint32_t>(resource + 0x50) & 0x180000u : 0u;
    const bool has_roll = joy || billboard_roll || angular || layered || fishing == FishingParticle::droplet ||
                          (sprite && nx::ld<Address>(emitter + rotation_stream));
    std::array<Attribute, emitter_limit> rotations;
    if (has_roll && !read_attributes(emitter, rotation_stream, {rotations.data(), count})) return 0;
    const float roll_variance = playback ? playback->roll_variance : 0.f;
    std::array<Attribute, emitter_limit> random;
    const bool needs_seed = joy || roll_variance || angular || random_tile || random_color_phase || tears || scare_aura ||
                            palette_pairs || love == LoveLayer::glow;
    if ((needs_seed || love_sparkle) && !read_attributes(emitter, position_stream + 0x20, {random.data(), count})) {
        if (needs_seed) return 0;
        love_sparkle.reset();
    }
    // World-space births have three row streams. Local billboards stay attached to the current emitter transform.
    const auto x = nx::ld<Address>(emitter + 0x108);
    const auto y = nx::ld<Address>(emitter + 0x110);
    const auto z = nx::ld<Address>(emitter + 0x118);
    const auto basis_bytes = count * sizeof(Attribute);
    const bool local = !x && !y && !z;
    std::array<Attribute, 3> emitter_basis{};
    if (local && billboard_frame.local_basis) {
        emitter_basis = *billboard_frame.local_basis;
    } else if (local) {
        std::array<Attribute, 4> columns{};
        if (!billboard || !read(columns.data(), emitter + 0x3d0, sizeof(columns))) return 0;
        for (size_t row = 0; row < emitter_basis.size(); ++row)
            for (size_t column = 0; column < columns.size(); ++column)
                emitter_basis[row][column] = columns[column][row];
    } else if (!read(basis_x.data(), x, basis_bytes) || !read(basis_y.data(), y, basis_bytes) ||
               !read(basis_z.data(), z, basis_bytes)) {
        return 0;
    }

    size_t accepted{};
    for (size_t i = 0; i < count; ++i) {
        const auto elapsed = billboard_frame.age - velocities[i][3];
        const auto lifetime = playback || joy ? std::trunc(positions[i][3]) : positions[i][3];
        if (!std::isfinite(lifetime) || !(elapsed >= 0 && elapsed < lifetime)) continue;
        const auto progress = elapsed / lifetime;
        const float tile_seed = random_tile || random_color_phase ? random[i][0] : 0.f;
        if (!(tile_seed >= 0.f && tile_seed <= 1.f)) continue;
        const auto cell = playback ? playback->tile(elapsed, progress, tile_seed) : 0u;
        const bool oops_star = playback && playback->star_mask_curve.count;
        auto material = binding.material + (oops_star ? 0u : cell);
        if (palette_pairs) {
            const auto seed = random[i][0];
            if (!(seed >= 0.f && seed <= 1.f)) continue;
            material += std::min(uint32_t(seed * palette_pairs), palette_pairs - 1);
        } else if (tears) {
            const auto seed = random[i][0];
            if (!(seed >= 0.f && seed <= 1.f)) continue;
            const auto age = *tears == TearMotion::falling
                ? uint32_t(std::min(elapsed / tear_age_step, float(tear_age_bands - 1))) : 0u;
            material += age * tear_seed_bands + std::min(uint32_t(seed * tear_seed_bands), tear_seed_bands - 1);
        } else if (layered_smoke) {
            const auto seed = random[i][0];
            if (!(seed >= 0.f && seed <= 1.f)) continue;
            const auto age = uint32_t(std::min(elapsed / smoke_age_step, float(smoke_age_bands - 1)));
            material += age * smoke_seed_bands + std::min(uint32_t(seed * smoke_seed_bands), smoke_seed_bands - 1);
        } else if (scare_aura) {
            const auto& seed = random[i];
            if (!(seed[0] >= 0.f && seed[0] <= 1.f && seed[1] >= 0.f && seed[1] <= 1.f)) continue;
            const bool mirror_x = (scare_mirror & 0x80000u) && seed[0] > .5f;
            const bool mirror_y = (scare_mirror & 0x100000u) && seed[1] > .5f;
            const auto phase = std::min(uint32_t(progress * scare_aura_phases), scare_aura_phases - 1);
            material += phase * scare_aura_mirrors + uint32_t(mirror_x) + 2u * uint32_t(mirror_y);
        } else if (binding.authored_billboard && (binding.authored_billboard->scare || binding.authored_billboard->thought_cloud)) {
            const auto phases = binding.authored_billboard->material_count();
            material += std::min(uint32_t(progress * phases), phases - 1);
        }
        if (billboard_roll) {
            if (rotations[i][0] != 0.f) continue;
            const float yaw = rotations[i][1];
            if (yaw != 0.f) {
                const auto& profile = *binding.authored_billboard;
                if (!profile.mirror_birth_yaw || !(std::abs(std::abs(yaw) - std::numbers::pi_v<float>) <= 1e-5f))
                    continue;
                material += profile.cells;
            }
        }
        if (material >= references.size() || !references[material]) continue;
        float roll = has_roll ? rotations[i][2] : 0.f;
        if (roll_variance) {
            const float seed = random[i][2];
            if (!(seed >= 0.f && seed <= 1.f)) continue;
            roll += (seed - .5f) * roll_variance;
        }
        if (!std::isfinite(roll)) continue;
        const float expansion = ripple ? 1.f + progress : 1.f;
        const auto basis = local ? emitter_basis : std::array{basis_x[i], basis_y[i], basis_z[i]};
        auto size = playback ? playback->half_scale(progress) : std::array{expansion, expansion};
        if (playback) {
            size[0] *= billboard_frame.scale[0];
            size[1] *= billboard_frame.scale[1];
        }
        if (fishing == FishingParticle::splash) {
            size[0] *= 2.f;
            size[1] *= 2.f;
        }
        ParticlePlacement item{*references[material], effect, sprite ? UINT32_MAX : material, tint, {},
                               {scales[i][0] * size[0], scales[i][1] * size[1], scales[i][2]}, roll, billboard};
        if (joy) {
            if (!std::ranges::all_of(random[i], [](float v) { return v >= 0.f && v < 1.f; }) ||
                !std::ranges::all_of(joy->uv[i], [](float v) { return std::isfinite(v); })) continue;
            apply_joy_layer(*joy, i, elapsed, progress, random[i], item);
            const auto growth = joy->scale.evaluate(progress);
            item.billboard_scale = {0.5f * scales[i][0] * growth[0] * joy->dynamic[3][1],
                                    0.5f * scales[i][1] * growth[1] * joy->dynamic[3][2], 1.f};
            item.billboard_rotation = joy->angular.rotation(rotations[i], random[i], elapsed);
        } else if (playback) {
            item.minimum_size_distance = minimum_size_distance;
            item.origin_x = binding.authored_billboard->origin_x;
            item.origin_y = binding.authored_billboard->origin_y;
            // Oops stars apply their depth bias during soft intersection, with the screen center fixed.
            if (!oops || oops == OopsLayer::triangle)
                item.view_offset = binding.authored_billboard->depth_offset;
            if (chill == ChillLayer::wisp) {
                // The authored curve is half extent for quads and full scale for mesh vertices.
                item.billboard_scale[0] *= 2.f;
                item.billboard_scale[1] *= 2.f;
                item.billboard_scale[2] *= billboard_frame.scale[2];
            }
            if (playback->uv_sway.count) {
                const auto sway = playback->uv_sway.evaluate(progress);
                item.uv_roll = std::sin(sway[0] * radians_per_degree) * sway[1] * radians_per_degree;
            }
            float color_progress = playback->color_duration > 0.f
                ? std::clamp(billboard_frame.age / playback->color_duration, 0.f, 1.f) : progress;
            if (cheering_lines && playback->color_duration > 0.f) {
                const auto duration = playback->color_duration;
                const auto phase = std::fma(tile_seed * playback->color_phase_randomness, duration, elapsed) / duration;
                color_progress = phase - std::floor(phase);
            }
            const auto color = playback->color_curve.evaluate(color_progress);
            for (size_t channel = 0; channel < billboard_frame.rgb.size(); ++channel)
                item.rgba[channel] = (color[channel] * billboard_frame.rgb[channel]) * playback->brightness;
            if (playback->thought_base > 0.f) {
                // Express the live pigment difference in the existing optical palette transfer.
                const auto base = playback->thought_base;
                for (size_t channel = 0; channel < billboard_frame.rgb.size(); ++channel)
                    item.rgba[channel] = (base - item.rgba[channel]) / (1.f - base);
            }
            if (velocity_aligned) {
                // Both stock palette curves reach the same gray at the end of the spark.
                // The material mixes from its colored texture to that value on the same age ramp.
                float weight = 1.f;
                if (playback->color_curve.count == 2) {
                    const auto& keys = playback->color_curve.keys;
                    weight = std::clamp((keys[1][3] - progress) / (keys[1][3] - keys[0][3]), 0.f, 1.f);
                }
                std::fill_n(item.rgba.begin(), 3, weight);
            }
            const auto alpha = binding.authored_billboard->alpha;
            item.rgba[3] = billboard_frame.alpha * (alpha == BillboardAlpha::subtract ? 1.f : playback->alpha(progress));
            if (cheering_lines) item.rgba[3] *= billboard_frame.emitter_alpha;
            if (chill && *chill != ChillLayer::leaf) item.rgba[0] = elapsed;
            if (fishing) {
                Vector pigment{};
                if (!read(pigment.data(), resource + 0x9f0, sizeof(pigment))) continue;
                for (size_t channel = 0; channel < pigment.size(); ++channel)
                    item.rgba[channel] = water_ring ? std::max(pigment[channel], item.rgba[channel]) : pigment[channel];
                if (fishing != FishingParticle::droplet)
                    item.rgba[3] = billboard_frame.alpha * (1.f - playback->alpha(progress));
            }
            if (const auto layer = binding.authored_billboard->scare) {
                if (layer != ScareLayer::face_shade) item.rgba[3] = billboard_frame.alpha;
                if (layer == ScareLayer::face_strokes) std::fill_n(item.rgba.begin(), 3, 1.f);
            }
            if (const auto& spark = binding.authored_billboard->tumbling_spark)
                item.view_offset = .5f * spark->view_origin;
            if (angular) {
                const auto& seed = random[i];
                if (!std::ranges::all_of(seed, [](float v) { return v >= 0.f && v <= 1.f; })) continue;
                if (playback->palette_count) {
                    const float choice = binding.authored_billboard->tumbling_paper ? seed[3] : seed[0];
                    const auto index = std::min(uint32_t(choice * playback->palette_count), playback->palette_count - 1);
                    const auto& color = playback->palette[index];
                    for (size_t channel = 0; channel < 3; ++channel)
                        item.rgba[channel] += color[channel] * playback->brightness;
                }
                if (binding.authored_billboard->tumbling_paper)
                    item.rgba[3] = billboard_frame.alpha * playback->paper_opacity * (1.f - playback->alpha(progress));
                item.billboard_rotation = angular->rotation(rotations[i], seed, elapsed);
                if (!std::ranges::all_of(*item.billboard_rotation, [](float v) { return std::isfinite(v); })) continue;
            }
            if (oops_star) {
                const float emitter_alpha = billboard_frame.emitter_alpha;
                if (emitter_alpha == 0.f) continue;
                item.rgba = {float(cell), playback->star_mask_curve.evaluate(progress)[1], emitter_alpha,
                             item.rgba[3] / emitter_alpha};
            }
            if (love == LoveLayer::glow)
                item.rgba = {progress, random[i][0], random[i][1] - .01f * elapsed, billboard_frame.alpha};
            if (love_sparkle)
                apply_love_sparkle_material(item, *love_sparkle, billboard_frame, playback->brightness,
                                            playback->alpha(progress), random[i][0], custom_uv[i][0]);
            if (binding.authored_billboard->sleep_bubble)
                item.rgba = {elapsed, item.rgba[0], float(playback->bubble_tile(elapsed)), item.rgba[3]};
            if (!std::ranges::all_of(item.rgba, [](float v) { return std::isfinite(v); })) continue;
            if (trace && accepted == 0)
                std::fprintf(stderr, "live reaction billboard frame=%llu elapsed=%.3f lifetime=%.3f tile=%u "
                             "dynamic_scale=%.4f/%.4f scale=%.4f/%.4f alpha=%.4f tint=%.4f/%.4f/%.4f\n",
                             static_cast<unsigned long long>(nx::g_frame.load(std::memory_order_relaxed)),
                             elapsed, lifetime, cell, billboard_frame.scale[0], billboard_frame.scale[1],
                             item.billboard_scale[0], item.billboard_scale[1], item.rgba[3],
                             item.rgba[0], item.rgba[1], item.rgba[2]);
        } else {
            item.rgba[3] *= ripple ? 1.f - progress : std::min(4.f * (1.f - progress), 1.f);
        }
        Vector displacement{velocities[i][0] * elapsed, velocities[i][1] * elapsed, velocities[i][2] * elapsed};
        // The falling star, cast, and steam upload positions already stepped by the game.
        if (fishing || angry || oops == OopsLayer::falling_star) displacement = {};
        Vector stretch{};
        if (joy) {
            displacement = joy->motion.displacement(velocities[i], elapsed + joy->dynamic[2][3]);
            for (auto& component : displacement) component *= scales[i][3];
        } else if (playback && playback->motion) {
            const auto& motion = *playback->motion;
            const float step = billboard_frame.subframe > 0.f ? billboard_frame.subframe : 1.f;
            const auto before = motion.displacement(velocities[i], elapsed);
            const auto after = motion.displacement(velocities[i], elapsed + step);
            const auto& current = billboard_frame.subframe > 0.f ? after : before;
            for (size_t axis = 0; axis < 3; ++axis) {
                displacement[axis] = current[axis] * scales[i][3];
                stretch[axis] = (after[axis] - before[axis]) * (motion.stretch / step);
            }
        }
        std::optional<std::array<Attribute, 3>> leaf_projection;
        if (chill == ChillLayer::leaf && item.billboard_rotation) {
            const auto leaf = rotated_billboard_axes(*item.billboard_rotation);
            const std::array rotated{leaf[0], leaf[1], cross(leaf[0], leaf[1])};
            std::array<Vector, 3> emitter_axes{};
            for (size_t axis = 0; axis < emitter_axes.size(); ++axis)
                emitter_axes[axis] = unit_axis({basis[0][axis], basis[1][axis], basis[2][axis]});
            auto& axes = leaf_projection.emplace();
            for (size_t row = 0; row < axes.size(); ++row) {
                const Vector emitter_row{emitter_axes[0][row], emitter_axes[1][row], emitter_axes[2][row]};
                for (size_t axis = 0; axis < rotated.size(); ++axis)
                    axes[row][axis] = dot(rotated[axis], emitter_row);
            }
            item.billboard_rotation.reset();
        }
        const auto& projection = leaf_projection ? leaf_projection : billboard_frame.projection_axes;
        const auto& axes = projection ? *projection : basis;
        Vector model_scale{scales[i][0], scales[i][1], scales[i][2]};
        if (projection) {
            item.billboard = false;
            const auto growth = playback->scale_curve.evaluate(progress);
            for (size_t axis = 0; axis < model_scale.size(); ++axis)
                model_scale[axis] *= growth[axis] * billboard_frame.scale[axis];
            if (chill == ChillLayer::leaf) std::swap(model_scale[1], model_scale[2]);
        }
        for (size_t row = 0; row < 3; ++row) {
            auto position = basis[row][3];
            for (size_t axis = 0; axis < 3; ++axis) {
                position += basis[row][axis] * (positions[i][axis] + displacement[axis]);
                if (velocity_aligned || cheering_lines)
                    item.billboard_direction[row] += basis[row][axis] * velocities[i][axis];
                if (playback && playback->motion) item.billboard_stretch[row] += basis[row][axis] * stretch[axis];
                item.model[4 * row + axis] = axes[row][axis] * model_scale[axis];
            }
            item.model[4 * row + 3] = position;            if (water_ring) {
                item.model[4 * row] = basis[row][0] * item.billboard_scale[0];
                item.model[4 * row + 1] = -basis[row][2] * item.billboard_scale[1];
                item.model[4 * row + 2] = basis[row][1];
                item.model[4 * row + 3] += basis[row][1] * binding.authored_billboard->fishing_surface_offset;
            }
        }
        const auto valid_component = [](float v) { return std::isfinite(v) && std::abs(v) < 100000.f; };
        if (std::ranges::all_of(item.model, valid_component) &&
            std::ranges::all_of(item.billboard_stretch, valid_component) &&
            (!playback || std::ranges::all_of(item.billboard_scale, valid_component)))
            output[accepted++] = item;
    }
    return accepted;
}

struct LeafFieldInputs {
    std::array<float, 88> field;
    Vector gravity, wind;
    float drag;
};

inline Address emitter_uniform_block(Address emitter, size_t binding) {
    const auto wrapper = nx::ld<Address>(emitter + 0x240);
    const auto pool = wrapper ? nx::ld<Address>(wrapper + 0x20) : 0;
    const auto cpu = pool ? nx::ld<Address>(pool + 0x1a0) : 0;
    return cpu ? cpu + nx::ld<Address>(wrapper + binding) : 0;
}

inline std::optional<LeafFieldInputs> read_leaf_field_inputs(Address emitter) {
    constexpr Address vfx_owner_global = nx::kModuleBase + 0x4abd8f8;
    Address owner_pointer{}, owner{}, system{};
    std::array<uint32_t, 49> controls{};
    LeafFieldInputs inputs{};
    // The game's view packer copies this System vector into the compute view buffer.
    if (!read(&owner_pointer, vfx_owner_global, sizeof(owner_pointer)) ||
        !read(&owner, owner_pointer, sizeof(owner)) || !owner ||
        !read(&system, owner + 0x18, sizeof(system)) || !system ||
        !read(inputs.wind.data(), system + 0x90, sizeof(inputs.wind)) ||
        !read(controls.data(), emitter_uniform_block(emitter, 0x28), sizeof(controls)) ||
        !read(inputs.field.data(), emitter_uniform_block(emitter, 0x40), sizeof(inputs.field))) return {};
    // Restrict the proof to the evaluated world-space leaf variant with no optional forces.
    if ((controls[21] & ~1u) != 0x49802 || controls[23] || inputs.field[12] != 0.f ||
        inputs.field[13] != 1.f || inputs.field[15] != 0.f ||
        !std::ranges::all_of(inputs.field, [](float value) { return std::isfinite(value); }) ||
        !std::ranges::all_of(inputs.wind, [](float value) { return std::isfinite(value); })) return {};
    const float gravity_strength = std::bit_cast<float>(controls[47]);
    for (size_t axis = 0; axis < 3; ++axis)
        inputs.gravity[axis] = std::bit_cast<float>(controls[44 + axis]) * gravity_strength;
    inputs.drag = std::abs(std::bit_cast<float>(controls[48]));
    if (!(inputs.drag > 0.f && inputs.drag <= 1.f) ||
        !std::ranges::all_of(inputs.gravity, [](float value) { return std::isfinite(value); })) return {};
    for (size_t component = 0; component < 4; ++component)
        if (!(inputs.field[3] * inputs.field[4 + component] > 0.f)) return {};
    return inputs;
}

struct LeafSimulationParticle {
    Attribute birth_position{}, birth_velocity{}, seed{};
    Vector position{}, velocity{};
    float age{};
};

struct LeafSimulationEmitter {
    Address emitter{};
    uint64_t frame{};
    std::array<LeafSimulationParticle, emitter_limit> particles{};
    size_t count{};
};

inline std::mutex leaf_simulation_lock;
inline std::array<LeafSimulationEmitter, 16> leaf_simulations;

inline std::optional<Vector> leaf_local_wind(const std::array<Attribute, 3>& basis, const Vector& wind) {
    const Vector row_x{basis[0][0], basis[0][1], basis[0][2]};
    const Vector row_y{basis[1][0], basis[1][1], basis[1][2]};
    const Vector row_z{basis[2][0], basis[2][1], basis[2][2]};
    const std::array cofactors{cross(row_y, row_z), cross(row_z, row_x), cross(row_x, row_y)};
    const float determinant = dot(row_x, cofactors[0]);
    if (!std::isfinite(determinant) || std::abs(determinant) < 1.e-8f) return {};
    Vector local{};
    for (size_t axis = 0; axis < 3; ++axis)
        local[axis] = (cofactors[0][axis] * wind[0] + cofactors[1][axis] * wind[1] +
                       cofactors[2][axis] * wind[2]) / determinant;
    return local;
}

inline std::optional<LeafSimulationParticle> update_leaf_position(
    std::span<const LeafSimulationParticle> previous, const LeafFieldInputs& inputs, const Attribute& position,
    const Attribute& birth, const Attribute& seed, const std::array<Attribute, 3>& basis, float elapsed, float dt, float scale) {
    LeafSimulationParticle particle{position, birth, seed,
                                    {position[0], position[1], position[2]}, {birth[0], birth[1], birth[2]}, elapsed};
    float first_tick = std::fmod(elapsed, dt);
    if (elapsed >= dt) {
        const auto past = std::ranges::find_if(previous, [&](const LeafSimulationParticle& item) {
            return item.birth_position == position && item.birth_velocity == birth && item.seed == seed;
        });
        if (past != previous.end() && past->age <= elapsed) {
            if (past->age == elapsed) return *past;
            first_tick = past->age + dt;
            particle.position = past->position;
            particle.velocity = past->velocity;
        }
    }
    const auto local_wind = leaf_local_wind(basis, inputs.wind);
    if (!local_wind) return {};
    const auto& field = inputs.field;
    constexpr float full_circle = 6.283184051513671875f;
    const float drag = std::pow(inputs.drag, dt);
    const float gust_gain = field[85] > 0.f ? std::fma(seed[0], -field[84] * field[85], field[84]) : field[84];
    // Resume short missed histories with the latest measured wind. Normal source updates apply one tick.
    const float missed_ticks = (elapsed - first_tick) / dt;
    if (!(missed_ticks >= 0.f && missed_ticks <= 120.f)) return {};
    const auto steps = static_cast<uint32_t>(missed_ticks) + 1;
    for (uint32_t step = 0; step < steps; ++step) {
        const float tick = first_tick + float(step) * dt;
        const float gust = field[86] > 0.f ? gust_gain * std::min(tick / field[86], 1.f) : gust_gain;
        for (size_t axis = 0; axis < 3; ++axis) {
            const float phase = std::fma(field[3], seed[axis], tick);
            float old_wave{}, new_wave{};
            for (size_t octave = 0; octave < 4; ++octave) {
                const float rate = full_circle / (field[3] * field[4 + octave]);
                old_wave = std::fma(std::sin(phase * rate), field[8 + octave], old_wave);
                new_wave = std::fma(std::sin((phase + dt) * rate), field[8 + octave], new_wave);
            }
            particle.position[axis] = std::fma(scale, particle.velocity[axis] * dt, particle.position[axis]);
            particle.position[axis] = std::fma(field[axis], new_wave - old_wave, particle.position[axis]);
            particle.position[axis] += (*local_wind)[axis] * gust;
            particle.velocity[axis] = std::fma(particle.velocity[axis], drag, inputs.gravity[axis] * dt);
        }
    }
    return particle;
}

inline std::optional<float> leaf_palette_row(Address emitter) {
    // The game uses the environment object's explicit row when present, and the outdoor calendar otherwise.
    const auto wrapper = nx::ld<Address>(emitter + 0x240);
    const auto environment = wrapper ? nx::ld<Address>(wrapper + 0x10) : 0;
    Address override_row{};
    float row{};
    if (environment && read(&override_row, environment + 0x970, sizeof(override_row)) &&
        read(&row, override_row, sizeof(row)) && std::isfinite(row)) return row;
    const auto scene = native_grass::outdoor_scene(nx::kModuleBase, read);
    if (!scene || !read(&row, scene + 0x598, sizeof(row)) || !(row >= 0.f && row <= 1.f)) return {};
    return row;
}

struct LeafAtlasPattern {
    uint32_t count{};
    std::array<uint32_t, 32> cells;
    std::array<float, 2> extent;

    std::array<float, 2> offsets(float seed, uint32_t columns) const {
        const float phase = seed - std::floor(seed);
        const uint32_t cell = cells[count ? std::min(uint32_t(phase * count), count - 1) : 0];
        return {extent[0] * (cell % columns), extent[1] * (cell / columns)};
    }
};

inline bool read_leaf_atlas_pattern(Address uniforms, size_t sequence_offset, size_t grid_offset,
                                    const std::array<float, 2>& grid, LeafAtlasPattern& pattern) {
    float count{};
    Attribute extent{};
    if (!read(&count, uniforms + sequence_offset, sizeof(count)) ||
        !(count >= 0.f && count <= float(pattern.cells.size())) || count != std::trunc(count) ||
        !read(extent.data(), uniforms + grid_offset, sizeof(extent)) ||
        !std::isfinite(extent[0]) || !std::isfinite(extent[1]) ||
        std::array{extent[2], extent[3]} != grid) return false;
    pattern.count = uint32_t(count);
    const auto cells = std::span(pattern.cells).first(std::max(pattern.count, 1u));
    if (!read(cells.data(), uniforms + sequence_offset + sizeof(Attribute), cells.size_bytes()) ||
        !std::ranges::all_of(cells, [](uint32_t cell) { return cell < 32; })) return false;
    pattern.extent = {extent[0] / grid[0], extent[1] / grid[1]};
    return true;
}

inline size_t sample_tree_leaves(Address emitter, const native_scene::tree_leaf_particles::Effect& effect,
                                 uint32_t mesh, std::span<ParticlePlacement> output) {
    const auto resource = nx::ld<Address>(emitter + 0xa0);
    const auto count = std::min({size_t(nx::ld<uint32_t>(emitter + 0x28)), output.size(), emitter_limit});
    if (!resource || !count || nx::ld<uint32_t>(resource + 0x954) != effect.program ||
        nx::ld<uint64_t>(resource + 0x910) != native_scene::tree_leaf_particles::model_id ||
        nx::ld<uint64_t>(resource + 0xa40) != effect.albedo || nx::ld<uint64_t>(resource + 0xa60) != effect.normal ||
        nx::ld<uint64_t>(resource + 0xa80) != effect.palette || nx::ld<uint32_t>(resource + 0x70) != effect.scale_keys)
        return 0;
    const auto flags = nx::ld<uint32_t>(resource + 0x50);
    const auto angular = read_billboard_angular_motion(resource, flags);
    BillboardCurve growth{};
    const Attribute uv_scale{1.f, 1.f, 0.f, 0.f};
    const std::array grid{float(effect.columns), float(effect.rows)};
    if (!angular || flags & ~0x70881u ||
        nx::ld<Attribute>(resource + 0x2e0) != uv_scale || nx::ld<Attribute>(resource + 0x330) != uv_scale ||
        nx::ld<std::array<float, 2>>(resource + 0x308) != grid || nx::ld<std::array<float, 2>>(resource + 0x358) != grid ||
        !read_billboard_curve(resource + 0x600, growth, effect.scale_keys))
        return 0;

    const auto slot = nx::ld<uint32_t>(emitter + 0x30);
    if (slot >= 3) return 0;
    const auto buffer = nx::ld<Address>(emitter + 0x750 + sizeof(Address) * slot);
    std::array<Attribute, 7> dynamic{};
    if (!read(dynamic.data(), buffer, sizeof(dynamic))) return 0;
    const float age = dynamic[2][0], brightness = nx::ld<float>(resource + 0x3b0);
    const auto tint = nx::ld<Attribute>(resource + 0x9f0);
    const float opacity = nx::ld<float>(resource + 0x440);
    const auto finite = [](const auto& values) {
        return std::ranges::all_of(values, [](float value) { return std::isfinite(value); });
    };
    if (!std::isfinite(age) || !(brightness >= 0.f && brightness <= 4.f) || !(opacity >= 0.f && opacity <= 1.f) ||
        !finite(tint) || !finite(dynamic[0]) || !finite(dynamic[3]))
        return 0;
    std::optional<float> palette_row;
    float palette_bias{};
    LeafAtlasPattern pigment_atlas{}, normal_atlas{};
    bool separate_atlas_seeds{};
    if (effect.palette != no_binding) {
        const auto uniforms = emitter_uniform_block(emitter, 0x28);
        uint32_t palette_flags{};
        if (!uniforms || !read(&palette_flags, uniforms + 0x54, sizeof(palette_flags)) ||
            !read_leaf_atlas_pattern(uniforms, 0x110, 0x300, grid, pigment_atlas) ||
            !read_leaf_atlas_pattern(uniforms, 0x1a0, 0x350, grid, normal_atlas)) return 0;
        separate_atlas_seeds = !(palette_flags & 1u);
        palette_row = leaf_palette_row(emitter);
        palette_bias = nx::ld<float>(resource + 0x4c0) * dynamic[1][0] * brightness;
        if (!palette_row || !std::isfinite(palette_bias)) return 0;
    }

    std::array<Attribute, emitter_limit> position, birth, scale, seed, rotation, uv, basis_x, basis_y, basis_z;
    if (!read_attributes(emitter, 0x1d0, {position.data(), count}) ||
        !read_attributes(emitter, 0x1d8, {birth.data(), count}) ||
        !read_attributes(emitter, 0x1e8, {scale.data(), count}) ||
        !read_attributes(emitter, 0x1f0, {seed.data(), count}) ||
        !read_attributes(emitter, 0x1f8, {rotation.data(), count}) ||
        !read_particle_uv_offsets(emitter, {uv.data(), count}))
        return 0;
    // Use the renderer-facing local position with the matching birth lifetime.
    std::array<Attribute, emitter_limit> stepped;
    if (!read_attributes(emitter, 0xc8, {stepped.data(), count})) return 0;
    const std::array local_basis{dynamic[4], dynamic[5], dynamic[6]};
    const bool world = nx::ld<Address>(emitter + 0x108) || nx::ld<Address>(emitter + 0x110) ||
                       nx::ld<Address>(emitter + 0x118);
    if (world && (!read_attributes(emitter, 0x108, {basis_x.data(), count}) ||
                  !read_attributes(emitter, 0x110, {basis_y.data(), count}) ||
                  !read_attributes(emitter, 0x118, {basis_z.data(), count})))
        return 0;

    const float dt = dynamic[2][2];
    const auto field = world && dt == 1.f && nx::ld<uint32_t>(resource + 0x958) == 0x15
        ? read_leaf_field_inputs(emitter) : std::nullopt;
    std::unique_lock simulation_guard(leaf_simulation_lock, std::defer_lock);
    LeafSimulationEmitter* previous{};
    LeafSimulationEmitter simulation{};
    std::span<const LeafSimulationParticle> history;
    if (field) {
        simulation_guard.lock();
        const auto prior = std::ranges::find(leaf_simulations, emitter, &LeafSimulationEmitter::emitter);
        previous = prior != leaf_simulations.end() ? &*prior
            : &*std::ranges::min_element(leaf_simulations, {}, &LeafSimulationEmitter::frame);
        if (previous->emitter == emitter)
            history = std::span(previous->particles).first(previous->count);
        simulation.emitter = emitter;
        simulation.frame = nx::g_frame.load(std::memory_order_relaxed);
    }

    size_t accepted{};
    for (size_t i = 0; i < count; ++i) {
        const float elapsed = age - birth[i][3], lifetime = std::trunc(position[i][3]);
        if (!std::isfinite(lifetime) || !(elapsed >= 0.f && elapsed < lifetime) || !finite(uv[i]) ||
            stepped[i][3] != position[i][3] ||
            !std::ranges::all_of(seed[i], [](float value) { return value >= 0.f && value <= 1.f; }))
            continue;
        const auto& basis = world ? std::array{basis_x[i], basis_y[i], basis_z[i]} : local_basis;
        if (field) {
            if (const auto state = update_leaf_position(history, *field, position[i], birth[i], seed[i],
                                                        basis, elapsed, dt, scale[i][3])) {
                simulation.particles[simulation.count++] = *state;
                std::ranges::copy(state->position, stepped[i].begin());
                static const bool trace = std::getenv("NX_TREE_LEAF_WITNESS") != nullptr;
                if (trace && i == 0)
                    std::fprintf(stderr, "leaf falling frame=%llu age=%.3f wind=%.6f/%.6f/%.6f xyz=%.6f/%.6f/%.6f\n",
                                 static_cast<unsigned long long>(simulation.frame), elapsed, field->wind[0],
                                 field->wind[1], field->wind[2], stepped[i][0], stepped[i][1], stepped[i][2]);
            }
        }
        const auto axes = rotated_billboard_axes(angular->rotation(rotation[i], seed[i], elapsed));
        const std::array rotated{axes[0], axes[1], cross(axes[0], axes[1])};
        std::array<Vector, 3> unit{};
        for (size_t axis = 0; axis < unit.size(); ++axis)
            unit[axis] = unit_axis({basis[0][axis], basis[1][axis], basis[2][axis]});

        const auto shape = growth.evaluate(elapsed / lifetime);
        const Vector model_scale{shape[0] * scale[i][0] * dynamic[3][1], shape[2] * scale[i][2] * dynamic[3][3],
                                 shape[1] * scale[i][1] * dynamic[3][2]};
        ParticlePlacement item{.mesh = mesh, .effect = UINT32_MAX};
        for (size_t row = 0; row < unit.size(); ++row) {
            const Vector unit_row{unit[0][row], unit[1][row], unit[2][row]};
            item.model[4 * row + 3] = basis[row][3];
            for (size_t axis = 0; axis < unit.size(); ++axis) {
                item.model[4 * row + 3] += basis[row][axis] * stepped[i][axis];
                item.model[4 * row + axis] = dot(unit_row, rotated[axis]) * model_scale[axis];
            }
            item.rgba[row] = tint[row] * dynamic[0][row] * brightness;
        }
        item.rgba[3] = 1.f;
        auto& material = item.material_motion.emplace();
        material.primary_uv = {1.f / grid[0], 1.f / grid[1],
                               .5f - .5f / grid[0] + uv[i][0], .5f - .5f / grid[1] + uv[i][1]};
        if (palette_row) {
            // The palette shader uses the packed tile sequences and custom U lanes from the live emitter.
            const float pigment_seed = separate_atlas_seeds ? 7.34549f * seed[i][0] : seed[i][0];
            const float normal_seed = separate_atlas_seeds ? 1.23456f * seed[i][1] : seed[i][0];
            const auto pigment = pigment_atlas.offsets(flags & 0x80u ? pigment_seed : 0.f, effect.columns);
            const auto normal = normal_atlas.offsets(flags & 0x800u ? normal_seed : 0.f, effect.columns);
            material.primary_uv = {pigment_atlas.extent[0], pigment_atlas.extent[1], uv[i][0] - pigment[0], pigment[1]};
            material.secondary_uv = {normal_atlas.extent[0], normal_atlas.extent[1], uv[i][1] + normal[0], normal[1]};
            material.texture_mix = {palette_bias, *palette_row, 0.f, 0.f};
        }
        material.opacity[2] = std::clamp(dynamic[0][3] * opacity, 0.f, 1.f);
        material.opacity[3] = std::clamp(dynamic[3][0], 0.f, 1.f);
        if (finite(item.model) && finite(item.rgba) && finite(material.opacity) &&
            material.opacity[2] > 0.f && material.opacity[3] > 0.f)
            output[accepted++] = item;
    }
    if (previous) *previous = simulation;
    return accepted;
}

inline const Emitter* emitter_binding(const Effect& effect, Address emitter, size_t index) {
    // The active list drops emitters as they finish. Each billboard keeps its program and source texture.
    const auto resource = nx::ld<Address>(emitter + 0xa0);
    if (!resource) return nullptr;
    const auto program = nx::ld<uint32_t>(resource + 0x954);
    const auto texture = nx::ld<uint64_t>(resource + 0xa40);
    const auto bindings = std::span(effect.emitters).first(effect.emitter_count);
    const auto billboard = std::ranges::find_if(bindings, [&](const auto& binding) {
        if (!binding.authored_billboard || binding.authored_billboard->program != program || binding.primary != texture)
            return false;
        const auto& profile = *binding.authored_billboard;
        if (nx::ld<float>(resource + 0xd0) != profile.origin_x) return false;
        // The cloud's two emitters share a program and texture bindings. The resource UV scale identifies the mirror.
        return !profile.thought_cloud || nx::ld<float>(resource + 0x2e0) == (profile.mirror_u ? -1.f : 1.f);
    });
    if (billboard != bindings.end()) return &*billboard;
    if (index < bindings.size() && bindings[index].primary && !bindings[index].authored_billboard)
        return &bindings[index];
    return nullptr;
}

inline void publish(uint64_t frame, std::span<const ParticlePlacement> particles, Address emitter_source = 0) {
    if (particles.empty() && !emitter_source) return;
    std::lock_guard guard(capture_lock);
    if (observed_frame != UINT64_MAX && frame < observed_frame) return;
    if (observed_frame != frame) {
        observed_frame = frame;
        observed_count = 0;
    }
    if (emitter_source) {
        // The effect set can evaluate twice while the exterior is being revealed.
        const auto end = observed.begin() + observed_count;
        const auto kept = std::remove_if(observed.begin(), end, [emitter_source](const auto& particle) {
            return particle.emitter_source == emitter_source;
        });
        observed_count = static_cast<size_t>(kept - observed.begin());
    }
    const auto copied = std::min(particles.size(), observed.size() - observed_count);
    std::copy_n(particles.begin(), copied, observed.begin() + observed_count);
    observed_count += copied;
}

inline void observe_wisp_flame(Address set, uint64_t frame) {
    using namespace native_scene::wisp_flame;
    const auto emitter = nx::ld<Address>(set + 0x160);
    if (!emitter) return;
    const auto count = nx::ld<uint32_t>(emitter + 0x28);
    if (!count) {
        publish(frame, {}, set);
        return;
    }
    const auto resource = nx::ld<Address>(emitter + 0xa0);
    const auto slot = nx::ld<uint32_t>(emitter + 0x30);
    if (!resource || count != 1 || slot >= 3 || nx::ld<uint32_t>(resource + 0x954) != program) return;
    std::array<Attribute, 7> uniform{};
    Attribute local{}, velocity{}, size{};
    const auto buffer = nx::ld<Address>(emitter + 0x750 + sizeof(Address) * slot);
    if (!read(uniform.data(), buffer, sizeof uniform) || !read_attributes(emitter, 0x1d0, {&local, 1}) ||
        !read_attributes(emitter, 0x1d8, {&velocity, 1}) || !read_attributes(emitter, 0x1e8, {&size, 1})) return;
    const auto age = uniform[2][0] - velocity[3];
    if (!(age >= 0.f && age < std::trunc(local[3]))) return;
    const auto damping = nx::ld<float>(resource + 0xc0);
    if (!(damping > 0.f && damping <= 1.f)) return;
    const auto elapsed = age + uniform[2][3];
    const auto travel = damping == 1.f ? elapsed : (1.f - std::pow(damping, elapsed)) / (1.f - damping);
    const Vector center{local[0] + velocity[0] * travel * size[3], local[1] + velocity[1] * travel * size[3],
                        local[2] + velocity[2] * travel * size[3]};

    // The original set has one fixed particle. VFX transforms it around each
    // spirit while the emitter clock drives the scrolling distortion map.
    static const auto mesh = native_furniture_source::reaction_reference(model, 0);
    if (!mesh) return;
    ParticlePlacement item{.mesh = *mesh, .effect = static_cast<uint32_t>(effects.size()), .emitter_source = set};
    const auto pigment = nx::ld<float>(resource + 0x3b0) * uniform[0][3] * uniform[3][0];
    item.rgba[3] = std::fmod(age * .01f, 1.f);
    for (size_t axis = 0; axis < 3; ++axis) {
        const auto& row = uniform[4 + axis];
        const auto scale = size[axis] * uniform[3][axis + 1];
        if (!(scale > 0.f && scale < 100.f)) return;
        item.model[axis * 4 + axis] = scale;
        item.model[axis * 4 + 3] = row[3] + row[0] * center[0] + row[1] * center[1] + row[2] * center[2];
        item.rgba[axis] = pigment * uniform[1][axis];
    }
    if (std::ranges::all_of(item.model, [](float value) { return std::isfinite(value); }) &&
        std::ranges::all_of(item.rgba, [](float value) { return std::isfinite(value) && value >= 0.f; }))
        publish(frame, {&item, 1}, set);
}

inline size_t sample_watering_spray(Address emitter, uint32_t mesh, std::span<ParticlePlacement> output) {
    using namespace native_scene::watering_particles;
    constexpr size_t max_births = 256;
    const auto count = nx::ld<uint32_t>(emitter + 0x28);
    const auto active = nx::ld<uint32_t>(emitter + 0x30);
    const auto resource = nx::ld<Address>(emitter + 0xa0);
    if (!resource || !count || count > max_births || active >= 3 ||
        nx::ld<uint32_t>(resource + 0x954) != program || nx::ld<uint64_t>(resource + 0xa40) != mask ||
        nx::ld<uint32_t>(resource + 0x60) || nx::ld<uint32_t>(resource + 0x64) != 1 ||
        nx::ld<uint32_t>(resource + 0x70) != 5 || nx::ld<float>(resource + 0x90) != 0.f) return 0;

    const auto buffer = nx::ld<Address>(emitter + 0x750 + active * sizeof(Address));
    std::array<Attribute, 4> dynamic{};
    std::array<Attribute, max_births> positions, velocities, scales, row_x, row_y, row_z, custom;
    BillboardCurve growth;
    if (!read(dynamic.data(), buffer, sizeof(dynamic)) ||
        !read_billboard_curve(resource + 0x600, growth, 5) ||
        !read_attributes(emitter, 0x1d0, std::span(positions).first(count)) ||
        !read_attributes(emitter, 0x1d8, std::span(velocities).first(count)) ||
        !read_attributes(emitter, 0x1e8, std::span(scales).first(count)) ||
        !read_attributes(emitter, 0x108, std::span(row_x).first(count)) ||
        !read_attributes(emitter, 0x110, std::span(row_y).first(count)) ||
        !read_attributes(emitter, 0x118, std::span(row_z).first(count)) ||
        !read_particle_uv_offsets(emitter, std::span(custom).first(count))) return 0;

    const auto gravity = nx::ld<Attribute>(resource + 0xb0);
    const auto drag = nx::ld<float>(resource + 0xc0);
    const auto atlas = nx::ld<Attribute>(resource + 0x300);
    const auto offset_scale = nx::ld<float>(resource + 0x2e0);
    const auto origin = nx::ld<Vector>(resource + 0xd0);
    const auto brightness = nx::ld<float>(resource + 0x3b0);
    const auto primary = nx::ld<Vector>(resource + 0x3c0);
    const auto secondary = nx::ld<Vector>(resource + 0x4c0);
    const auto alpha = nx::ld<float>(resource + 0x440) * dynamic[0][3];
    const float now = dynamic[2][0], step = dynamic[2][3], emitter_alpha = dynamic[3][0];
    const auto finite = [](float v) { return std::isfinite(v) && std::abs(v) < 100000.f; };
    if (!(drag > 0.f && drag <= 1.f && step >= 0.f && step <= 1.f) || !finite(now) ||
        !(atlas[0] > 0.f && atlas[1] > 0.f && atlas[2] > 0.f && atlas[3] > 0.f) ||
        !std::ranges::all_of(gravity, finite) || !std::ranges::all_of(atlas, finite) ||
        !(alpha >= 0.f && alpha <= 1.f && emitter_alpha >= 0.f && emitter_alpha <= 1.f)) return 0;

    size_t written{};
    for (size_t i = 0; i < count && written < output.size(); ++i) {
        const auto life = std::trunc(positions[i][3]);
        const float elapsed = now - velocities[i][3];
        if (!(elapsed >= 0.f && elapsed < life && life <= 600.f)) continue;
        const std::array rows{row_x[i], row_y[i], row_z[i]};
        DampedMotion motion{{}, drag, 0.f};
        for (size_t axis = 0; axis < 3; ++axis) {
            const auto length = std::hypot(rows[0][axis], rows[1][axis], rows[2][axis]);
            if (length > 0.f)
                motion.acceleration[axis] = gravity[3] *
                    (gravity[0] * rows[0][axis] + gravity[1] * rows[1][axis] + gravity[2] * rows[2][axis]) / length;
        }
        const auto before = motion.displacement(velocities[i], elapsed);
        const auto after = motion.displacement(velocities[i], elapsed + step);
        const auto size = growth.evaluate(elapsed / life);
        ParticlePlacement spray{.mesh = mesh, .effect = static_cast<uint32_t>(effects.size()), .billboard = true};
        spray.billboard_scale = {.5f * size[0] * scales[i][0] * dynamic[3][1],
                                 .5f * size[1] * scales[i][1] * dynamic[3][2], 1.f};
        spray.origin_x = origin[0];
        spray.origin_y = origin[1];
        spray.view_offset = .5f * origin[2];
        auto& shading = spray.material_motion.emplace();
        shading.primary_uv = {atlas[0] / atlas[2], atlas[1] / atlas[3], custom[i][0] * offset_scale, 0.f};
        shading.opacity = {1.f, 0.f, alpha, emitter_alpha};
        for (size_t row = 0; row < rows.size(); ++row) {
            spray.rgba[row] = primary[row] * dynamic[0][row] * brightness;
            shading.texture_mix[row] = secondary[row] * dynamic[1][row] * brightness;
            auto& center = spray.model[4 * row + 3];
            center = rows[row][3];
            for (size_t axis = 0; axis < 3; ++axis) {
                center += rows[row][axis] * std::fma(after[axis], scales[i][3], positions[i][axis]);
                spray.billboard_direction[row] += rows[row][axis] * (after[axis] - before[axis]);
            }
        }
        spray.rgba[3] = 1.f;
        if (std::ranges::all_of(spray.model, finite) && std::ranges::all_of(spray.rgba, finite) &&
            std::ranges::all_of(spray.billboard_direction, finite) && std::ranges::all_of(shading.texture_mix, finite) &&
            std::ranges::all_of(shading.primary_uv, finite) && spray.billboard_scale[0] > 0.f &&
            spray.billboard_scale[1] > 0.f && std::ranges::all_of(spray.billboard_scale, finite))
            output[written++] = spray;
    }
    return written;
}

inline void observe_watering_spray(Address set, uint64_t frame) {
    const auto emitter = nx::ld<Address>(set + 0x160);
    const auto mesh = native_furniture_source::reaction_reference(native_scene::watering_particles::name, 0);
    std::array<ParticlePlacement, max_particles> spray;
    const auto count = mesh && emitter ? sample_watering_spray(emitter, *mesh, spray) : 0;
    for (auto& particle : std::span(spray).first(count)) particle.emitter_source = set;
    publish(frame, std::span(spray).first(count), set);
}

inline void observe_watering_damp(Address set, uint64_t frame) {
    using namespace native_scene::watering_particles;
    const auto mesh = native_furniture_source::reaction_reference(damp_name, 0);
    if (!mesh) return;
    Address emitter = nx::ld<Address>(set + 0x160);
    Address resource{};
    for (size_t index = 0; emitter && index < 2; ++index) {
        resource = nx::ld<Address>(emitter + 0xa0);
        if (resource && nx::ld<uint32_t>(resource + 0x954) == damp_program &&
            nx::ld<uint64_t>(resource + 0x910) == damp_model)
            break;
        resource = 0;
        emitter = nx::ld<Address>(emitter + 0x80);
    }
    if (!resource) {
        publish(frame, {}, set);
        return;
    }
    const auto count = nx::ld<uint32_t>(emitter + 0x28);
    const auto active = nx::ld<uint32_t>(emitter + 0x30);
    if (!count) {
        publish(frame, {}, set);
        return;
    }
    if (count > max_particles || active >= 3 || nx::ld<uint32_t>(resource + 0x64) != 2 ||
        nx::ld<float>(resource + 0x90) != 0.f) return;
    std::array<Attribute, 4> uniform{};
    std::array<Attribute, max_particles> position, birth, scale, row_x, row_y, row_z;
    BillboardCurve growth;
    const auto buffer = nx::ld<Address>(emitter + 0x750 + sizeof(Address) * active);
    if (!read(uniform.data(), buffer, sizeof(uniform)) || !read_billboard_curve(resource + 0x600, growth, 2) ||
        !read_attributes(emitter, 0xc8, std::span(position).first(count)) ||
        !read_attributes(emitter, 0xd0, std::span(birth).first(count)) ||
        !read_attributes(emitter, 0xe0, std::span(scale).first(count)) ||
        !read_attributes(emitter, 0x108, std::span(row_x).first(count)) ||
        !read_attributes(emitter, 0x110, std::span(row_y).first(count)) ||
        !read_attributes(emitter, 0x118, std::span(row_z).first(count))) return;
    const auto radial = nx::ld<Attribute>(resource + 0x680);
    const auto alpha = nx::ld<float>(resource + 0x440) * uniform[0][3];
    const auto fade = uniform[3][0];
    if (!(alpha >= 0.f && alpha <= 1.f && fade >= 0.f && fade <= 1.f) ||
        !std::isfinite(radial[0]) || !(radial[1] > 0.f && radial[1] < 10.f)) return;
    std::array<ParticlePlacement, max_particles> patches;
    size_t used{};
    for (size_t index = 0; index < count; ++index) {
        const float age = uniform[2][0] - birth[index][3];
        const float life = std::trunc(position[index][3]);
        if (!(age >= 0.f && age < life && life <= 600.f)) continue;
        const auto growth_scale = growth.evaluate(age / life);
        const std::array rows{row_x[index], row_y[index], row_z[index]};
        ParticlePlacement patch{.mesh = *mesh, .effect = UINT32_MAX, .rgba = {0.f, 0.f, 0.f, alpha},
                                .billboard = true, .emitter_source = set};
        auto& state = patch.material_motion.emplace();
        for (size_t axis = 0; axis < 3; ++axis) {
            const auto& row = rows[axis];
            auto center = row[3];
            for (size_t term = 0; term < 3; ++term) center += row[term] * position[index][term];
            state.primary_uv[axis] = patch.model[4 * axis + 3] = center;
            patch.billboard_scale[axis] = growth_scale[axis] * scale[index][axis] * uniform[3][axis + 1];
        }
        state.primary_uv[3] = patch.billboard_scale[0];
        state.opacity = {radial[1], radial[0], 1.f, fade};
        if (std::ranges::all_of(patch.billboard_scale, [](float value) { return value > 0.f && value < 100.f; }) &&
            std::ranges::all_of(state.primary_uv, [](float value) { return std::isfinite(value); }))
            patches[used++] = patch;
    }
    publish(frame, std::span(patches).first(used), set);
    static const bool trace = std::getenv("NX_REACTION_WITNESS") != nullptr;
    if (trace && used)
        std::fprintf(stderr, "live watering damp frame=%llu count=%zu fade=%.6f\n",
                     static_cast<unsigned long long>(frame), used, fade);
}

inline void observe_festivale_paper(Address set, uint64_t frame) {
    using namespace native_scene::reaction_particles;
    const auto emitter = nx::ld<Address>(set + 0x160);
    if (!emitter) return;
    const auto count = nx::ld<uint32_t>(emitter + 0x28);
    if (!count) {
        publish(frame, {}, set);
        return;
    }
    const auto resource = nx::ld<Address>(emitter + 0xa0);
    const auto slot = nx::ld<uint32_t>(emitter + 0x30);
    if (!resource || slot >= 3 || count > emitter_limit ||
        nx::ld<uint32_t>(resource + 0x954) != festivale_paper_program ||
        nx::ld<uint64_t>(resource + 0x910) != festivale_paper_model ||
        nx::ld<uint64_t>(resource + 0xa40) != festivale_paper_texture ||
        nx::ld<uint32_t>(resource + 0x68) != 6) return;
    const auto flags = nx::ld<uint32_t>(resource + 0x50);
    if (flags != 0x70001) return;
    const auto angular = read_billboard_angular_motion(resource, flags);
    const auto buffer = nx::ld<Address>(emitter + 0x750 + sizeof(Address) * slot);
    std::array<Attribute, 4> dynamic{};
    Attribute pulse{}, phase{}, primary{};
    std::array<Attribute, 6> palette{};
    BillboardCurve growth{};
    if (!angular || !read(dynamic.data(), buffer, sizeof dynamic) ||
        !read(pulse.data(), resource + 0xe0, sizeof pulse) || !read(phase.data(), resource + 0xf0, sizeof phase) ||
        !read(primary.data(), resource + 0x3c0, sizeof primary) ||
        !read(palette.data(), resource + 0x4c0, sizeof palette) ||
        !read_billboard_curve(resource + 0x600, growth, nx::ld<uint32_t>(resource + 0x70)) ||
        !(pulse[0] >= 0.f && pulse[0] <= 1.f && pulse[1] >= 0.f && pulse[1] <= 1.f && pulse[2] > 0.f && pulse[3] > 0.f) ||
        dynamic[0][3] != 1.f || dynamic[3][0] != 1.f) return;
    constexpr std::array<size_t, 8> slots{0x1d0, 0x1d8, 0x1e8, 0x1f0, 0x1f8, 0x108, 0x110, 0x118};
    std::array<std::array<Attribute, emitter_limit>, slots.size()> streams;
    for (size_t lane = 0; lane < slots.size(); ++lane)
        if (!read_attributes(emitter, slots[lane], std::span(streams[lane]).first(count))) return;
    static const auto mesh = native_furniture_source::reaction_reference(festivale_paper, 0);
    if (!mesh) return;

    const auto display = [](float linear) {
        linear = std::clamp(linear, 0.f, 1.f);
        return linear <= .0031308f ? 12.92f * linear : 1.055f * std::pow(linear, 1.f / 2.4f) - .055f;
    };
    const auto finite = [](float value) { return std::isfinite(value) && std::abs(value) < 100000.f; };
    constexpr float tau = 2.f * std::numbers::pi_v<float>;
    std::array<ParticlePlacement, emitter_limit> placements;
    size_t accepted = 0;
    for (size_t i = 0; i < count; ++i) {
        // The simulator has integrated this centre. The vertex program uses velocity for stretch.
        const auto& center = streams[0][i];
        const auto& seed = streams[3][i];
        const auto age = dynamic[2][0] - streams[1][i][3];
        const auto lifetime = std::trunc(center[3]);
        if (!(age >= 0.f && age < lifetime) || !std::isfinite(lifetime) ||
            !std::ranges::all_of(seed, [](float v) { return v >= 0.f && v <= 1.f; })) continue;
        const auto [x, y, z] = angular->rotation(streams[4][i], seed, age);
        const auto sx = std::sin(x), sy = std::sin(y), sz = std::sin(z);
        const auto cx = std::cos(x), cy = std::cos(y), cz = std::cos(z);
        const std::array<Vector, 3> rotation{{{cz * cy, sz * cy, -sy},
            {cz * sy * sx - sz * cx, sz * sy * sx + cz * cx, cy * sx},
            {cz * sy * cx + sz * sx, sz * sy * cx - cz * sx, cy * cx}}};
        const std::array basis{streams[5][i], streams[6][i], streams[7][i]};
        const std::array axes{unit_axis({basis[0][0], basis[1][0], basis[2][0]}),
                              unit_axis({basis[0][1], basis[1][1], basis[2][1]}),
                              unit_axis({basis[0][2], basis[1][2], basis[2][2]})};
        auto scale = growth.evaluate(age / lifetime);
        for (size_t axis = 0; axis < 3; ++axis) scale[axis] *= streams[2][i][axis] * dynamic[3][axis + 1];
        for (size_t axis = 0; axis < 2; ++axis)
            scale[axis] *= 1.f - pulse[axis] * (.5f + .5f * std::cos(tau * (age + phase[axis + 2]) / pulse[axis + 2]));
        auto& item = placements[accepted];
        item = ParticlePlacement{.mesh = *mesh, .effect = static_cast<uint32_t>(effects.size()),
                                 .rgba = {1.f, 1.f, 1.f, 1.f}, .emitter_source = set};
        const auto& pigment = palette[std::min(size_t(seed[0] * palette.size()), palette.size() - 1)];
        for (size_t row = 0; row < 3; ++row) {
            const Vector emitter_row{axes[0][row], axes[1][row], axes[2][row]};
            item.rgba[row] = display(primary[row] * dynamic[0][row] + pigment[row] * dynamic[1][row]);
            item.model[row * 4 + 3] = dot({basis[row][0], basis[row][1], basis[row][2]},
                                          {center[0], center[1], center[2]}) + basis[row][3];
            for (size_t axis = 0; axis < 3; ++axis)
                item.model[row * 4 + axis] = dot(emitter_row, rotation[axis]) * scale[axis];
        }
        if (std::ranges::all_of(item.model, finite) && std::ranges::all_of(item.rgba, finite)) ++accepted;
    }
    publish(frame, std::span(placements).first(accepted), set);
}

inline void observe_chimney(Address emitter, uint64_t frame) {
    using namespace native_scene::chimney_smoke;
    if (!emitter) return;
    const auto resource = nx::ld<Address>(emitter + 0xa0);
    const auto count = nx::ld<uint32_t>(emitter + 0x28);
    if (!resource || nx::ld<uint32_t>(resource + 0x954) != program || count > emitter_limit ||
        nx::ld<uint64_t>(resource + 0xa40) != texture_ids[0] ||
        nx::ld<uint64_t>(resource + 0xa60) != texture_ids[1] ||
        nx::ld<uint64_t>(resource + 0xa80) != texture_ids[2]) return;
    if (!count) {
        publish(frame, {}, emitter);
        return;
    }
    static const auto mesh = native_furniture_source::reaction_reference(name, 0);
    if (!mesh) return;

    const auto index = nx::ld<uint32_t>(emitter + 0x30);
    if (index >= 3) return;
    const auto buffer = nx::ld<Address>(emitter + 0x750 + sizeof(Address) * index);
    std::array<Attribute, 7> dynamic{};
    std::array<Attribute, emitter_limit> positions, velocities, scales, seeds, rotations;
    BillboardCurve growth{};
    if (!read(dynamic.data(), buffer, sizeof dynamic) ||
        !read_attributes(emitter, 0x1d0, std::span(positions).first(count)) ||
        !read_attributes(emitter, 0x1d8, std::span(velocities).first(count)) ||
        !read_attributes(emitter, 0x1e8, std::span(scales).first(count)) ||
        !read_attributes(emitter, 0x1f0, std::span(seeds).first(count)) ||
        !read_attributes(emitter, 0x1f8, std::span(rotations).first(count)) ||
        !read_billboard_curve(resource + 0x600, growth, nx::ld<uint32_t>(resource + 0x70))) return;
    const auto& time = dynamic[2];
    const auto& emitter_scale = dynamic[3];
    const float acceleration = nx::ld<float>(resource + 0xbc);
    const float drag = nx::ld<float>(resource + 0xc0);
    const auto pulse_amounts = nx::ld<Attribute>(resource + 0xe0);
    const auto pulse_offsets = nx::ld<Attribute>(resource + 0xf0);
    if (!std::isfinite(time[0]) || !(emitter_scale[0] >= 0.f && emitter_scale[0] <= 1.f) ||
        !(emitter_scale[1] > 0.f && emitter_scale[1] < 10.f && emitter_scale[2] > 0.f && emitter_scale[2] < 10.f) ||
        !(acceleration >= 0.f && acceleration < .01f && drag > .5f && drag < 1.f) ||
        !(pulse_amounts[0] >= 0.f && pulse_amounts[0] <= 1.f && pulse_amounts[1] >= 0.f && pulse_amounts[1] <= 1.f) ||
        !(pulse_amounts[2] >= 1.f && pulse_amounts[2] <= 4096.f &&
          pulse_amounts[3] >= 1.f && pulse_amounts[3] <= 4096.f) ||
        !std::isfinite(pulse_offsets[2]) || !std::isfinite(pulse_offsets[3])) return;

    const auto finite = [](float value) { return std::isfinite(value) && std::abs(value) < 100000.f; };
    const float steady_velocity = acceleration / (1.f - drag);
    const float log_drag = std::log(drag);
    std::array<ParticlePlacement, emitter_limit> particles{};
    size_t accepted = 0;
    for (size_t i = 0; i < count; ++i) {
        const float age = time[0] - velocities[i][3];
        const float lifetime = std::trunc(positions[i][3]);
        if (!(age >= 0.f && age < lifetime && lifetime <= 4096.f)) continue;
        if (!std::ranges::all_of(scales[i], finite) || !std::ranges::all_of(rotations[i], finite) ||
            !std::ranges::all_of(seeds[i], [](float seed) { return seed >= 0.f && seed <= 1.f; })) continue;
        const float progress = age / lifetime;
        const auto size = growth.evaluate(progress);
        // Integrate the original upward force from the live birth tick. The GPU position stream stops advancing
        // in the native producer, including particles already active when the exterior is revealed.
        const float velocity_time = -std::expm1(age * log_drag) / (1.f - drag);
        const float rise = steady_velocity * age + (initial_upward_velocity - steady_velocity) * velocity_time;
        const auto pulse = [&](size_t axis) {
            const float phase = (age + pulse_offsets[2 + axis]) * (2.f * std::numbers::pi_v<float>) /
                                pulse_amounts[2 + axis];
            return 1.f - pulse_amounts[axis] * (.5f * std::cos(phase) + .5f);
        };
        ParticlePlacement particle{.mesh = *mesh, .effect = static_cast<uint32_t>(effects.size()),
            .rgba = {progress, age, seeds[i][0], emitter_scale[0]},
            .billboard_scale = {size[0] * scales[i][0] * emitter_scale[1] * pulse(0) * .5f,
                                size[1] * scales[i][1] * emitter_scale[2] * pulse(1) * .5f, scales[i][2]},
            .billboard_rotation = Vector{rotations[i][0], rotations[i][1], rotations[i][2]},
            .distance_limit = distance_limit, .emitter_source = emitter};
        for (size_t row = 0; row < 3; ++row) {
            const auto& basis = dynamic[4 + row];
            particle.model[4 * row + 3] = std::fma(rise, basis[1], basis[3]);
        }
        if (std::ranges::all_of(particle.model, finite) && std::ranges::all_of(particle.billboard_scale, finite))
            particles[accepted++] = particle;
    }
    publish(frame, std::span(particles).first(accepted), emitter);
}

inline std::optional<ParticlePlacement> sample_flame(Address emitter, const native_scene::furnishing_flame::Effect& effect) {
    namespace flame = native_scene::furnishing_flame;
    if (!emitter || nx::ld<uint32_t>(emitter + 0x28) != 1) return {};
    const auto resource = nx::ld<Address>(emitter + 0xa0);
    if (!resource || nx::ld<uint32_t>(resource + 0x954) != effect.program ||
        nx::ld<uint64_t>(resource + 0xa40) != effect.silhouette_id ||
        nx::ld<uint64_t>(resource + 0xa60) != flame::noise_id || nx::ld<uint64_t>(resource + 0xa80) != flame::palette_id) return {};
    Attribute position{}, velocity{}, scale{};
    std::array<Attribute, 4> columns{};
    const bool outdoor = effect.style != flame::Style::fireplace;
    if (!read_attributes(emitter, 0x1d0, {&position, 1}) || !read_attributes(emitter, 0x1d8, {&velocity, 1}) ||
        !read_attributes(emitter, 0x1e8, {&scale, 1}) || !read(columns.data(), emitter + 0x3d0, sizeof(columns)) ||
        !std::ranges::all_of(position, [](float value) { return std::isfinite(value); }) ||
        !std::ranges::all_of(velocity, [](float value) { return std::isfinite(value); }) ||
        !std::isfinite(scale[3])) return {};
    const Vector local_velocity{velocity[0], velocity[1], velocity[2]};
    const Vector local_position{position[0], position[1], position[2]};
    if (!outdoor && (local_position != Vector{} || local_velocity != Vector{})) return {};
    const auto age = nx::ld<float>(emitter + 0x44) - velocity[3];
    if (!(age >= 0.f && age < position[3])) return {};
    const auto period = nx::ld<uint32_t>(resource + 0x92c);
    const auto secondary_period = nx::ld<uint32_t>(resource + 0x934);
    const auto flicker_period = nx::ld<float>(resource + 0xe8);
    const auto scroll = nx::ld<float>(resource + 0x314);
    if (!period || !secondary_period || !(flicker_period > 0.f) || !std::isfinite(scroll)) return {};
    const auto mesh = native_furniture_source::flame_reference(effect);
    if (!mesh) return {};
    const auto cycle = [](float value) { return value - std::floor(value); };
    ParticlePlacement placement{.mesh = *mesh, .effect = static_cast<uint32_t>(effects.size()),
        .rgba = {cycle(age / float(period)), cycle(age / float(secondary_period)), cycle(age * scroll), cycle(age / flicker_period)}};
    for (size_t column = 0; column < 3; ++column) {
        const auto& basis = columns[column];
        const float length = std::sqrt(basis[0] * basis[0] + basis[1] * basis[1] + basis[2] * basis[2]);
        if (!(length > 0.f) || !std::isfinite(length) || !(scale[column] > 0.f && scale[column] < 100.f)) return {};
        for (size_t row = 0; row < 3; ++row) placement.model[4 * row + column] = basis[row] * scale[column] / length;
    }
    for (size_t row = 0; row < 3; ++row) {
        if (!std::isfinite(columns[3][row])) return {};
        placement.model[4 * row + 3] = columns[3][row];
    }
    if (outdoor) {
        const auto active = nx::ld<uint32_t>(emitter + 0x30);
        if (active >= 3) return {};
        const auto buffer = nx::ld<Address>(emitter + 0x750 + sizeof(Address) * active);
        Attribute strength{};
        if (!buffer || !read(strength.data(), buffer + 0x30, sizeof(strength)) ||
            !(strength[0] >= 0.f && strength[0] <= 1.f)) return {};
        const float flicker = 1.f - 0.05f * (1.f + std::cos(placement.rgba[3] * 2.f * std::numbers::pi_v<float>));
        placement.rgba[3] = strength[0] * flicker;
        placement.billboard = true;
        for (size_t axis = 0; axis < 3; ++axis) {
            if (!(strength[1 + axis] > 0.f && strength[1 + axis] <= 10.f)) return {};
            placement.billboard_scale[axis] = .5f * scale[axis] * strength[1 + axis];
        }
        for (size_t row = 0; row < 3; ++row) {
            // The steady outdoor emitter has full drag after its first step.
            for (size_t axis = 0; axis < 3; ++axis) {
                const float shift = local_position[axis] + (age > 0.f ? scale[3] * local_velocity[axis] : 0.f);
                placement.model[4 * row + 3] = std::fma(columns[axis][row], shift, placement.model[4 * row + 3]);
                placement.billboard_direction[row] = std::fma(columns[axis][row], local_velocity[axis],
                                                              placement.billboard_direction[row]);
            }
        }
        if (placement.billboard_direction == Vector{}) placement.billboard_direction = {0.f, 1.f, 0.f};
        if (!std::ranges::all_of(placement.model, [](float x) { return std::isfinite(x); })) return {};
    }
    return placement;
}

}  // namespace native_reaction_particles

#include "furnishing_flow_source.h"
#include "fountain_effects_source.h"
#include "river_ripples_source.h"
#include "swimming_wake_source.h"
#include "fire_ignition_source.h"
#include "fire_smoke_source.h"
#include "field_burst_source.h"
#include "flower_contact_source.h"
#include "shovel_contact_source.h"
#include "shovel_opening_source.h"
#include "rain_weather_source.h"
#include "surface_splash_source.h"

namespace native_reaction_particles {

inline void observe(Address set) {
    if (!native_furniture_source::enabled()) return;
    const auto ordinal = nx::ld<uint32_t>(set + 0x30);
    if (const auto* flower = native_scene::flower_contact::find(ordinal)) {
        observe_flower_contact(set, *flower, nx::g_frame.load(std::memory_order_relaxed));
        return;
    }
    if (ordinal == native_scene::rain_weather::ordinal) {
        observe_rain_weather(set, nx::g_frame.load(std::memory_order_relaxed));
        return;
    }
    if (ordinal == rain_splash_ordinal) {
        observe_surface_splash(set, nx::g_frame.load(std::memory_order_relaxed), rain_splash);
        return;
    }
    if (const auto* opening = native_scene::shovel_opening::find(ordinal)) {
        observe_shovel_opening(set, *opening, nx::g_frame.load(std::memory_order_relaxed));
        return;
    }
    if (const auto* contact = native_scene::shovel_contact::find(ordinal)) {
        observe_shovel_contact(set, *contact, nx::g_frame.load(std::memory_order_relaxed));
        return;
    }
    const auto& bursts = native_scene::field_bursts::profiles;
    if (ordinal >= bursts.front().ordinal && ordinal <= bursts.back().ordinal) {
        const auto burst = std::ranges::find(bursts, ordinal, &native_scene::field_bursts::Profile::ordinal);
        if (burst != bursts.end()) {
            observe_field_burst(set, *burst, nx::g_frame.load(std::memory_order_relaxed));
            return;
        }
    }
    if (ordinal == native_scene::watering_particles::ordinal) {
        observe_watering_spray(set, nx::g_frame.load(std::memory_order_relaxed));
        return;
    }
    if (ordinal == native_scene::watering_particles::damp_ordinal ||
        ordinal == native_scene::watering_particles::special_damp_ordinal) {
        const auto frame = nx::g_frame.load(std::memory_order_relaxed);
        observe_watering_damp(set, frame);
        const auto& splash = ordinal == native_scene::watering_particles::damp_ordinal ? watering_splash : special_watering_splash;
        observe_surface_splash(set, frame, splash);
        return;
    }
    if (ordinal == native_scene::watering_particles::water_splash_ordinal) {
        const auto frame = nx::g_frame.load(std::memory_order_relaxed);
        observe_surface_splash(set, frame, river_watering_sprite);
        observe_surface_splash(set, frame, river_watering_ring);
        return;
    }
    namespace swim = native_scene::swimming_wake;
    if (ordinal >= swim::effects.front().ordinal && ordinal <= swim::effects.back().ordinal) {
        const auto effect = std::ranges::find(swim::effects, ordinal, &swim::Effect::ordinal);
        if (effect != swim::effects.end()) {
            observe_swimming_wake(set, *effect);
            return;
        }
    }
    namespace ripples = native_scene::river_ripples;
    if (ordinal >= ripples::effects.front().ordinal && ordinal <= ripples::effects.back().ordinal) {
        observe_river_ripple(set, ripples::effects[ordinal - ripples::effects.front().ordinal]);
        return;
    }
    namespace leaves = native_scene::tree_leaf_particles;
    if (ordinal >= leaves::effects.front().ordinal && ordinal <= leaves::effects.back().ordinal) {
        const auto effect = std::ranges::find(leaves::effects, ordinal, &leaves::Effect::ordinal);
        if (effect != leaves::effects.end()) {
            std::array<ParticlePlacement, emitter_limit> placements;
            const auto mesh = native_furniture_source::reaction_reference(effect->name, 0);
            const auto emitter = nx::ld<Address>(set + 0x160);
            const auto count = mesh && emitter ? sample_tree_leaves(emitter, *effect, *mesh, placements) : 0;
            for (auto& leaf : std::span(placements).first(count)) leaf.emitter_source = set;
            const auto frame = nx::g_frame.load(std::memory_order_relaxed);
            publish(frame, std::span(placements).first(count), set);
            return;
        }
    }
    for (const auto& effect : native_scene::fountain_effects::effects) {
        if (ordinal != effect.ordinal) continue;
        observe_fountain(set, effect);
        return;
    }
    if (ordinal == native_scene::wisp_flame::ordinal) {
        observe_wisp_flame(set, nx::g_frame.load(std::memory_order_relaxed));
        return;
    }
    if (ordinal == native_scene::reaction_particles::festivale_paper_ordinal) {
        observe_festivale_paper(set, nx::g_frame.load(std::memory_order_relaxed));
        return;
    }
    for (const auto& effect : native_scene::furnishing_flow::effects) {
        if (ordinal != effect.ordinal && effect.shutoff_ordinal != ordinal) continue;
        observe_furnishing_flow(set, effect, effect.shutoff_ordinal == ordinal);
        return;
    }
    if (ordinal == native_scene::chimney_smoke::ordinal) {
        observe_chimney(nx::ld<Address>(set + 0x160), nx::g_frame.load(std::memory_order_relaxed));
        return;
    }
    const auto flame_effect = std::ranges::find(native_scene::furnishing_flame::effects, ordinal,
                                                &native_scene::furnishing_flame::Effect::ordinal);
    if (std::ranges::find(native_scene::fire_smoke::sets, ordinal) != native_scene::fire_smoke::sets.end()) {
        observe_outdoor_fire(set, flame_effect != native_scene::furnishing_flame::effects.end() ? &*flame_effect : nullptr,
                             native_scene::fire_ignition::program(ordinal));
        return;
    }
    if (flame_effect != native_scene::furnishing_flame::effects.end()) {
        auto emitter = nx::ld<Address>(set + 0x160);
        const auto frame = nx::g_frame.load(std::memory_order_relaxed);
        for (size_t i = 0; emitter && i < 16; ++i) {
            if (auto flame = sample_flame(emitter, *flame_effect)) {
                flame->emitter_source = set;
                publish(frame, {&*flame, 1}, set);
                return;
            }
            emitter = nx::ld<Address>(emitter + 0x80);
        }
        publish(frame, {}, set);
        return;
    }
    const bool reaction = reaction_ordinal(ordinal);
    if (!fishing_ordinal(ordinal) && (!reaction || !native_furniture_source::reaction_particles_enabled())) return;
    const auto member = std::ranges::find(effects, ordinal, &native_scene::reaction_particles::Effect::ordinal);
    static const auto references = [] {
        std::array<std::array<std::optional<uint32_t>, native_scene::reaction_particles::max_materials>,
                   effects.size()> result{};
        for (size_t i = 0; i < effects.size(); ++i) {
            const auto& effect = effects[i];
            if (fishing_ordinal(effect.ordinal) || native_furniture_source::reaction_particles_enabled())
                for (uint32_t material = 0; material < effect.material_count; ++material)
                    result[i][material] = native_furniture_source::reaction_reference(effect.name, material);
        }
        return result;
    }();
    const auto effect = static_cast<uint32_t>(member - effects.begin());
    const auto frame = nx::g_frame.load(std::memory_order_relaxed);
    std::array<ParticlePlacement, max_particles> particles;
    auto emitter = nx::ld<Address>(set + 0x160);
    size_t count{};
    for (size_t i = 0; emitter && i < 16 && count < particles.size(); ++i) {
        auto remaining = std::span(particles).subspan(count);
        std::optional<size_t> sparkle;
        if (ordinal == 0x3c9) {
            const auto resource = nx::ld<Address>(emitter + 0xa0);
            if (joy_sparkle_resource(resource)) sparkle = sample_joy_sparkles(emitter, resource, effect, remaining);
        }
        const auto* binding = member == effects.end() ? nullptr : emitter_binding(*member, emitter, i);
        if (sparkle) {
            count += *sparkle;
        } else if (binding) {
            count += sample_emitter(emitter, *binding, effect, references[effect], remaining);
        } else if (reaction && nx::ld<uint32_t>(emitter + 0x28)) {
            if (const auto texture = sprite_texture(emitter)) {
                const std::array mesh{native_furniture_source::reaction_reference(sprite_model, ordinal, texture)};
                count += sample_emitter(emitter, {0, no_binding, texture, no_binding}, effect, mesh, remaining, true);
            }
        }
        emitter = nx::ld<Address>(emitter + 0x80);
    }
    if (!reaction) {
        for (size_t i = 0; i < count; ++i) particles[i].emitter_source = set;
    }
    publish(frame, std::span(particles).first(count), reaction ? 0 : set);
}

inline Vector unit_axis(Vector axis) {
    const float length = std::sqrt(axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2]);
    if (!(length > 0) || !std::isfinite(length)) return {};
    for (auto& value : axis) value /= length;
    return axis;
}

inline Vector cross(Vector a, Vector b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}

inline float dot(Vector a, Vector b) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

inline std::optional<Vector> perspective_eye(std::span<const float, 16> camera) {
    const Vector right{camera[0], camera[1], camera[2]}, up{camera[4], camera[5], camera[6]},
                 depth{camera[12], camera[13], camera[14]};
    const auto u = cross(up, depth), v = cross(depth, right), w = cross(right, up);
    const float determinant = dot(right, u);
    if (!std::isfinite(determinant) || std::abs(determinant) < 1e-6f) return {};
    Vector eye{};
    for (size_t i = 0; i < eye.size(); ++i)
        eye[i] = -(u[i] * camera[3] + v[i] * camera[7] + w[i] * camera[15]) / determinant;
    return eye;
}

inline std::array<Vector, 2> rotated_billboard_axes(const Vector& rotation) {
    const auto [x, y, z] = rotation;
    const float sx = std::sin(x), cx = std::cos(x), sy = std::sin(y), cy = std::cos(y);
    const float sz = std::sin(z), cz = std::cos(z);
    return {{{cz * cy, sz * cx * cy + sx * sy, sz * sx * cy - cx * sy},
             {-sz, cz * cx, cz * sx}}};
}

template <class Instance>
inline void append(uint64_t frame, std::span<const float, 16> camera, std::vector<Instance>& instances, size_t limit,
                   std::optional<std::array<float, 4>> drum = {},
                   std::vector<native_scene::ParticleMaterialMotion>* particle_motion = nullptr) {
    if (!native_furniture_source::enabled()) return;
    std::lock_guard guard(capture_lock);
    if ((frame != observed_frame && frame != rain_frame) || instances.size() >= limit) return;
    const auto count = frame == observed_frame ? std::min(observed_count, limit - instances.size()) : 0;
    const auto right = unit_axis({camera[0], camera[1], camera[2]});
    // The Vulkan projection flips the view's vertical axis.
    const auto up = unit_axis({-camera[4], -camera[5], -camera[6]});
    const auto facing = cross(right, up);
    static const bool trace = std::getenv("NX_REACTION_WITNESS") != nullptr;
    size_t flower_count{};
    size_t sprite_count{};
    std::array<size_t, 3> ripple_counts{};
    std::array<uint32_t, effects.size()> material_masks{};
    const ParticlePlacement* first_flower{};
    std::optional<Vector> eye;
    for (size_t i = 0; i < count; ++i) {
        const auto& particle = observed[i];
        if (particle_motion && particle.material_motion)
            particle_motion->push_back({static_cast<uint32_t>(instances.size()), *particle.material_motion});
        auto& instance = instances.emplace_back();
        instance.mesh = particle.mesh;
        std::ranges::copy(particle.rgba, instance.rgba);
        std::ranges::copy(particle.model, instance.model);
        if (particle.view_aligned_model) {
            for (size_t row = 0; row < 3; ++row) {
                const Vector basis{right[row], up[row], facing[row]};
                for (size_t axis = 0; axis < 3; ++axis) {
                    const Vector local{particle.model[axis], particle.model[4 + axis], particle.model[8 + axis]};
                    instance.model[4 * row + axis] = dot(basis, local);
                }
                const Vector offset{particle.origin_x, particle.origin_y, particle.view_offset};
                const Vector world_axes{instance.model[4 * row], instance.model[4 * row + 1], instance.model[4 * row + 2]};
                instance.model[4 * row + 3] += dot(world_axes, offset);
            }
        } else if (particle.billboard_rotation) {
            const auto axes = rotated_billboard_axes(*particle.billboard_rotation);
            const auto normal = cross(axes[0], axes[1]);
            float perspective_scale = 1.f;
            if (particle.distance_limit > 0.f) {
                if (!eye) eye = perspective_eye(camera);
                if (eye) {
                    const float distance = std::hypot((*eye)[0] - particle.model[3], (*eye)[1] - particle.model[7],
                                                      (*eye)[2] - particle.model[11]);
                    perspective_scale = std::min(distance / particle.distance_limit, 1.f);
                }
                if (trace && !(frame % 15))
                    std::fprintf(stderr, "live chimney smoke frame=%llu age=%.3f scale=%.3f/%.3f distance=%.3f center=%.3f/%.3f/%.3f\n",
                                 static_cast<unsigned long long>(frame), particle.rgba[1], particle.billboard_scale[0],
                                 particle.billboard_scale[1], perspective_scale, particle.model[3], particle.model[7], particle.model[11]);
            }
            for (size_t row = 0; row < 3; ++row) {
                const Vector view{right[row], up[row], facing[row]};
                instance.model[4 * row] = dot(axes[0], view) * particle.billboard_scale[0] * perspective_scale;
                instance.model[4 * row + 1] = dot(axes[1], view) * particle.billboard_scale[1] * perspective_scale;
                instance.model[4 * row + 2] = facing[row] * particle.billboard_scale[2];
                instance.model[4 * row + 3] += dot(normal, view) * particle.view_offset;
            }
            if (particle.billboard_stretch != Vector{}) {
                const auto direction = unit_axis(particle.billboard_stretch);
                const auto& size = particle.billboard_scale;
                const float radius = std::hypot(size[0], size[1]) * perspective_scale;
                if (radius > 0.f) {
                    const Vector x{instance.model[0], instance.model[4], instance.model[8]};
                    const Vector y{instance.model[1], instance.model[5], instance.model[9]};
                    const float along_x = dot(x, direction) / radius;
                    const float along_y = dot(y, direction) / radius;
                    for (size_t row = 0; row < 3; ++row) {
                        instance.model[row * 4] += along_x * particle.billboard_stretch[row];
                        instance.model[row * 4 + 1] += along_y * particle.billboard_stretch[row];
                    }
                }
            }
        } else if (particle.billboard) {
            float perspective_scale = 1.f;
            if (particle.minimum_size_distance > 0.f) {
                if (!eye) eye = perspective_eye(camera);
                if (eye) {
                    Vector center{particle.model[3], particle.model[7], particle.model[11]};
                    if (drum && (*drum)[0] != 0.f && (*drum)[2] != 0.f) {
                        const auto [angle, offset, intensity, radius_base] = *drum;
                        const float radians = (center[2] + offset) * angle * (radians_per_degree / 160.f);
                        const float radius = radius_base / angle;
                        const float height = center[1] + radius;
                        center[1] += intensity * (height * std::cos(radians) - radius - center[1]);
                        center[2] += intensity * (height * std::sin(radians) - center[2]);
                    }
                    const float distance = std::hypot((*eye)[0] - center[0], (*eye)[1] - center[1], (*eye)[2] - center[2]);
                    perspective_scale = std::max(distance / particle.minimum_size_distance, 1.f);
                }
            }
            const auto direction = unit_axis(particle.billboard_direction);
            const auto perpendicular = unit_axis(cross(direction, facing));
            const auto& billboard_up = perpendicular != Vector{} ? direction : up;
            const auto& billboard_right = perpendicular != Vector{} ? perpendicular : right;
            const auto mesh_forward = particle.direction_aligned_model ? cross(billboard_right, billboard_up) : facing;
            const float cosine = particle.roll ? std::cos(particle.roll) : 1.f;
            const float sine = particle.roll ? std::sin(particle.roll) : 0.f;
            const float uv_cosine = particle.uv_roll ? std::cos(particle.uv_roll) : 1.f;
            const float uv_sine = particle.uv_roll ? std::sin(particle.uv_roll) : 0.f;
            for (size_t row = 0; row < 3; ++row) {
                const float x = (billboard_right[row] * cosine + billboard_up[row] * sine) *
                                particle.billboard_scale[0] * perspective_scale;
                const float y = (billboard_up[row] * cosine - billboard_right[row] * sine) *
                                particle.billboard_scale[1] * perspective_scale;
                instance.model[4 * row] = x * uv_cosine + y * uv_sine;
                instance.model[4 * row + 1] = y * uv_cosine - x * uv_sine;
                instance.model[4 * row + 2] = mesh_forward[row] * particle.billboard_scale[2];
                instance.model[4 * row + 3] += x * particle.origin_x + y * particle.origin_y +
                                                facing[row] * particle.view_offset;
            }
            if (particle.billboard_stretch != Vector{}) {
                const auto axis = unit_axis(particle.billboard_stretch);
                const auto& scale = particle.billboard_scale;
                const float half_diagonal = std::hypot(scale[0], scale[1]);
                if (half_diagonal > 0.f) {
                    // Every corner has this radius, so the stock stretch is affine across the quad.
                    const float along_right = dot(right, axis) * scale[0] / half_diagonal;
                    const float along_up = dot(up, axis) * scale[1] / half_diagonal;
                    for (size_t row = 0; row < 3; ++row) {
                        instance.model[4 * row] += along_right * particle.billboard_stretch[row];
                        instance.model[4 * row + 1] += along_up * particle.billboard_stretch[row];
                    }
                }
            }
        } else if (particle.view_offset != 0.f) {
            for (size_t row = 0; row < 3; ++row)
                instance.model[4 * row + 3] += facing[row] * particle.view_offset;
        }
        if (trace && particle.effect == 0) {
            ++flower_count;
            if (!first_flower) first_flower = &particle;
        } else if (trace && particle.effect == 1 && particle.material != UINT32_MAX) {
            ++ripple_counts[particle.material];
        }
        if (trace && particle.material == UINT32_MAX) {
            ++sprite_count;
            if (particle.effect == 1) ++ripple_counts[2];
        } else if (trace && particle.effect < effects.size()) {
            material_masks[particle.effect] |= 1u << particle.material;
        }
    }
    if (first_flower && (frame & 3) == 0)
        std::fprintf(stderr, "live reaction particles frame=%llu count=%zu first=%.3f/%.3f/%.3f opacity=%.4f\n",
                     static_cast<unsigned long long>(frame), flower_count, first_flower->model[3],
                     first_flower->model[7], first_flower->model[11], first_flower->rgba[3]);
    if (trace && (frame & 3) == 0 && (ripple_counts[0] || ripple_counts[1] || ripple_counts[2]))
        std::fprintf(stderr, "live reaction ripple frame=%llu glow=%zu ring=%zu sparkles=%zu\n",
                     static_cast<unsigned long long>(frame), ripple_counts[0], ripple_counts[1], ripple_counts[2]);
    if (sprite_count && (frame & 3) == 0)
        std::fprintf(stderr, "live reaction sprites frame=%llu count=%zu\n", static_cast<unsigned long long>(frame), sprite_count);
    if (trace)
        for (size_t i = 2; i < effects.size(); ++i)
            if (material_masks[i])
                std::fprintf(stderr, "live reaction effect %.*s frame=%llu materials=%x\n", int(effects[i].name.size()),
                             effects[i].name.data(), static_cast<unsigned long long>(frame), material_masks[i]);
    if (drum) append_rain_weather(frame, right, up, instances, limit);
}

}  // namespace native_reaction_particles
