#pragma once

#include "native_capture.h"

namespace nx::nvn {
bool native_wave_vertex_copy(uint64_t address, uint64_t bytes, uint32_t* output);
}

namespace native_wave_source {
using native_capture::Row;
using native_capture::U;

inline void vertices(uint32_t phase, U owner, U buffer, U slot, U address, U bytes) {
    if (slot || !owner || !buffer || !address || bytes > UINT32_MAX) return;
    const auto id = native_capture::frame();
    auto& sink = native_capture::sink();
    if (!sink.range(id)) return;
    const U site = phase ? 0x14ca560 : 0x14ca14c;
    Row row{23, phase, id, owner, buffer, address, bytes, site};
    if (!nx::nvn::native_wave_vertex_copy(address, bytes, row.words.data())) return;
    sink.add(row);
}

inline void submit(uint32_t phase, U owner, U buffer, U primitive, U type, U count, U indices) {
    if (!owner || !buffer || primitive != 5 || type > 2 || count != 4 || !indices) return;
    const auto id = native_capture::frame();
    auto& sink = native_capture::sink();
    if (!sink.range(id)) return;
    const U site = phase ? 0x14ca5a8 : 0x14ca194;
    sink.add({24, phase, id, owner, buffer, indices, type, count, site});
}
}
