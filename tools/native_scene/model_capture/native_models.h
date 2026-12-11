#ifndef NX_NATIVE_MODELS_H
#define NX_NATIVE_MODELS_H

#include <algorithm>
#include <optional>
#include <string_view>

namespace native_models {
using native_capture::U;

struct EvaluatedModel {
    U resource, skeleton, root;
    uint16_t length, bone_count;
    std::array<char, 64> label{};

    std::string_view name() const { return {label.data(), length}; }
};

inline std::optional<EvaluatedModel> read(U wrapper) {
    const U resource = nx::ld<U>(wrapper + 0xd8);
    if (!resource || nx::ld<uint32_t>(resource) != 0x4c444d46u) return {};  // FMDL.
    const U name = nx::ld<U>(resource + 8);
    if (!name) return {};
    const auto length = nx::ld<uint16_t>(name);
    if (!length || length >= 64) return {};
    const U skeleton = nx::ld<U>(wrapper + 0x110);
    if (!skeleton) return {};
    const U root = nx::ld<U>(skeleton + 0x20);
    const auto bone_count = nx::ld<uint16_t>(skeleton + 0x50);
    if (!root || !bone_count) return {};
    EvaluatedModel result{resource, skeleton, root, length, bone_count};
    native_capture::copy(result.label.data(), name + 2, length);
    return result;
}

struct Visibility {
    std::array<uint32_t, 8> shapes{};

    bool visible(uint16_t shape) const {
        return shapes[shape / 32] & (1u << (shape % 32));
    }
};

inline std::optional<Visibility> read_visibility(U wrapper, U resource, uint16_t expected_shapes) {
    const auto read = [](auto& value, U address) { return native_capture::read_metadata(&value, address, sizeof(value)); };
    Visibility result;
    std::array<U, 256> admitted{};
    if (!expected_shapes || expected_shapes > admitted.size()) return {};
    // The bone and material callbacks rebuild the admitted shape list used by the original bounds loop.
    U current_resource = 0, list = 0;
    uint16_t total = 0, count = 0;
    if (!read(current_resource, wrapper + 0xd8) || current_resource != resource ||
        !read(total, wrapper + 0x108) || total != expected_shapes ||
        !read(count, wrapper + 0xb6) || count > total || !read(list, wrapper + 8) || !list ||
        (count && !native_capture::read_metadata(admitted.data(), list, count * sizeof(U)))) return {};
    for (uint16_t i = 0; i < count; ++i) {
        uint16_t shape = 0;
        if (!admitted[i] || !read(shape, admitted[i] + 0x14) || shape >= total || result.visible(shape)) return {};
        result.shapes[shape / 32] |= 1u << (shape % 32);
    }
    return result;
}

inline void observe(U wrapper) {
    const U frame = native_capture::frame();
    auto& sink = native_capture::sink();
    if (!sink.range(frame)) {
        sink.end(frame);
        return;
    }
    const auto model = read(wrapper);
    if (!model) return;
    if (!std::ranges::all_of(model->name(), [](char ch) {
            return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') ||
                   (ch >= '0' && ch <= '9') || ch == '_';
        })) return;
    native_capture::Row row{91, 0, frame, wrapper, model->resource, model->skeleton, 0x38d6dac, model->bone_count, 0};
    native_capture::copy(row.words.data(), model->root, 64);
    std::memcpy(row.words.data() + 16, model->label.data(), model->label.size());
    sink.add(row);
}
}
#endif
