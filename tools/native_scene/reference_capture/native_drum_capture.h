#pragma once

#include "native_capture.h"

#include <optional>

namespace native_capture {

inline U drum_pointer(U address) {
    U result = 0;
    return read_metadata(&result, address, sizeof result) ? result : 0;
}

struct DrumManager {
    U services, manager;
    std::array<float, 4> parameters;
};

inline std::optional<DrumManager> read_drum_manager(U base) {
    const U services_slot = drum_pointer(base + 0x4ab2200);
    const U services = services_slot ? drum_pointer(services_slot) : 0;
    const U manager = services ? drum_pointer(services + 0x78) : 0;
    std::array<float, 3> fields{};
    if (!manager || !read_metadata(fields.data(), manager + 0x38, sizeof fields))
        return std::nullopt;
    return DrumManager{services, manager, {fields[2], fields[0], fields[1], 9167.32421875f}};
}

inline void observe_drum(const nx::CPU& cpu, U base) {
    const U now = frame();
    if (!sink().range(now) || cpu.x[30] != base + 0x386d430 || cpu.x[2] != 0)
        return;
    const auto values = read_drum_manager(base);
    if (!values)
        return;
    Row authored{51, 1, now, values->manager, cpu.x[0], 0x39052e0, GetCurrentThreadId()};
    std::memcpy(authored.words.data() + 4, values->parameters.data(), sizeof values->parameters);
    authored.words[31] = 0xf0;
    sink().add(authored);
}

}  // namespace native_capture
