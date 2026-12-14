#pragma once
#include "native_capture.h"

namespace native_water_capture {

using native_capture::U;
using native_capture::Row;

inline void published(U owner, U slot, U matrix, U components) {
    const U frame = native_capture::frame();
    auto& sink = native_capture::sink();
    if (!sink.range(frame)) return;
    Row row{20, 0, frame, owner, slot, 0x14b1820, components};
    native_capture::copy(row.words.data(), matrix, 48);
    sink.add(row);
}

inline void accepted(U owner, U slot, U records, U mesh, U site,
                     U expected_class, U mode, U index_type, U count) {
    const U frame = native_capture::frame();
    auto& sink = native_capture::sink();
    if (!sink.range(frame)) return;
    Row row{21, uint32_t(expected_class), frame, owner, slot, site, mesh, mode, index_type};
    native_capture::copy(row.words.data(), records + slot * 0x28, 0x28);
    row.words[10] = uint32_t(count);
    sink.add(row);
}

}
