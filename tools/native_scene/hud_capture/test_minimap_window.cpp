#include "../minimap_infrastructure.h"

#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {
using namespace native_scene::minimap;

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void check_window(uint32_t key, float width, float capture_x) {
    const auto rectangle = window_rectangle(key, {746, -353}, {936, -358}, {width, 320}, {capture_x, -353});
    require(rectangle == std::array{.5f + (936.f - width) / 1920, .5f + 198.f / 1080,
                                     .5f + 936.f / 1920, .5f + 518.f / 1080},
            "the minimap window did not use the solved right anchor and width");
    require(!window_rectangle(key, {746, -353}, {936, -358}, {width, 320}, {capture_x + 1, -353}),
            "a minimap window with incorrect map-to-frame alignment was accepted");

    const auto [u0, v0, u1, v1] = window_uv(key);
    require(std::lround(u0 * 407) == 1 && std::lround(u1 * 407) == width + 1 &&
            std::lround(v0 * 966) == 322 * key + 1 && std::lround(v1 * 966) == 322 * key + 321,
            "the minimap window selected the wrong atlas bounds");
}
}

int main() try {
    check_window(0, 380, 746);
    check_window(1, 405, 721);
    check_window(2, 405, 746);
    require(!window_rectangle(1, {746, -353}, {936, -358}, {380, 320}, {746, -353}),
            "a hotel selection accepted stale standard geometry");
    require(!window_rectangle(UINT32_MAX, {746, -353}, {936, -358}, {380, 320}, {746, -353}),
            "an unobserved map selection was accepted");
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
