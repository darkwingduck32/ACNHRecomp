#pragma once

#include "splice_source.h"

namespace native_ao {

inline bool recording_mode() { return mode() == Mode::record || mode() == Mode::record_fallback; }

struct RecordedPair {
    U buffer = 0, child = 0, handle_address = 0, uniform = 0;
    U call_thunk = 0, uniform_thunk = 0, model_data = 0, entries = 0;
    uint8_t entry_flags = 0;
};

bool record_pair(U frame, Node node, const RecordedPair& pair, const Model& owned_model);

inline bool recording_pin() {
    static const bool valid = [] {
        const auto fingerprint = [](U address, unsigned size) {
            U result = 14695981039346656037ull;
            for (unsigned i = 0; i < size; ++i) result = (result ^ nx::ld<uint8_t>(address + i)) * 1099511628211ull;
            return result;
        };
        return fingerprint(nx::kModuleBase + 0x146b324, 0xe4) == 0xfdd924cdabc8fc34ull &&
               fingerprint(nx::kModuleBase + 0x380e16c, 0x24) == 0x3653451e06148427ull;
    }();
    return valid;
}

struct RecordingConsumer {
    explicit RecordingConsumer(U incoming) : caller(incoming) {}

    void accept(U manager, U address, uint32_t selector) {
        node = {manager, address};
        frame = native_capture::frame();
        model = accept_placement(manager, address, selector);
    }

    bool record(const nx::CPU& cpu, U target, U draw_object, U shader, RecordedPair& pair) {
        if (!recording_mode() || !model || frame != native_capture::frame() || !source_window(frame) ||
                (caller != 0x1461b08 && caller != 0x1461b20 && caller != 0x1461b38) || !recording_pin()) return false;
        const U base = nx::kModuleBase;
        if (target != base + 0x380e16c || cpu.x[2] || cpu.x[3] != 1 || !cpu.x[4] || cpu.x[5] != 192)
            return false;
        static const U expected_uniform = nx::hle_address("nvnCommandBufferBindUniformBuffer");
        static const U expected_call = nx::hle_address("nvnCommandBufferCallCommands");
        const U uniform_thunk = pointer_at(pointer_at(base, 0x4acf2e8), 0);
        const U call_thunk = pointer_at(base, 0x4b62828);
        if (!uniform_thunk || uniform_thunk != expected_uniform || !call_thunk || call_thunk != expected_call)
            return false;

        const auto read = [](U object, U offset, auto& value) {
            return object && native_capture::read_metadata(&value, object + offset, sizeof value);
        };
        const U shape = pointer_at(draw_object, 0);
        const U model_data = pointer_at(pointer_at(draw_object, 8), 0x20);
        const U entries = pointer_at(model_data, 0xe10);
        const U buffer = pointer_at(pointer_at(shape, 0x18), 0xb8);
        if (!entries || !buffer || buffer != cpu.x[1]) return false;
        uint32_t banks = 0;
        int32_t index = -1;
        uint16_t shape_flags = 0;
        if (!read(shader, 0xa0, banks) || banks != 0xffffff01u || !read(draw_object, 0x18, index) ||
                index < 0 || !read(shape, 0x36, shape_flags) || !(shape_flags & 0x20)) return false;
        const U entry = entries + U(index) * 0x260;
        const U handle = entry + 0x250;
        uint8_t entry_flags = 0;
        const U child = pointer_at(handle, 0);
        if (!child || !read(entry, 0x258, entry_flags) || !(entry_flags & 1)) return false;
        pair = {buffer, child, handle, cpu.x[4], call_thunk, uniform_thunk, model_data, entries, entry_flags};
        if (!record_pair(frame, node, pair, *model)) return false;
        model.reset();
        return true;
    }

private:
    U caller, frame = 0;
    Node node{};
    std::optional<Model> model;
};

}  // namespace native_ao
