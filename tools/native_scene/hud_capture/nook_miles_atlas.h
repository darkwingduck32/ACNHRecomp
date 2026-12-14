#pragma once

#include "layout_atlas.h"

#include <array>
#include <cstdint>
#include <string_view>

namespace native_scene::nook_miles_atlas {

using layout_atlas::Artwork;
using layout_atlas::Cell;

inline constexpr uint32_t texture = 0x71000000;
inline constexpr unsigned width = 1024, height = 1024;

inline constexpr Cell paper{1, 1, 128, 128}, card_corner{133, 1, 42, 42}, card_corner_right{179, 1, 42, 42},
                      card_bottom{225, 1, 42, 42}, card_bottom_right{271, 1, 42, 42},
                      stamp_base{315, 1, 112, 112}, blank_stamp{431, 1, 80, 80}, bar{515, 1, 90, 40},
                      quest_pattern{609, 1, 192, 72}, quest_shadow{805, 1, 192, 72}, ground{805, 77, 192, 68},
                      quest_cap{1, 133, 100, 210}, quest_cap_right{105, 133, 100, 210},
                      gauge{209, 133, 126, 126}, reward_icon{339, 133, 96, 96},
                      counter_cap{439, 133, 48, 64}, counter_cap_right{491, 133, 48, 64},
                      miles_icon{543, 133, 128, 128}, bonus{675, 133, 50, 40},
                      scroll{729, 133, 22, 22}, scroll_track{755, 133, 32, 32};

inline constexpr Cell detail_message{1, 709, 190, 140}, detail_nook{195, 709, 100, 100},
                      detail_flag{299, 709, 64, 78}, detail_link{367, 709, 96, 32},
                      detail_ready{467, 709, 64, 128}, detail_arrow{535, 709, 64, 90},
                      detail_arrow_mirror{603, 709, 64, 90}, detail_fish{671, 709, 80, 16},
                      award_panel{755, 709, 120, 160}, award_panel_right{879, 709, 120, 160},
                      award_profile{195, 813, 72, 72}, award_button{271, 813, 71, 70},
                      award_button_right{346, 813, 71, 70}, award_sit{421, 843, 66, 80},
                      award_tail{491, 843, 30, 35}, detail_arrow_bottom{1, 895, 64, 90},
                      detail_arrow_mirror_bottom{69, 895, 64, 90}, detail_ready_right{137, 895, 64, 128};

constexpr Cell award_run(unsigned index) { return {525 + 78 * index, 875, 74, 60}; }

inline constexpr std::array artwork{
    Artwork{"MenuPointResultBg", "TexPaper^r", paper, false, true},
    Artwork{"LResultBtn", "PointCardBaseLU^t", card_corner},
    Artwork{"LResultBtn", "PointCardBaseLU^t", card_corner_right, true},
    Artwork{"LResultBtn", "PointCardBaseLD^t", card_bottom},
    Artwork{"LResultBtn", "PointCardBaseLD^t", card_bottom_right, true},
    Artwork{"LResultBtn", "EnvStamp^s", blank_stamp},
    Artwork{"LResultScrollBar", "WorkBenchScrollBar^s", scroll},
    Artwork{"LResultScrollBar", "WorkBenchScrollBarCorner^s", scroll_track},
    Artwork{"MenuPointTopBar", "PointTopBar^s", bar},
    Artwork{"MenuPointQuestList", "PointBgPattern00^z", quest_pattern},
    Artwork{"MenuPointQuestList", "PointBgPattern01^s", quest_shadow},
    Artwork{"MenuPointQuestList", "CardPatternBell_00^s", ground},
    Artwork{"LPointBtn", "Maru128_00^s", stamp_base},
    Artwork{"LPointBtn", "QuestBtnBase00^s", quest_cap},
    Artwork{"LPointBtn", "QuestBtnBase00^s", quest_cap_right, true},
    Artwork{"LPointBtn", "IconMilePict^s", reward_icon},
    Artwork{"LPointBtn", "PointBonusBase00^s", bonus},
    Artwork{"LPointGauge", "CircleGaugeBase^s", gauge},
    Artwork{"LSonkatsu", "PocketMenuBellBaseCornerL^s", counter_cap},
    Artwork{"LSonkatsu", "PocketMenuBellBaseCornerL^s", counter_cap_right, true},
    Artwork{"LSonkatsu", "IconMileColor^w", miles_icon},
    Artwork{"LResultWinBtn", "PointCardMsgBase^s", detail_message},
    Artwork{"LResultWinBtn", "PointCardNook^w", detail_nook},
    Artwork{"LResultWinBtn", "PointDialogFlag^t", detail_flag},
    Artwork{"LResultWinBtn", "pointCardStampLine^s", detail_link},
    Artwork{"LResultWinBtn", "PointGetBase^w", detail_ready},
    Artwork{"LResultWinBtn", "PointGetBase^w", detail_ready_right, true},
    Artwork{"LResultWinBtn", "CardPatternFish_00^s", detail_fish},
    Artwork{"LArrowBtn", "ListArrow^s", detail_arrow},
    Artwork{"LArrowBtn", "ListArrow^s", detail_arrow_mirror, true},
    Artwork{"LArrowBtn", "ListArrow^s", detail_arrow_bottom},
    Artwork{"LArrowBtn", "ListArrow^s", detail_arrow_mirror_bottom, true},
    Artwork{"MenuPointResultDialog", "CmnDialogWinBaseL^s", award_panel},
    Artwork{"MenuPointResultDialog", "CmnDialogWinBaseL^s", award_panel_right, true},
    Artwork{"MenuPointResultDialog", "DeviceIconProfile^w", award_profile},
    Artwork{"LResultDialogBtn", "PointBtnCorner^s", award_button},
    Artwork{"LResultDialogBtn", "PointBtnCorner^s", award_button_right, true},
    Artwork{"LResultDialogBtn", "PointDialogAnimSit^w", award_sit},
    Artwork{"LResultDialogBtn", "PointDialogAnimTail^w", award_tail},
    Artwork{"LResultDialogBtn", "PointDialogAnim_00^w", award_run(0)},
    Artwork{"LResultDialogBtn", "PointDialogAnim_01^w", award_run(1)},
    Artwork{"LResultDialogBtn", "PointDialogAnim_02^w", award_run(2)},
    Artwork{"LResultDialogBtn", "PointDialogAnim_03^w", award_run(3)},
    Artwork{"LResultDialogBtn", "PointDialogAnim_04^w", award_run(4)},
};

inline constexpr std::array<std::string_view, 56> stamp_names{
    "ResultStampAnimal^s", "ResultStampAnimal_Clr^s", "ResultStampBell^s", "ResultStampBell_Clr^s",
    "ResultStampBug^s", "ResultStampBug_Clr^s", "ResultStampCook^s", "ResultStampCook_Clr^s",
    "ResultStampCreate^s", "ResultStampCreate_Clr^s", "ResultStampDIY^s", "ResultStampDIY_Clr^s",
    "ResultStampDiiveFish^s", "ResultStampDiiveFish_Clr^s", "ResultStampEvent^s", "ResultStampEvent_Clr^s",
    "ResultStampFish^s", "ResultStampFish_Clr^s", "ResultStampHotel^s", "ResultStampHotel_Clr^s",
    "ResultStampMake^s", "ResultStampMake_Clr^s", "ResultStampMyDesign^s", "ResultStampMyDesign_Clr^s",
    "ResultStampNegative^s", "ResultStampNegative_Clr^s", "ResultStampPlant^s", "ResultStampPlant_Clr^s",
    "ResultStampPlant_Clr_Cherry^s", "ResultStampPlant_Clr_Orange^s", "ResultStampPlant_Clr_Palm^s",
    "ResultStampPlant_Clr_Peach^s", "ResultStampPlant_Clr_Pear^s", "ResultStampPlant_Palm^s",
    "ResultStampShrub^s", "ResultStampShrub_Clr^s", "ResultStampSmartPhone^s", "ResultStampSmartPhone_Clr^s",
    "ResultStampSymbol_Clr_Flag^s", "ResultStampSymbol_Clr_Melody^s", "ResultStampSymbol_Flag^s",
    "ResultStampSymbol_Melody^s", "ResultStampTool^s", "ResultStampTool_Ax^s", "ResultStampTool_Clr^s",
    "ResultStampTool_Clr_Ax^s", "ResultStampTool_Clr_Fishing^s", "ResultStampTool_Clr_Net^s",
    "ResultStampTool_Clr_Shot^s", "ResultStampTool_Clr_pot^s", "ResultStampTool_Fishing^s",
    "ResultStampTool_Net^s", "ResultStampTool_Pot^s", "ResultStampTool_Shot^s", "ResultStampVegetable^s",
    "ResultStampVegetable_Clr^s",
};

constexpr Cell stamp(unsigned index) {
    return {1 + index % 13 * 72, 347 + index / 13 * 72, 68, 68};
}

constexpr std::array<float, 4> uv(Cell cell) {
    return {float(cell.x) / width, float(cell.y) / height,
            float(cell.x + cell.width) / width, float(cell.y + cell.height) / height};
}

}
