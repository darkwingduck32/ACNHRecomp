#pragma once

#include "native_capture.h"
#include <optional>

namespace native_ao {

inline std::optional<native_capture::Row> read_author(native_capture::U owner, native_capture::U context,
                                                     native_capture::U base, native_capture::U now) {
    using namespace native_capture;
    if (!owner || !context || !base) return std::nullopt;
    const auto pointer = [&](U address) {
        U result = 0;
        return read_metadata(&result, address, sizeof result) ? result : U{0};
    };
    const auto slot = pointer(base + 0x4ab2200);
    const auto services = slot ? pointer(slot) : 0;
    const auto scene_map = services ? pointer(services + 0x50) : 0;
    const auto scene = scene_map ? pointer(scene_map + 0x88) : 0;
    const auto drum = services ? pointer(services + 0x78) : 0;
    if (!scene || !drum) return std::nullopt;
    Row row{83, 0, now, owner, context, scene, drum, 0x1571a70};
    if (read_metadata(row.words.data(), scene + 0x504, 16) &&
        read_metadata(row.words.data() + 4, drum + 0x38, 12) &&
        read_metadata(row.words.data() + 7, owner + 0x734, 12))
        return row;
    return std::nullopt;
}

inline void observe_author(native_capture::U owner, native_capture::U context, native_capture::U base) {
    using namespace native_capture;
    const auto now = frame();
    if (sink().range(now))
        if (const auto row = read_author(owner, context, base, now)) sink().add(*row);
}

}  // namespace native_ao
