#pragma once
#include "native_capture.h"

namespace native_house_capture {

using native_capture::U;
using native_capture::Row;

inline void live_root(U component, U actor, U body, U requested, U setter, U base) {
    const U frame = native_capture::frame();
    auto& sink = native_capture::sink();
    if (!sink.range(frame) || !actor || !body || !requested) return;
    if (nx::ld<U>(actor) != base + 0x49a0bb8 || nx::ld<U>(actor + 0x68) != body) return;

    Row row{40, 0, frame, component, actor, body, 0x2967d38, setter - base};
    native_capture::copy(row.words.data(), requested, 12);
    native_capture::copy(row.words.data() + 3, body + 0x278, 12);
    native_capture::copy(row.words.data() + 6, actor + 0x160, 12);
    native_capture::copy(row.words.data() + 9, body + 0x2a0, 12);
    native_capture::copy(row.words.data() + 12, body + 0x2bc, 12);
    native_capture::copy(row.words.data() + 15, actor + 0x280, 12);
    sink.add(row);
}

inline void live_matrix(U body, U result, U base) {
    const U frame = native_capture::frame();
    auto& sink = native_capture::sink();
    if (!sink.range(frame)) return;
    const U actor = nx::ld<U>(body + 0x48);
    if (!actor) return;
    const U actor_type = nx::ld<U>(actor) - base;
    if ((actor_type != 0x49a0bb8 && actor_type != 0x499e4d0) || nx::ld<U>(actor + 0x68) != body) return;

    Row row{actor_type == 0x49a0bb8 ? 41u : 42u, 0, frame, actor, body, 0x602478};
    native_capture::copy(row.words.data(), result, 48);
    if (row.type == 41) row.words[12] = nx::ld<uint32_t>(actor + 0x2c4);
    if (row.type == 42) {
        row.words[12] = nx::ld<uint32_t>(actor + 0x230);
        row.words[13] = nx::ld<uint32_t>(actor + 0x234);
        row.words[14] = nx::ld<uint16_t>(actor + 0x284);
        row.words[15] = nx::ld<uint8_t>(actor + 0x286);
    }
    sink.add(row);
}


inline thread_local U door_actor = 0;

struct DoorMatrixScope {
    U previous;
    DoorMatrixScope(U component, U body, U base) : previous(door_actor) {
        door_actor = 0;
        if (!native_capture::sink().range(native_capture::frame())) return;
        const U actor = nx::ld<U>(component + 0x48);
        if (!actor || nx::ld<U>(actor) != base + 0x499e4d0) return;
        if (nx::ld<U>(actor + 0x60) == component && nx::ld<U>(actor + 0x68) == body)
            door_actor = actor;
    }
    ~DoorMatrixScope() { door_actor = previous; }
};

inline void door_bones(U model) {
    if (!door_actor) return;
    const U frame = native_capture::frame();
    auto& sink = native_capture::sink();
    if (!sink.range(frame)) return;
    const U skeleton = nx::ld<U>(model + 0x110);
    const uint16_t count = skeleton ? nx::ld<uint16_t>(skeleton + 0x50) : 0;
    if (count != 2 && count != 3) return;
    const U matrices = nx::ld<U>(skeleton + 0x20);
    if (!matrices) return;
    for (uint32_t bone = 0; bone < count; ++bone) {
        Row row{43, bone, frame, door_actor, model, skeleton, 0x38d6dac, static_cast<U>(count)};
        native_capture::copy(row.words.data(), matrices + bone * 64, 64);
        sink.add(row);
    }
}

}
