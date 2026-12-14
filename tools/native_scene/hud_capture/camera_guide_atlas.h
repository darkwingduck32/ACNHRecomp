#pragma once

#include "layout_atlas.h"

#include <array>
#include <cstdint>

namespace native_scene::camera_guide_atlas {

using layout_atlas::Artwork;
using layout_atlas::Cell;
inline constexpr uint32_t texture = 0x76000000;
inline constexpr unsigned width = 1024, height = 512;
inline constexpr auto archive = "CameraGuide";
inline constexpr std::array buttons{
    u'\ue0e0', u'\ue0e1', u'\ue0e2', u'\ue0e3', u'\ue0e4', u'\ue0e5', u'\ue0e6', u'\ue0e7',
    u'\ue0e8', u'\ue0e9', u'\ue0ea', u'\ue0eb', u'\ue0ec', u'\ue0ed', u'\ue0ee', u'\ue0ef', u'\ue105',
};
constexpr Cell button(unsigned index) { return {1 + index * 52, 450, 48, 48}; }

inline constexpr Cell filter{1, 1, 80, 80}, frame{85, 1, 80, 80}, signs{169, 1, 80, 80}, eye{253, 1, 80, 80},
    move{337, 1, 100, 100}, zoom_in{441, 1, 80, 80}, zoom_out{525, 1, 80, 80}, key{609, 1, 64, 64},
    gauge{677, 1, 36, 180}, label_left{717, 1, 26, 72}, label_right{747, 1, 26, 72},
    finder_center{1, 105, 64, 64}, finder_circle{69, 105, 210, 210},
    look{283, 105, 128, 128}, no_player{415, 105, 100, 100}, rotate{519, 105, 96, 96},
    side_rotate{283, 237, 96, 96}, all_signs{383, 237, 100, 100}, step{487, 237, 32, 32},
    height_cursor{523, 237, 96, 96}, stick_move{623, 237, 96, 96}, white{725, 237, 8, 8}, black{739, 237, 8, 8};
inline constexpr std::array<Cell, 4> corners{{{1, 350, 64, 64}, {69, 350, 64, 64},
                                             {137, 350, 64, 64}, {205, 350, 64, 64}}};

inline constexpr std::array pictures{
    Artwork{archive, "CameraGuideIconFilter^s", filter}, Artwork{archive, "CameraGuideIconFrame^s", frame},
    Artwork{archive, "CameraGuideIconSigns^z", signs}, Artwork{archive, "CameraGuideIconEye^z", eye},
    Artwork{archive, "CameraGuideIconTrans^z", move}, Artwork{archive, "IconZoomIn^z", zoom_in},
    Artwork{archive, "IconZoomOut^z", zoom_out}, Artwork{archive, "Maru64_00^s", key},
    Artwork{archive, "CameraZoomBase^t", gauge}, Artwork{archive, "CameraGuideFrameB^s", finder_center},
    Artwork{archive, "CameraGuideFrameC^s", finder_circle},
    Artwork{archive, "CameraGuideIconEyeAdditionalElement^z", look},
    Artwork{archive, "CameraGuideIconNoPlayer^z", no_player}, Artwork{archive, "CameraGuideIconRotate^z", rotate},
    Artwork{archive, "CameraGuideIconSideRotation^t", side_rotate},
    Artwork{archive, "CameraGuideIconAllSigns^z", all_signs}, Artwork{archive, "CameraGuideIconNoPlayerStep^z", step},
    Artwork{archive, "CameraGuideIconCameraCursor^z", height_cursor}, Artwork{archive, "CameraGuideIconMove^z", stick_move},
    Artwork{archive, "White_00^r", white}, Artwork{archive, "Black_00^r", black},
};

inline constexpr std::array window_art{
    Artwork{archive, "CameraGuideBase^s", label_left}, Artwork{archive, "CameraGuideBase^s", label_right, true},
    Artwork{archive, "CameraGuideFrameA^s", corners[0]}, Artwork{archive, "CameraGuideFrameA^s", corners[1], true},
    Artwork{archive, "CameraGuideFrameA^s", corners[2]}, Artwork{archive, "CameraGuideFrameA^s", corners[3], true},
};

constexpr std::array<float, 4> uv(Cell cell) {
    return {float(cell.x) / width, float(cell.y) / height,
            float(cell.x + cell.width) / width, float(cell.y + cell.height) / height};
}

}  // namespace native_scene::camera_guide_atlas
