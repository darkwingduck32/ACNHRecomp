#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace native_scene {

struct ShorelineFoamCurve {
    struct Key {
        float frame;
        std::array<float, 4> coefficients;
        bool operator==(const Key&) const = default;
    };

    std::vector<Key> keys;
    float scale;
    float offset;

    bool operator==(const ShorelineFoamCurve&) const = default;

    float sample(float frame) const {
        const auto next = std::ranges::upper_bound(keys, frame, {}, &Key::frame);
        if (next == keys.begin()) return keys.front().coefficients[0] * scale + offset;
        if (next == keys.end()) return keys.back().coefficients[0] * scale + offset;
        const auto& key = *(next - 1);
        const auto& c = key.coefficients;
        const float t = (frame - key.frame) / (next->frame - key.frame);
        return (((c[3] * t + c[2]) * t + c[1]) * t + c[0]) * scale + offset;
    }
};

struct ShorelineFoamClip {
    float frame_count;
    std::array<std::optional<ShorelineFoamCurve>, 3> translate_v;
    std::array<std::optional<ShorelineFoamCurve>, 3> factor;

    float wrapped_frame(float frame) const {
        const float wrapped = std::fmod(frame, frame_count);
        return wrapped < 0 ? wrapped + frame_count : wrapped;
    }
};

template <typename BinaryView>
std::optional<ShorelineFoamClip> decode_shoreline_foam_clip(const BinaryView& file, std::string_view material) {
    if (!file.is(0, "FRES") || file.u16(0xe4) != 1) return {};
    const auto clip = file.u64(0x68);
    if (!file.is(clip, "FMAA") || file.name(file.u64(clip + 0x08)) != "Wave") return {};
    const auto frames = file.u32(clip + 0x58);
    if (frames == 0) throw std::invalid_argument("shoreline Wave clip has no frames");

    const auto tracks = file.u64(clip + 0x28);
    const auto track_count = file.u16(clip + 0x62);
    file.bytes(tracks, uint64_t{track_count} * 0x40);
    for (uint64_t ti = 0; ti < track_count; ++ti) {
        const auto track = tracks + ti * 0x40;
        if (file.name(file.u64(track)) != material) continue;
        ShorelineFoamClip result{};
        result.frame_count = static_cast<float>(frames);
        const auto parameters = file.u64(track + 0x08);
        const auto curves = file.u64(track + 0x18);
        const auto parameter_count = file.u16(track + 0x38);
        const auto curve_count = file.u16(track + 0x32);
        file.bytes(parameters, uint64_t{parameter_count} * 0x18);
        file.bytes(curves, uint64_t{curve_count} * 0x30);
        for (uint64_t pi = 0; pi < parameter_count; ++pi) {
            const auto parameter = parameters + pi * 0x18;
            const auto name = file.name(file.u64(parameter));
            const bool texture_srt = name.starts_with("tex_srt");
            const bool pulse = name.starts_with("const_float");
            if ((!texture_srt && !pulse) || name.size() != (texture_srt ? 8 : 12) ||
                name.back() < '0' || name.back() > '2')
                continue;
            auto& output = (texture_srt ? result.translate_v : result.factor)[name.back() - '0'];
            const auto curve_index = file.u16(parameter + 0x08);
            const auto parameter_curve_count = file.u16(parameter + 0x0a);
            if (parameter_curve_count && uint32_t{curve_index} + parameter_curve_count > curve_count)
                throw std::invalid_argument("shoreline Wave parameter references an invalid curve");
            for (uint64_t ci = 0; ci < parameter_curve_count; ++ci) {
                const auto curve = curves + (curve_index + ci) * 0x30;
                if (file.u32(curve + 0x14) != (texture_srt ? 0x14u : 0u)) continue;
                const auto flags = file.u16(curve + 0x10);
                const auto keys = file.u16(curve + 0x12);
                // Wave uses signed 10.5 frames and float or signed 16-bit polynomial coefficients.
                if (output || keys == 0 ||
                    (flags != 0x01 && flags != 0x05 && flags != 0x11 && flags != 0x15))
                    throw std::invalid_argument("unsupported shoreline Wave curve encoding");
                const auto key_frames = file.u64(curve);
                const auto key_coefficients = file.u64(curve + 0x08);
                const uint64_t coefficients = (flags & 0x10) ? 2 : 4;
                const uint64_t coefficient_bytes = (flags & 0x04) ? 2 : 4;
                file.bytes(key_frames, uint64_t{keys} * 2);
                file.bytes(key_coefficients, keys * coefficients * coefficient_bytes);
                auto& decoded = output.emplace();
                decoded.scale = file.f32(curve + 0x20);
                decoded.offset = file.f32(curve + 0x24);
                if (!std::isfinite(decoded.scale) || !std::isfinite(decoded.offset))
                    throw std::invalid_argument("invalid shoreline Wave curve scale");
                decoded.keys.reserve(keys);
                for (uint64_t ki = 0; ki < keys; ++ki) {
                    ShorelineFoamCurve::Key key{};
                    key.frame = std::bit_cast<int16_t>(file.u16(key_frames + ki * 2)) / 32.0f;
                    if (!decoded.keys.empty() && key.frame <= decoded.keys.back().frame)
                        throw std::invalid_argument("unordered shoreline Wave key frames");
                    for (uint64_t j = 0; j < coefficients; ++j) {
                        const auto at = key_coefficients + (ki * coefficients + j) * coefficient_bytes;
                        key.coefficients[j] = coefficient_bytes == 2 ?
                            static_cast<float>(std::bit_cast<int16_t>(file.u16(at))) : file.f32(at);
                        if (!std::isfinite(key.coefficients[j]))
                            throw std::invalid_argument("invalid shoreline Wave key coefficient");
                    }
                    decoded.keys.push_back(key);
                }
            }
        }
        return result;
    }
    return {};
}

}  // namespace native_scene
