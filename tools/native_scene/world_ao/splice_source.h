#pragma once

#include "ao_source.h"
#include "owned_world_ao.h"
#include "source_roster.h"
#include <algorithm>
#include <bit>
#include <cmath>
#include <string_view>

namespace native_ao {

using native_capture::U;

enum class Mode { off, stock, native, batch, fallback, record, record_fallback };

inline Mode mode() {
    static const Mode value = [] {
        const char* env = std::getenv("NX_NATIVE_WORLD_AO");
        const std::string_view requested = env ? env : "";
        if (requested == "stock") return Mode::stock;
        if (requested == "native") return Mode::native;
        if (requested == "batch") return Mode::batch;
        if (requested == "fallback") return Mode::fallback;
        if (requested == "record") return Mode::record;
        if (requested == "record-fallback") return Mode::record_fallback;
        return Mode::off;
    }();
    return value;
}

inline bool source_window(U frame) {
    return mode() != Mode::off && frame == native_capture::sink().start && native_capture::sink().range(frame);
}

inline bool replay_window(U frame) {
    return frame && source_window(frame - 1);
}

struct WorldInputs {
    std::array<uint32_t, 28> camera{};
    std::array<uint32_t, 8> parameters{};  // Wave, linear Drum offset and weight, angle guard, height datum.

    bool operator==(const WorldInputs&) const = default;
};

struct SourceFrame {
    std::mutex lock;
    SourceRoster roster;
    std::optional<WorldInputs> inputs;
    bool rejected = false;
};

inline SourceFrame& source_frame() {
    static SourceFrame result;
    return result;
}

inline U pointer_at(U address, U offset) {
    U result = 0;
    return address && native_capture::read_metadata(&result, address + offset, sizeof result) ? result : 0;
}

inline bool name_is(U address, std::string_view name) {
    std::array<char, 16> bytes{};
    if (!native_capture::read_metadata(bytes.data(), address, bytes.size())) return false;
    const std::string_view raw(bytes.data(), bytes.size());
    if (raw.starts_with(name) && raw[name.size()] == '\0') return true;
    const auto length = uint32_t(uint8_t(bytes[0])) | (uint32_t(uint8_t(bytes[1])) << 8);
    return length == name.size() && raw.substr(2).starts_with(name) && raw[2 + length] == '\0';
}

inline void remember_placement(U manager, U node, U model, U matrix, U caller) {
    if (caller != 0x146aa8c || !source_window(native_capture::frame()) || !manager || !node || !model || !matrix ||
            !name_is(pointer_at(model, 8), "Base_0")) return;
    const U resource = pointer_at(model, 0x18);
    if (!name_is(pointer_at(pointer_at(pointer_at(resource, 56), 72), 32), "FldUnit")) return;
    Model placement{};
    if (!native_capture::read_metadata(placement.data(), matrix, sizeof placement) ||
            !std::ranges::all_of(placement, [](uint32_t bits) { return std::isfinite(std::bit_cast<float>(bits)); })) return;
    auto& source = source_frame();
    const std::lock_guard guard(source.lock);
    source.roster.remember({manager, node}, placement);
}

inline std::optional<Model> accept_placement(U manager, U node, uint32_t selector) {
    if (selector != 12 || !source_window(native_capture::frame())) return std::nullopt;
    auto& source = source_frame();
    const std::lock_guard guard(source.lock);
    if (const Model* accepted = source.roster.accept({manager, node})) return *accepted;
    return std::nullopt;
}

inline bool valid_projection(const WorldInputs& input) {
    const auto finite = [](uint32_t bits) { return std::isfinite(std::bit_cast<float>(bits)); };
    constexpr double span = double(world_far) - world_near;
    constexpr double z_scale = -2 / span;
    constexpr double z_translate = -(double(world_far) + world_near) / span;
    return std::ranges::all_of(input.camera, finite) && std::ranges::all_of(input.parameters, finite) &&
           std::abs(std::bit_cast<float>(input.camera[22]) - z_scale) <= std::abs(z_scale) * 2e-6 &&
           std::abs(std::bit_cast<float>(input.camera[23]) - z_translate) <= std::abs(z_translate) * 2e-6;
}

inline void remember_world(U owner, U context, U base, U caller) {
    const U now = native_capture::frame();
    if (caller != 0x1571a34 || !source_window(now)) return;
    const auto author = read_author(owner, context, base, now);
    if (!author) return;
    WorldInputs authored;
    if (!native_capture::read_metadata(authored.camera.data(), context + 0x6db0, 48) ||
            !native_capture::read_metadata(authored.camera.data() + 12, context + 0x6e70, 64)) return;
    std::copy_n(author->words.begin(), 6, authored.parameters.begin());
    authored.parameters[6] = author->words[6];
    authored.parameters[7] = std::bit_cast<uint32_t>(world_height);
    if (!valid_projection(authored)) return;
    auto& source = source_frame();
    const std::lock_guard guard(source.lock);
    if (source.inputs && *source.inputs != authored) source.rejected = true;
    source.inputs = authored;
}

struct Publication {
    WorldInputs inputs;
    DrawOrder order;
};

inline std::optional<Publication> world_publication() {
    auto& source = source_frame();
    const std::lock_guard guard(source.lock);
    if (source.rejected || !source.inputs) return std::nullopt;
    auto ordered = source.roster.seal();
    if (!ordered) return std::nullopt;
    return Publication{*source.inputs, DrawOrder(std::move(*ordered))};
}

}  // namespace native_ao
