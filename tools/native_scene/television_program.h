#pragma once

#include <array>
#include <charconv>
#include <cstdint>
#include <optional>
#include <string_view>

namespace native_scene::television_program {

inline constexpr std::string_view prefix = "FtrTVProgram";
inline constexpr std::string_view texture_prefix = "TVProgram_Alb.";
inline constexpr uint32_t width = 128, height = 64, stride = width + 2, max_frames = 16;
inline constexpr uint64_t initial_signature = 14695981039346656037ull;

inline constexpr bool model(std::string_view name) {
    return name == "FtrTV20inch" || name == "FtrTV20inchWall" || name == "FtrTV50inch" ||
           name == "FtrTV50inchWall" || name == "FtrTVRetro" ||
           name == "FtrFruitsTV" || name == "FtrSanrioPppTVWall";
}

inline std::optional<uint32_t> frame_number(std::string_view name) {
    if (!name.starts_with(texture_prefix)) return {};
    name.remove_prefix(texture_prefix.size());
    if (name.empty() || name.size() > 2 || (name.size() == 2 && name.front() == '0')) return {};
    uint32_t frame{};
    const auto end = name.data() + name.size();
    const auto parse = std::from_chars(name.data(), end, frame);
    if (parse.ec != std::errc{} || parse.ptr != end || frame >= max_frames) return {};
    return frame;
}

inline constexpr uint64_t include_frame(uint64_t signature, uint64_t texture_hash) {
    return (signature ^ texture_hash) * 1099511628211ull;
}

inline constexpr std::array<float, 4> frame_uv(uint32_t frame, uint32_t frames) {
    const float extent = float(frames * stride);
    return {float(width) / extent, 1.f, float(frame * stride + 1) / extent, 0.f};
}

}  // namespace native_scene::television_program
