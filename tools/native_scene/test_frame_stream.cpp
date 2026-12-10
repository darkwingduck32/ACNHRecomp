#include "frame_stream.h"

#include <cstring>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace {
using namespace native_scene;
constexpr std::string_view digest = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";

template<class Test> void require_rejection(Test&& test) {
    try {
        test();
    } catch (const std::exception&) {
        return;
    }
    throw std::runtime_error("invalid typed frame stream was accepted");
}

void check_stream() {
    std::stringstream stream(std::ios::binary | std::ios::in | std::ios::out);
    FrameStreamWriter writer(stream, {1280, 720, 1380, 2}, digest);
    TypedSceneFrame frame{};
    frame.id = 1380;
    frame.width = 1280;
    frame.height = 720;
    frame.camera[12] = 42;
    frame.instances = {{{3}, {1, 1, 1, 1}, {1, 0, 0, 2, 0, 1, 0, 3, 0, 0, 1, 4}}};
    frame.palette_offsets = {0};
    frame.bone_palette = {{{1, 0, 0, 7, 0, 1, 0, 8, 0, 0, 1, 9}}};
    frame.deformation.emplace();
    frame.deformation->drum[3] = 200;
    frame.grass.emplace();
    frame.grass->season = .75;
    frame.grass_edge = NativeSceneLiveGrassEdge{6, {10, 20, 30}, .25f};
    frame.lighting = OutdoorLighting{{1, .8f, .6f, 1}, {.3f, .4f, .5f, 1}, {.1f, .2f, .3f, 1},
                                     {0, -1, 0}, .8f, .5f};
    frame.sprites = {{{5}, {0, 0, 1, 1}, {0, 0, 1, 1}, {1, 1, 1, .5}}};
    frame.foliage_v = {1.2f};
    writer.append(frame);
    require_rejection([&] { writer.append(frame); });
    ++frame.id;
    frame.instances.clear();
    frame.palette_offsets.clear();
    frame.bone_palette.clear();
    frame.sprites.clear();
    frame.foliage_v.clear();
    frame.deformation.reset();
    frame.grass.reset();
    require_rejection([&] { writer.append(frame); });
    frame.grass_edge.reset();
    frame.lighting->direction = {0, 0, 0};
    require_rejection([&] { writer.append(frame); });
    frame.lighting.reset();
    writer.append(frame);
    writer.finish();

    const auto bytes = stream.str();
    FrameStreamReader reader(stream, digest);
    if (reader.info().first != 1380 || reader.info().count != 2) throw std::runtime_error("bad header");
    TypedSceneFrame decoded{};
    decoded.instances.reserve(64);
    const auto capacity = decoded.instances.capacity();
    if (!reader.next(decoded) || decoded.id != 1380 || decoded.camera[12] != 42 || decoded.instances.at(0).mesh != 3 ||
        decoded.palette_offsets.at(0) != 0 || decoded.bone_palette.at(0).model[3] != 7 ||
        decoded.deformation->drum[3] != 200 || decoded.grass->season != .75 || decoded.sprites.at(0).rgba[3] != .5 ||
        decoded.foliage_v.at(0) != 1.2f || !decoded.grass_edge || decoded.grass_edge->texture != 6 ||
        decoded.grass_edge->eye[2] != 30 || decoded.grass_edge->ratio != .25f || !decoded.lighting ||
        decoded.lighting->direct_intensity != .8f || decoded.lighting->ground_color[1] != .2f ||
        decoded.lighting->direction[1] != -1 || decoded.instances.capacity() != capacity)
        throw std::runtime_error("rich frame did not survive its wire round trip");
    if (!reader.next(decoded) || decoded.id != 1381 || !decoded.instances.empty() || decoded.deformation || decoded.grass ||
        decoded.grass_edge || decoded.lighting || !decoded.palette_offsets.empty() ||
        !decoded.bone_palette.empty() || !decoded.foliage_v.empty() ||
        !decoded.sprites.empty() || decoded.instances.capacity() != capacity || reader.next(decoded))
        throw std::runtime_error("second frame or end of stream was incorrect");
    require_rejection([&] {
        std::istringstream wrong(bytes);
        FrameStreamReader mismatch(wrong, std::string(64, '0'));
    });
    require_rejection([&] {
        std::istringstream truncated(bytes.substr(0, bytes.size() - 1));
        FrameStreamReader short_stream(truncated, digest);
        short_stream.next(decoded);
        short_stream.next(decoded);
    });
    require_rejection([&] {
        std::istringstream padded(bytes + '!');
        FrameStreamReader extra(padded, digest);
        extra.next(decoded);
        extra.next(decoded);
    });
}
}

int main() {
    try {
        check_stream();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
