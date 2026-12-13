#pragma once

#include "../scene_tone.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <optional>

namespace native_scene_tone_source {

// ACNH 3.0.3 primary environment bank, sampled while publishing an outdoor view.
template<class Reader>
std::optional<native_scene::SceneTone> read(uint64_t base, uint32_t width, uint32_t height, const Reader& read_guest) {
    if (!base || !width || !height) return std::nullopt;
    const auto pointer = [&](uint64_t object, uint64_t offset) {
        uint64_t address{};
        return object && read_guest(&address, object + offset, sizeof address) ? address : 0;
    };
    const auto services = pointer(pointer(base, 0x4ab2200), 0);
    const auto environment = pointer(services, 0x58);
    const auto bank = pointer(environment, 0xe88);
    const auto correction = pointer(bank, 0x2ea8);
    const auto owner = pointer(bank, 0x2ed0);
    if (!correction || !owner || pointer(bank, 0x2ed8) != base + 0x15672f0 ||
        pointer(owner, 0) != base + 0x48ba330 || pointer(correction, 0) != base + 0x4a67418)
        return std::nullopt;

    // The authored AAMP enable flag and the active volume must both be empty.
    uint32_t enable_key{};
    uint8_t enabled{};
    std::array<uint16_t, 4> lut_extent{};
    if (!read_guest(&enable_key, correction + 0x208, sizeof enable_key) || enable_key != 0xf3a0c832 ||
        !read_guest(&enabled, correction + 0x218, sizeof enabled) || enabled ||
        !read_guest(lut_extent.data(), correction + 0xe0, sizeof lut_extent) ||
        lut_extent != std::array<uint16_t, 4>{})
        return std::nullopt;

    // The owner caches the LUT transform and keeps the two evaluated vec4s in CPU memory.
    std::array<float, 2> lut_coordinates{};
    uint32_t size{};
    std::array<float, 8> controls{};
    const auto block = pointer(owner, 0x2a0);
    if (!block || !read_guest(&size, owner + 0x2c0, sizeof size) || size != sizeof controls ||
        !read_guest(lut_coordinates.data(), owner + 0x308, sizeof lut_coordinates) ||
        lut_coordinates != std::array<float, 2>{} ||
        !read_guest(controls.data(), block, sizeof controls) ||
        controls[0] != static_cast<float>(width) || controls[1] != static_cast<float>(height) ||
        controls[4] != 0.f || controls[5] != 0.f)
        return std::nullopt;

    // APP_DrawToneMapping serializes mExpose directly and exponentiates mSaturateBias.
    // Read those source fields independently of the prepared upload buffer.
    const auto resolved = pointer(pointer(owner, 0x280), 8);
    if (!resolved || pointer(resolved, 0x1f0) != base + 0x47fec70 ||
        pointer(resolved, 0x1f8) != base + 0x3fe46c6 ||
        pointer(resolved, 0x220) != base + 0x47fec70 || pointer(resolved, 0x228) != base + 0x3f71fdd)
        return std::nullopt;

    float log_exposure{}, saturation_bias{};
    if (!read_guest(&log_exposure, resolved + 0x214, sizeof log_exposure) ||
        !read_guest(&saturation_bias, resolved + 0x244, sizeof saturation_bias) ||
        !std::isfinite(saturation_bias))
        return std::nullopt;
    const native_scene::SceneTone tone{log_exposure, std::exp(saturation_bias)};
    return native_scene::valid_scene_tone(tone) ? std::optional{tone} : std::nullopt;
}

} // namespace native_scene_tone_source
