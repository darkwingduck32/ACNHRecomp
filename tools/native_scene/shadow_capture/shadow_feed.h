#pragma once

#include <algorithm>
#include <bit>
#include <bitset>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string_view>

namespace native_shadow::typed {
using namespace native_capture;

constexpr size_t frame_count = 3;
constexpr size_t max_base_nodes = 1500;
constexpr U max_dense_index = 8192;
constexpr uint32_t selector_nine = 0x80;
static_assert(std::endian::native == std::endian::little && sizeof(float) == 4);

struct Caster {
    uint32_t index;
    std::array<float, 12> model;
};

struct Frame {
    U arena{};
    std::vector<Caster> casters;
    std::bitset<max_dense_index> seen;
    uint32_t enrolled{};
    std::array<float, 3> light;
    std::array<float, 28> camera;
    std::array<float, 4> wave, drum;
    bool lit{}, posed{}, sealed{}, invalid{};
};

inline U first_source() {
    const char* value = std::getenv("NX_NATIVE_SHADOW_TYPED_FIRST");
    if (!value || !*value) return 0;
    char* end{};
    const U first = std::strtoull(value, &end, 10);
    return end && !*end && first > 0 && first < UINT64_MAX - frame_count ? first : 0;
}

struct Feed {
    const char* path = std::getenv("NX_NATIVE_SHADOW_TYPED_PATH");
    const U first = first_source();
    std::mutex mutex;
    std::array<Frame, frame_count> frames;

    bool contains(U source) const {
        return path && *path && first && source >= first && source - first < frames.size();
    }

    void write() const {
        const std::filesystem::path output(path);
        auto temp = output;
        temp += ".part";
        std::ofstream file(temp, std::ios::binary);
        file.exceptions(std::ios::failbit | std::ios::badbit);
        const auto put = [&](const auto& value) {
            file.write(reinterpret_cast<const char*>(&value), sizeof value);
        };
        file.write("NST1", 4);
        put(uint32_t(frame_count));
        put(first);
        for (size_t index = 0; index < frames.size(); ++index) {
            const auto& entry = frames[index];
            put(first + index);
            put(uint32_t(entry.casters.size()));
            put(entry.enrolled);
            put(entry.light);
            put(entry.camera);
            put(entry.wave);
            put(entry.drum);
            for (const auto& caster : entry.casters) put(caster.model);
        }
        file.close();
        std::filesystem::rename(temp, output);
    }
};

inline Feed& feed() {
    static Feed source;
    return source;
}

inline U source_frame() {
    const U now = frame();
    return feed().contains(now) ? now : 0;
}

template<size_t N> bool finite(const std::array<float, N>& values) {
    return std::ranges::all_of(values, [](float value) { return std::isfinite(value); });
}

inline void light(U direction) {
    const U source = source_frame();
    if (!source) return;
    std::array<float, 3> value;
    const bool read = read_metadata(value.data(), direction, sizeof value) && finite(value);
    auto& store = feed();
    std::lock_guard lock(store.mutex);
    auto& entry = store.frames[source - store.first];
    if (!read || entry.sealed || (entry.lit && entry.light != value)) {
        entry.invalid = true;
        return;
    }
    entry.light = value;
    entry.lit = true;
}

inline void camera(U rig, U caller, U module) {
    const U source = source_frame();
    if (!source || caller != 0x39ce504) return;
    std::array<float, 28> value;
    const auto drum = read_drum_manager(module);
    const bool read = drum && read_metadata(value.data(), rig + 0x270, sizeof value) && finite(value) &&
                      finite(drum->parameters);
    auto& store = feed();
    std::lock_guard lock(store.mutex);
    auto& entry = store.frames[source - store.first];
    if (!read || entry.sealed || (entry.posed && (entry.camera != value || entry.drum != drum->parameters))) {
        entry.invalid = true;
        return;
    }
    entry.camera = value;
    entry.drum = drum->parameters;
    entry.posed = true;
}

inline void enrolled(U source, U node, U arena, U index, U matrix, U visibility) {
    if (!source) return;
    // At this site the independent draw-list eligibility values are complete.
    // Distinguish a null source predicate from an unreadable non-null argument.
    uint32_t flags{};
    uint8_t secondary{};
    std::array<uint8_t, 2> original{};
    std::array<float, 12> transform;
    const bool read = node && arena && index < max_dense_index && node == arena + index * 0x38 &&
                      read_metadata(&flags, node + 0x18, sizeof flags) &&
                      read_metadata(&secondary, node + 0x2c, sizeof secondary) &&
                      (!visibility || read_metadata(original.data(), visibility, sizeof original)) &&
                      read_metadata(transform.data(), matrix, sizeof transform) && finite(transform);
    auto& store = feed();
    std::lock_guard lock(store.mutex);
    auto& entry = store.frames[source - store.first];
    const bool selected = (flags & selector_nine) != 0;
    if (!read || source != frame() || entry.sealed || (entry.arena && entry.arena != arena) ||
        entry.enrolled >= max_base_nodes || entry.seen.test(size_t(index)) ||
        (visibility && (original[0] > 1 || original[1] > 1 || selected != bool(original[1]))) ||
        (selected && secondary != 1)) {
        entry.invalid = true;
        return;
    }
    entry.arena = arena;
    entry.seen.set(size_t(index));
    ++entry.enrolled;
    if (!selected) return;
    try {
        entry.casters.push_back({uint32_t(index), transform});
    } catch (...) {
        entry.invalid = true;
    }
}

inline void seal(const nx::CPU& cpu, U module, const float* wave, const float* drum) {
    const U source = source_frame();
    if (!source || cpu.x[30] != module + 0x386d430 || cpu.x[2] != 0) return;
    auto& store = feed();
    std::lock_guard lock(store.mutex);
    auto& entry = store.frames[source - store.first];
    if (entry.invalid || entry.sealed || !entry.lit || !entry.posed || !wave || !drum || entry.casters.empty() ||
        !std::equal(entry.drum.begin(), entry.drum.end(), drum) ||
        entry.camera[8] != -entry.light[0] || entry.camera[9] != -entry.light[1] || entry.camera[10] != -entry.light[2]) {
        entry.invalid = true;
        std::fprintf(stderr, "native-shadow typed rejected source %llu\n", static_cast<unsigned long long>(source));
        return;
    }
    std::copy_n(wave, entry.wave.size(), entry.wave.begin());
    if (!finite(entry.wave)) {
        entry.invalid = true;
        return;
    }
    std::ranges::sort(entry.casters, {}, &Caster::index);
    entry.sealed = true;
    std::fprintf(stderr, "native-shadow typed source %llu enrolled %u selected %zu\n",
                 static_cast<unsigned long long>(source), entry.enrolled, entry.casters.size());
    if (!std::ranges::all_of(store.frames, [](const auto& frame) { return frame.sealed && !frame.invalid; })) return;
    try {
        store.write();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "native-shadow typed output failed: %s\n", error.what());
    }
}

}  // namespace native_shadow::typed
