#pragma once

namespace native_shadow {
using namespace native_capture;

constexpr uint32_t row_kind = 85;

inline void light(U rig, U direction, U light_owner, U selector, U site) {
#ifdef NX_SHADOW_TYPED_FEED
    typed::light(direction);
#endif
    const U current = frame();
    if (!sink().range(current) || !rig || !direction || !light_owner || !selector) return;
    Row row{row_kind, 0, current, rig, light_owner, selector, direction, site};
    if (read_metadata(row.words.data(), direction, 3 * sizeof(float)) &&
        read_metadata(row.words.data() + 3, selector + 8, 1))
        sink().add(row);
}

inline void camera(U rig, U caller, U module) {
#ifdef NX_SHADOW_TYPED_FEED
    typed::camera(rig, caller, module);
#endif
    const U current = frame();
    if (!sink().range(current) || !rig ||
        (caller != 0x39ca750 && caller != 0x39cc3a8 && caller != 0x39ce504))
        return;
    // The producer has finished writing both camera banks at this instruction.
    Row basis{row_kind, 1, current, rig, caller, 0x39cd0fc};
    Row final{row_kind, 2, current, rig, caller, 0x39cd0fc};
    if (read_metadata(basis.words.data(), rig + 0x150, 28 * sizeof(float)) &&
        read_metadata(final.words.data(), rig + 0x270, 28 * sizeof(float))) {
        sink().add(basis);
        sink().add(final);
    }
    if (caller == 0x39ce504) {
        const auto drum = read_drum_manager(module);
        if (!drum) return;
        Row row{row_kind, 10, current, rig, caller, drum->manager, drum->services};
        std::memcpy(row.words.data(), drum->parameters.data(), sizeof(drum->parameters));
        sink().add(row);
    }
}

}  // namespace native_shadow
