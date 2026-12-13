#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace native_scene {

using RoomShadeRows = std::array<std::array<float, 4>, 3>;

inline constexpr RoomShadeRows room_shade_identity{{
    {1.f, 0.f, 0.f, 0.f}, {0.f, 1.f, 0.f, 0.f}, {0.f, 0.f, 0.f, 1.f},
}};

struct RoomShadeProjection {
    RoomShadeRows rows = room_shade_identity;
    float strength = 0.f;
};

struct RoomShadeProjectionSource {
    RoomShadeRows rows = room_shade_identity;
    float density = 0.f;
    float fade = 0.f;
    std::uint64_t renderer = 0;
    std::uint64_t shadow_manager = 0;
    std::uint64_t entry = 0;
    std::uint64_t light = 0;
    bool active = false;
    bool uses_pass_basis = false;
};

inline bool valid_room_shade_rows(const RoomShadeRows& rows) {
    for (const auto& row : rows) {
        for (const float component : row) {
            if (!std::isfinite(component)) return false;
        }
    }
    return std::any_of(rows.back().begin(), rows.back().end(),
                       [](float component) { return component != 0.f; });
}

inline bool valid_room_shade_projection(const RoomShadeProjection& shade) {
    return shade.strength >= 0.f && shade.strength <= 1.f && valid_room_shade_rows(shade.rows);
}

// Page-safe Reader signature: bool(void* output, uint64_t guest_address, size_t size).
// The renderer must come from the primary FramePublication callback's x0.
template<class Reader>
std::optional<RoomShadeProjectionSource> read_room_shade_projection_source(
    std::uint64_t module, std::uint64_t renderer, const Reader& read) {
    constexpr std::uint64_t registry_address = 0x4abdcb8;
    constexpr std::uint64_t projector_vtable = 0x4a67310;
    constexpr std::int32_t max_renderer_count = 4096;
    std::uint64_t registry_root = 0;
    std::uint64_t registry = 0;
    std::uint64_t renderers = 0;
    std::int32_t renderer_count = 0;
    if (!module || !renderer ||
        !read(&registry_root, module + registry_address, sizeof(registry_root)) ||
        !registry_root || !read(&registry, registry_root, sizeof(registry)) || !registry ||
        !read(&renderer_count, registry + 0x30, sizeof(renderer_count)) ||
        renderer_count <= 0 || renderer_count > max_renderer_count ||
        !read(&renderers, registry + 0x38, sizeof(renderers)) || !renderers) {
        return std::nullopt;
    }

    std::int32_t matching_renderers = 0;
    for (std::int32_t slot = 0; slot < renderer_count; ++slot) {
        std::uint64_t candidate = 0;
        if (!read(&candidate, renderers + sizeof(candidate) * slot, sizeof(candidate))) {
            return std::nullopt;
        }
        if (candidate == renderer) ++matching_renderers;
    }
    if (matching_renderers != 1) return std::nullopt;

    RoomShadeProjectionSource source;
    source.renderer = renderer;
    source.shadow_manager = renderer + 0x15f8;
    std::int32_t entry_count = 0;
    if (!read(&entry_count, source.shadow_manager + 0x15d0, sizeof(entry_count)) ||
        entry_count < 0) {
        return std::nullopt;
    }
    if (!entry_count) return source;

    // Main +0x39b1090 packs this first evaluated entry into cGSysProjection0.
    // The original substitutes a neutral texture when the entry is inactive.
    std::uint8_t active = 0;
    if (!read(&source.entry, source.shadow_manager + 0x15d8, sizeof(source.entry)) ||
        !source.entry || !read(&active, source.entry + 0x5a8, sizeof(active)) || active > 1) {
        return std::nullopt;
    }
    if (!active) return source;
    source.active = true;

    std::uint64_t vtable = 0;
    std::uint64_t config = 0;
    std::uint8_t pass_flag = 0;
    if (!read(&source.light, source.entry + 0x468, sizeof(source.light)) || !source.light ||
        !read(&vtable, source.light, sizeof(vtable)) || vtable != module + projector_vtable ||
        !read(&source.density, source.entry + 0x4d8, sizeof(source.density)) ||
        !read(&source.fade, source.entry + 0x59c, sizeof(source.fade)) ||
        !read(&config, source.shadow_manager + 0x8, sizeof(config)) || !config ||
        !read(&pass_flag, config + 0x1b00, sizeof(pass_flag))) {
        return std::nullopt;
    }
    if (!std::isfinite(source.density) || !std::isfinite(source.fade)) return std::nullopt;
    source.uses_pass_basis = pass_flag != 0;

    constexpr std::array<std::uint64_t, 3> row_offsets{0x550, 0x560, 0x580};
    for (std::size_t row = 0; row < source.rows.size(); ++row) {
        if (!read(&source.rows[row], source.entry + row_offsets[row], sizeof(source.rows[row]))) {
            return std::nullopt;
        }
    }
    if (!valid_room_shade_rows(source.rows)) return std::nullopt;
    return source;
}

// The verified context is the second argument to main +0x39b1090. Its pass
// can differ from the publisher's draw context when stock prepares other views.
template<class Reader>
std::optional<RoomShadeRows> read_room_shade_pass_basis(
    std::uint64_t verified_draw_context, const Reader& read) {
    std::uint64_t passes = 0;
    std::uint8_t pass = 0;
    if (!verified_draw_context ||
        !read(&passes, verified_draw_context + 0x18, sizeof(passes)) || !passes ||
        !read(&pass, verified_draw_context + 0x3cb, sizeof(pass))) {
        return std::nullopt;
    }
    RoomShadeRows basis;
    const std::uint64_t block = passes + 0x410 * std::uint64_t{pass};
    if (!read(&basis, block + 0x30, sizeof(basis)) || !valid_room_shade_rows(basis)) {
        return std::nullopt;
    }
    return basis;
}

inline std::optional<RoomShadeProjection> make_room_shade_projection(
    const RoomShadeProjectionSource& source,
    const std::optional<RoomShadeRows>& pass_basis = {}) {
    if (!source.active) return RoomShadeProjection{};
    if (!valid_room_shade_rows(source.rows) || !std::isfinite(source.density) ||
        !std::isfinite(source.fade)) {
        return std::nullopt;
    }

    RoomShadeProjection projection;
    projection.strength = std::clamp(source.density, 0.f, 1.f) * std::clamp(source.fade, 0.f, 1.f);
    if (projection.strength == 0.f) return projection;
    projection.rows = source.rows;
    if (!source.uses_pass_basis) return projection;
    if (!pass_basis || !valid_room_shade_rows(*pass_basis)) return std::nullopt;

    // Match +0x39b2488..0x39b2514: three basis rows, two FMAs, then add W.
    for (std::size_t row = 0; row < projection.rows.size(); ++row) {
        const auto& original = source.rows[row];
        auto& transformed = projection.rows[row];
        for (std::size_t column = 0; column < transformed.size(); ++column) {
            transformed[column] = std::fma((*pass_basis)[2][column], original[2],
                std::fma((*pass_basis)[1][column], original[1],
                    (*pass_basis)[0][column] * original[0]));
        }
        transformed[3] += original[3];
    }
    if (!valid_room_shade_rows(projection.rows)) return std::nullopt;
    return projection;
}

// FramePublication selects view zero. The projection dispatcher at +0x39082ec
// computes the same draw-context slot from renderer +0x110 for that view.
template<class Reader>
std::optional<RoomShadeProjection> read_room_shade_projection(
    std::uint64_t module, std::uint64_t renderer, const Reader& read) {
    const auto source = read_room_shade_projection_source(module, renderer, read);
    if (!source) return std::nullopt;
    const auto projection = make_room_shade_projection(*source);
    if (projection || !source->uses_pass_basis) return projection;

    std::uint64_t primary_view = 0;
    if (!read(&primary_view, renderer + 0x110, sizeof(primary_view))) return std::nullopt;
    return make_room_shade_projection(*source, read_room_shade_pass_basis(primary_view, read));
}

}  // namespace native_scene
