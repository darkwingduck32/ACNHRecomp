#pragma once

#include "park_probe_illuminance.h"

#include <mutex>
#include <optional>
#include <utility>

namespace native_scene {

struct RoomProbeIlluminanceGeneration {
    uint64_t source_frame{};
    // Local original-scene identities. Only the lobe vectors cross the scene stream.
    uint64_t owner{}, target{};
    ParkProbeIlluminance lobes;

    bool operator==(const RoomProbeIlluminanceGeneration&) const = default;
};

template<class Reader>
std::optional<RoomProbeIlluminanceGeneration> read_room_probe_illuminance_generation(
    const Reader& read, uint64_t source_frame, uint64_t base, uint64_t owner, uint64_t manager) {
    if (!source_frame || !base || !owner || !manager) return {};
    const auto take = [&read](auto& value, uint64_t address) {
        return address && read(&value, address, sizeof(value));
    };
    const auto parameter = [&](auto& value, uint64_t address, uint64_t expected_getter) {
        uint64_t table{}, getter{};
        // Verified ACNH 3.0.3 read-only getters all return parameter + 0x24.
        return take(table, address) && table && take(getter, table + 0xf0) &&
               getter == base + expected_getter && take(value, address + 0x24);
    };

    RoomProbeIlluminanceGeneration result{source_frame, owner};
    uint64_t array{}, owner_link{}, current_manager{};
    uint32_t levels{}, count{};
    uint16_t width{}, height{};
    constexpr uint32_t max_parameters = 8;
    // The room atlas layout has one base mip and a diffuse level at levels - 2.
    if (!take(owner_link, owner + 0x280) || !owner_link ||
        !take(current_manager, owner_link + 8) || current_manager != manager ||
        !take(result.target, owner + 0x2a8) || !result.target || !take(levels, owner + 0x684) || levels != 6 ||
        !take(width, result.target + 0x30) || width != 512 || !take(height, result.target + 0x32) || height != 256 ||
        !take(count, manager + 0x1f8) || count > max_parameters ||
        !take(array, manager + 0x200) || (count && !array)) return {};

    for (uint32_t index = 0; index < count; ++index) {
        uint64_t object{};
        uint8_t enabled{}, diffuse{};
        if (!take(object, array + uint64_t{index} * 8) || !object ||
            !parameter(enabled, object + 0x158, 0x628568) || enabled > 1) return {};
        if (!enabled) continue;
        ParkProbeLobe lobe{};
        if (!parameter(diffuse, object + 0x230, 0x628568) || diffuse > 1 ||
            !parameter(lobe.light_travel, object + 0x188, 0x5ffa88) ||
            !parameter(lobe.roughness, object + 0x200, 0x60cba4) ||
            !parameter(lobe.color, object + 0x1c0, 0x648840)) return {};
        auto& selected = diffuse ? result.lobes.diffuse : result.lobes.base;
        if (selected.size() >= max_park_probe_lobes) return {};
        selected.push_back(lobe);
    }
    return valid_park_probe_illuminance(result.lobes) ? std::optional{std::move(result)} : std::nullopt;
}

class RoomProbeIlluminanceLatch {
public:
    void observe(RoomProbeIlluminanceGeneration generation) {
        if (!generation.source_frame || !generation.owner || !generation.target ||
            !valid_park_probe_illuminance(generation.lobes)) return;
        std::lock_guard guard(mutex_);
        auto& slot = history_[generation.source_frame % history_.size()];
        if (slot.source_frame > generation.source_frame) return;
        if (slot.source_frame != generation.source_frame) {
            slot = {generation.source_frame, std::move(generation)};
        } else if (slot.generation && *slot.generation != generation) {
            // A competing probe cannot borrow this camera cycle's generation.
            slot.generation.reset();
        }
    }

    std::optional<RoomProbeIlluminanceGeneration> for_faces(uint64_t current_frame, uint64_t first_room_frame,
        const std::array<uint64_t, 6>& face_frames, uint64_t expected_probe_owner = 0) const {
        if (!first_room_frame || face_frames.front() < first_room_frame || face_frames.back() >= current_frame) return {};
        for (size_t face = 1; face < face_frames.size(); ++face)
            if (face_frames[face] <= face_frames[face - 1] || face_frames[face] - face_frames[face - 1] != 1) return {};

        const auto generation_frame = face_frames.back() + 1;
        std::lock_guard guard(mutex_);
        const auto& slot = history_[generation_frame % history_.size()];
        if (slot.source_frame != generation_frame || !slot.generation ||
            (expected_probe_owner && slot.generation->owner != expected_probe_owner)) return {};
        return slot.generation;
    }

    void reset() {
        std::lock_guard guard(mutex_);
        history_ = {};
    }

private:
    struct Slot {
        uint64_t source_frame{};
        std::optional<RoomProbeIlluminanceGeneration> generation;
    };
    mutable std::mutex mutex_;
    std::array<Slot, 16> history_{};
};

inline RoomProbeIlluminanceLatch& room_probe_illuminance_latch() {
    static RoomProbeIlluminanceLatch latch;
    return latch;
}

}  // namespace native_scene
