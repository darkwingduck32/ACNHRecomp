#pragma once

#include <array>
#include <cmath>
#include <cstdint>
#include <optional>

namespace native_sky_source {

struct OutdoorSkyEnvironment {
    std::array<float, 4> light;        // Environment block row 5.
    std::array<float, 3> direction;    // Environment block row 23.
    std::array<float, 3> transition;   // Common block row 20 xyz.
    std::array<float, 4> lobes;        // Common block row 21.
    float mie_lobe;                   // Common block row 22 x.
    std::array<float, 4> visibility;   // Common block row 23.
    std::array<float, 4> horizon;      // Common block row 24.
};

template<class Reader>
inline std::optional<float> read_night_selector(uint64_t scene, const Reader& read) {
    // The Common shader block stores the evaluated day/night blend in row 80.w.
    float selector{};
    if (!scene || !read(&selector, scene + 0x704, sizeof(selector)) || !(selector >= 0.f && selector <= 1.f))
        return std::nullopt;
    return selector;
}

template<class Reader>
inline std::optional<OutdoorSkyEnvironment> read_park_sky_environment(uint64_t base, uint64_t scene,
                                                                     const Reader& read) {
    const auto pointer = [&](uint64_t address) {
        uint64_t result{};
        return address && read(&result, address, sizeof(result)) ? result : uint64_t{0};
    };
    if (!base || !scene) return std::nullopt;
    const uint64_t services = pointer(pointer(base + 0x4ab2200));
    const uint64_t env = services ? pointer(services + 0x58) : 0;
    const uint64_t bank = env ? pointer(env + 0xe88) : 0;
    if (!bank) return std::nullopt;

    // main+0x152e878..0x152eeb8 reads these values before packing the shared
    // graphics blocks. The day and night readbacks match this source exactly.
    std::array<float, 20> source{};
    OutdoorSkyEnvironment result{};
    if (!read(source.data(), scene + 0x38c, sizeof(source)) ||
        !read(result.direction.data(), bank + 0x2674, sizeof(result.direction)))
        return std::nullopt;
    const auto finite = [](const auto& values) {
        for (float value : values)
            if (!std::isfinite(value)) return false;
        return true;
    };
    if (!finite(source) || !finite(result.direction)) return std::nullopt;
    result.light = {source[1], source[2], source[3], source[0]};
    result.transition = {source[4], source[5], source[6]};
    result.lobes = {source[7], source[8], source[9], source[10]};
    result.mie_lobe = source[11];
    result.visibility = {source[12], source[13], source[14], source[15]};
    result.horizon = {source[16], source[17], source[18], source[19]};
    return result;
}

} // namespace native_sky_source
