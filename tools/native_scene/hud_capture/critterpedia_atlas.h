#pragma once

#include "layout_atlas.h"

#include <array>
#include <cstdint>
#include <string_view>

namespace native_scene::critterpedia_atlas {

inline constexpr uint32_t texture = 0x70000000;
inline constexpr unsigned width = 1536, height = 768;

using layout_atlas::Artwork;
using layout_atlas::Cell;

inline constexpr Cell background{1, 1, 768, 480}, paper{773, 1, 64, 64}, top{841, 1, 32, 32},
                      bottom{877, 1, 32, 32}, category_cap{913, 1, 98, 138}, caption{1015, 1, 64, 90},
                      museum{1083, 1, 128, 32}, solid{1083, 37, 1, 1},
                      category_cap_right{1281, 1, 98, 138}, caption_right{1383, 1, 64, 90};
inline constexpr std::array<Cell, 2> strip_frame{{{773, 143, 65, 59}, {842, 143, 65, 59}}};
inline constexpr std::array<Cell, 2> matrix_frame{{{911, 143, 92, 98}, {1007, 143, 92, 98}}};
inline constexpr std::array<Cell, 3> unknown_icon{{{1103, 143, 54, 54}, {1161, 143, 54, 54}, {1219, 143, 54, 54}}};
inline constexpr std::array<Cell, 3> ring{{{773, 245, 120, 120}, {897, 245, 120, 120}, {1021, 245, 120, 120}}};
inline constexpr std::array<Cell, 3> category{{{773, 369, 128, 128}, {905, 369, 128, 128}, {1037, 369, 128, 128}}};
inline constexpr Cell detail_caption{1, 505, 32, 90}, detail_caption_right{37, 505, 32, 90},
                      detail_heading{73, 505, 54, 46}, detail_heading_right{131, 505, 54, 46},
                      time_scale{239, 505, 494, 64}, time_now{737, 505, 16, 32},
                      detail_line{757, 505, 16, 12};

inline constexpr std::array artwork{
    Artwork{"MenuBook", "BookBg^w", background}, Artwork{"MenuBook", "Noise^r", paper},
    Artwork{"MenuBook", "BookBaseWinU^w", top}, Artwork{"MenuBook", "BookBaseWinD^w", bottom},
    Artwork{"MenuBook", "White_00^r", solid},
    Artwork{"MenuBook", "CmnCategoryBase_L^s", category_cap},
    Artwork{"MenuBook", "CmnCategoryBase_L^s", category_cap_right, true},
    Artwork{"LBookBtn", "BookBtnFrame^z", strip_frame[0]}, Artwork{"LBookBtn", "BookBtnFocus^z", strip_frame[1]},
    Artwork{"LBookBtn", "BookBtnInvInsect^z", unknown_icon[0]}, Artwork{"LBookBtn", "BookBtnInvFish^z", unknown_icon[1]},
    Artwork{"LBookBtn", "BookBtnInvDiveFish^z", unknown_icon[2]},
    Artwork{"LBookBtnMatrix", "BookBtnMatrixFrame^z", matrix_frame[0]},
    Artwork{"LBookBtnMatrix", "BookBtnMatrixFocus^z", matrix_frame[1]},
    Artwork{"LBookCatBtnS_00", "IconCatInsect^s", category[0]}, Artwork{"LBookCatBtnS_00", "IconCatFish^s", category[1]},
    Artwork{"LBookCatBtnS_00", "IconCatDiveFish^s", category[2]},
    Artwork{"LBookIllust", "BookCircleInvInsect^s", ring[0]}, Artwork{"LBookIllust", "BookCircleInvFish^s", ring[1]},
    Artwork{"LBookIllust", "BookCircleInvDiveFish^s", ring[2]},
    Artwork{"LBookItemName", "BookCaptionBaseMatrix^t", caption},
    Artwork{"LBookItemName", "BookCaptionBaseMatrix^t", caption_right, true},
    Artwork{"LBookItemName", "IconMuseum^s", museum},
    Artwork{"MenuBookDetail", "BookCaptionBase^t", detail_caption},
    Artwork{"MenuBookDetail", "BookCaptionBase^t", detail_caption_right, true},
    Artwork{"LBookDetail", "BookDetailTitleBaseL^r", detail_heading},
    Artwork{"LBookDetail", "BookDetailTitleBaseR^r", detail_heading_right},
    Artwork{"LBookDetail", "BookTimeLine^s", time_scale},
    Artwork{"LBookDetail", "BookTimeNow^s", time_now},
    Artwork{"LBookDetail", "BookFrameLine00L^s", detail_line},
};

constexpr std::array<float, 4> uv(Cell cell) {
    return {float(cell.x) / width, float(cell.y) / height,
            float(cell.x + cell.width) / width, float(cell.y + cell.height) / height};
}

}
