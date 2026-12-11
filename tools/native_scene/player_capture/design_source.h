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
};

inline std::mutex designs_lock;
inline std::map<Texture, CompletedDesign> completed;
inline uint64_t sequence{};

inline void observe_completed(uint64_t job, uint64_t resource) {
    if (!resource || !native_furniture_source::enabled() ||
        nx::ld<uint32_t>(job + 0x4054) != 5 || nx::ld<uint32_t>(job + 0x4040) != 2 ||
        nx::ld<uint32_t>(job + 0x4038) != native_scene::design_channel::side ||
        nx::ld<uint32_t>(job + 0x403c) != native_scene::design_channel::side) return;
    const auto descriptor = nx::ld<uint64_t>(resource + 0x380);
    if (!descriptor) return;
    const Texture texture{nx::ld<uint64_t>(descriptor + 0x88), nx::ld<uint64_t>(descriptor + 0x90)};
    if (!texture[0] || !texture[1]) return;

    // The checkout clears the linear palette-expanded pixels after returning the texture resource.
    Pixels pixels;
    SIZE_T copied{};
    if (!ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(job + 0x10),
                           pixels.data(), pixels.size(), &copied) || copied != pixels.size()) return;
    std::lock_guard guard(designs_lock);
    if (completed.size() >= native_scene::asset_channel::capacity && !completed.contains(texture)) {
        const auto oldest = std::ranges::min_element(completed, {}, [](const auto& entry) { return entry.second.order; });
        completed.erase(oldest);
    }
    completed.insert_or_assign(texture, CompletedDesign{pixels, 0, ++sequence});
}

inline std::optional<uint32_t> shirt_reference(const Texture& texture, uint32_t item, uint32_t bones) {
    using namespace native_scene::asset_channel;
    if (!texture[0] || !texture[1] || bones != 18) return {};
    std::scoped_lock guard(designs_lock, native_furniture_source::lock);
    const auto found = completed.find(texture);
    if (found == completed.end()) return {};
    auto& design = found->second;
    if (!design.published) {
        static native_scene::design_channel::Publisher publisher(_wgetenv(L"NX_NATIVE_SCENE_CHANNEL"));
        design.published = publisher.publish(design.pixels);
        if (!design.published) return {};
    }
    design.order = ++sequence;
    Asset request;
    Asset::assign(request.archive, "tops");
    Asset::assign(request.model, custom_shirt);
    request.item_id = item;
    request.bone_count = bones;
    request.kind = Kind::custom_shirt;
    request.body_digest = design.published;
    return native_furniture_source::enroll(request);
}

}  // namespace native_design_source
