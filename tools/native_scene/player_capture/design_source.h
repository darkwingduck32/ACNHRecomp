#pragma once

#include "../design_channel.h"
#include "../model_capture/furniture_source.h"

#include <nx/runtime.h>

namespace native_design_source {
using Texture = std::array<uint64_t, 2>;
using native_scene::design_channel::Pixels;

struct CompletedDesign {
    Pixels pixels;
    uint64_t published{};
    uint64_t order{};
    uint64_t scaled_descriptor{};
};

inline std::mutex designs_lock;
inline std::map<Texture, CompletedDesign> completed;
inline uint64_t sequence{};
inline constexpr size_t basic_slots = 100;

struct GroundDesign {
    Pixels pixels;
    std::optional<uint32_t> mesh;
};
inline std::array<std::optional<GroundDesign>, basic_slots> ground_designs;

inline std::optional<Pixels> read_pixels(uint64_t job) {
    if (nx::ld<uint32_t>(job + 0x4038) != native_scene::design_channel::side ||
        nx::ld<uint32_t>(job + 0x403c) != native_scene::design_channel::side) return {};
    Pixels pixels;
    SIZE_T copied{};
    if (!ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(job + 0x10),
                           pixels.data(), pixels.size(), &copied) || copied != pixels.size()) return {};
    return pixels;
}

inline void save_design(uint64_t job, uint64_t resource, bool scaled) {
    // The checkout clears the linear palette-expanded pixels after returning the texture resource.
    const auto pixels = read_pixels(job);
    if (!pixels) return;
    const auto descriptor = nx::ld<uint64_t>(resource + 0x380);
    if (!descriptor) return;
    const Texture texture{nx::ld<uint64_t>(descriptor + 0x88), scaled ? 0 : nx::ld<uint64_t>(descriptor + 0x90)};
    if (!texture[0] || (!scaled && !texture[1])) return;

    std::lock_guard guard(designs_lock);
    if (completed.size() >= native_scene::design_channel::retained_designs && !completed.contains(texture)) {
        const auto oldest = std::ranges::min_element(completed, {}, [](const auto& entry) { return entry.second.order; });
        completed.erase(oldest);
    }
    completed.insert_or_assign(texture, CompletedDesign{*pixels, 0, ++sequence, scaled ? descriptor : 0});
}

inline void observe_completed(uint64_t job, uint64_t resource) {
    if (!resource || !native_furniture_source::enabled() || nx::ld<uint32_t>(job + 0x4054) != 5) return;
    const auto mode = nx::ld<uint32_t>(job + 0x4040);
    if (mode != 1 && mode != 2) return;
    save_design(job, resource, false);
}

inline void observe_scaled(uint64_t job, uint64_t resource) {
    if (!resource || !native_furniture_source::enabled() || nx::ld<uint32_t>(job + 0x4040) != 1) return;
    save_design(job, resource, true);
}

inline void observe_ground_pixels(uint64_t job) {
    if (!native_furniture_source::enabled() || nx::ld<uint32_t>(job + 0x4040) != 1) return;
    const auto slot = nx::ld<uint16_t>(job + 0x4018);
    if (slot >= ground_designs.size()) return;
    const auto pixels = read_pixels(job);
    if (!pixels) return;
    std::lock_guard guard(designs_lock);
    auto& design = ground_designs[slot];
    if (!design || design->pixels != *pixels) design = GroundDesign{*pixels, {}};
}

// Both callers hold the design and registry locks.
inline uint64_t publish(const Pixels& pixels) {
    static native_scene::design_channel::Publisher publisher(_wgetenv(L"NX_NATIVE_SCENE_CHANNEL"));
    return publisher.publish(pixels);
}

inline std::optional<uint32_t> ground_reference(uint16_t slot) {
    using namespace native_scene::asset_channel;
    if (slot >= ground_designs.size()) return {};
    std::scoped_lock guard(designs_lock, native_furniture_source::lock);
    auto& design = ground_designs[slot];
    if (!design) return {};
    if (design->mesh) return design->mesh;
    const auto digest = publish(design->pixels);
    if (!digest) return {};
    Asset request;
    Asset::assign(request.archive, ground_design_archive);
    Asset::assign(request.model, ground_design_model);
    request.bone_count = 1;
    request.kind = Kind::ground_design;
    request.body_digest = digest;
    design->mesh = native_furniture_source::enroll(request);
    return design->mesh;
}

inline std::optional<uint32_t> reference(const Texture& texture, native_scene::asset_channel::Asset request) {
    using namespace native_scene::asset_channel;
    if (!texture[0] || !texture[1]) return {};
    std::scoped_lock guard(designs_lock, native_furniture_source::lock);
    const Texture scaled{texture[0], 0};
    auto found = request.kind == Kind::island_flag ? completed.end() : completed.find(texture);
    if (found == completed.end()) found = completed.find(scaled);
    if (found == completed.end()) return {};
    auto& design = found->second;
    if (design.scaled_descriptor) {
        // The upload writes to the resource before the render view is renewed.
        SIZE_T copied{};
        Texture current{};
        if (!ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(design.scaled_descriptor + 0x88),
                               current.data(), sizeof(current), &copied) || copied != sizeof(current) || current != texture)
            return {};
    }
    if (!design.published) {
        design.published = publish(design.pixels);
        if (!design.published) return {};
    }
    design.order = ++sequence;
    request.body_digest = design.published;
    return native_furniture_source::enroll(request);
}

inline std::optional<uint32_t> shirt_reference(const Texture& texture, uint32_t item, uint32_t bones) {
    using namespace native_scene::asset_channel;
    if (bones != 18) return {};
    Asset request;
    Asset::assign(request.archive, "tops");
    Asset::assign(request.model, custom_shirt);
    request.item_id = item;
    request.bone_count = bones;
    request.kind = Kind::custom_shirt;
    return reference(texture, request);
}

inline std::optional<uint32_t> face_paint_reference(const Texture& texture) {
    using namespace native_scene::asset_channel;
    Asset request;
    Asset::assign(request.archive, "PlayerBody");
    Asset::assign(request.model, face_paint_shape);
    request.bone_count = 1;
    request.kind = Kind::face_paint;
    return reference(texture, request);
}

inline std::optional<uint32_t> flag_reference(const Texture& texture, std::string_view archive, uint32_t bones) {
    using namespace native_scene::asset_channel;
    if (!bones || bones != island_flag_bones(archive)) return {};
    Asset request;
    Asset::assign(request.archive, archive);
    Asset::assign(request.model, island_flag_shape);
    request.bone_count = bones;
    request.kind = Kind::island_flag;
    return reference(texture, request);
}

inline std::optional<uint32_t> easel_reference(const Texture& texture, uint32_t visible_shapes) {
    using namespace native_scene::asset_channel;
    Asset request;
    Asset::assign(request.archive, design_easel);
    Asset::assign(request.model, design_easel);
    request.bone_count = 1;
    request.item_id = visible_shapes;
    request.kind = Kind::design_easel;
    return reference(texture, request);
}

}  // namespace native_design_source
