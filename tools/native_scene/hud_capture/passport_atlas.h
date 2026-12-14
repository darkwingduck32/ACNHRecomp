#pragma once

#include "layout_atlas.h"

#include <array>
#include <cstdint>
#include <string_view>

namespace native_scene::passport_atlas {

using layout_atlas::Artwork;
using layout_atlas::Cell;

inline constexpr uint32_t texture = 0x72000000;
inline constexpr unsigned width = 512, height = 512;
inline constexpr Cell card_tl{1, 1, 64, 64}, card_tr{69, 1, 64, 64},
                      card_bl{137, 1, 64, 64}, card_br{205, 1, 64, 64},
                      grain{273, 1, 64, 64}, palm{341, 1, 160, 154},
                      portrait_tl{1, 69, 64, 64}, portrait_tr{69, 69, 64, 64},
                      portrait_bl{1, 137, 64, 64}, portrait_br{69, 137, 64, 64}, island{137, 69, 44, 48},
                      stamp{185, 69, 48, 48}, chevrons{237, 69, 40, 32},
                      comment{281, 69, 54, 88}, rule{137, 121, 56, 12},
                      popup_tl{1, 216, 80, 80}, popup_tr{85, 216, 80, 80},
                      popup_bl{169, 216, 80, 80}, popup_br{253, 216, 80, 80}, highlight{337, 216, 26, 38},
                      editor_dots{369, 216, 64, 64}, editor_stripe{437, 216, 72, 32},
                      editor_up{365, 284, 64, 28}, editor_down{437, 282, 64, 28},
                      editor_scroll{1, 420, 32, 32}, editor_divider{37, 420, 32, 78};
inline constexpr std::array card_corners{card_tl, card_tr, card_bl, card_br};
inline constexpr std::array portrait_corners{portrait_tl, portrait_tr, portrait_bl, portrait_br};
inline constexpr std::array popup_corners{popup_tl, popup_tr, popup_bl, popup_br};

inline constexpr std::array<std::string_view, 5> fruits{
    "ProfileFruitIconApple^s", "ProfileFruitIconOrange^s", "ProfileFruitIconPeach^s",
    "ProfileFruitIconPear^s", "ProfileFruitIconcherry^s"};
inline constexpr std::array<std::string_view, 12> zodiac{
    "BirthdayIconAquarius^s", "BirthdayIconAries^s", "BirthdayIconCancer^s", "BirthdayIconCapricorn^s",
    "BirthdayIconGemini^s", "BirthdayIconLeo^s", "BirthdayIconLibra^s", "BirthdayIconPisces^s",
    "BirthdayIconSagittarius^s", "BirthdayIconScorpio^s", "BirthdayIconTaurus^s", "BirthdayIconVirgo^s"};

inline constexpr Cell fruit(unsigned index) { return {185 + index * 50, 164, 46, 46}; }
inline constexpr Cell birthday(unsigned index) { return {1 + (index % 10) * 50, 316 + (index / 10) * 50, 46, 46}; }

inline constexpr std::array artwork{
    Artwork{"LProfileBtn", "ProfileCardBase00^s", card_tl},
    Artwork{"LProfileBtn", "ProfileCardBase00^s", card_tr, true},
    Artwork{"LProfileBtn", "ProfileCardBase00^s", card_bl},
    Artwork{"LProfileBtn", "ProfileCardBase00^s", card_br, true},
    Artwork{"MenuProfileBg", "Noise^s", grain, false, true},
    Artwork{"LProfileBtn", "ProfilePattern04^z", palm},
    Artwork{"LProfileBtn", "ProfilePhotoBtnBase^s", portrait_tl},
    Artwork{"LProfileBtn", "ProfilePhotoBtnBase^s", portrait_tr, true},
    Artwork{"LProfileBtn", "ProfilePhotoBtnBase^s", portrait_bl},
    Artwork{"LProfileBtn", "ProfilePhotoBtnBase^s", portrait_br, true},
    Artwork{"LProfileBtn", "ProfileIconIsland^s", island},
    Artwork{"LProfileBtn", "ProfileStampIcon^s", stamp},
    Artwork{"LProfileBtn", "ProfilePattern07^s", chevrons},
    Artwork{"LProfileBtn", "ProfileCommentBase^s", comment},
    Artwork{"LProfileBtn", "ProfileLine^s", rule},
    Artwork{"CmnSubWin", "SelWinBase3S^s", popup_tl},
    Artwork{"CmnSubWin", "SelWinBase3S^s", popup_tr, true},
    Artwork{"CmnSubWin", "SelWinBase3S^s", popup_bl},
    Artwork{"CmnSubWin", "SelWinBase3S^s", popup_br, true},
    Artwork{"LSelWinFukidashiBtn", "MsgWinBtnBaseS^s", highlight},
    Artwork{"LCmnBg", "CmnBgDot^s", editor_dots},
    Artwork{"LCmnDialogBtn", "Stripe32^r", editor_stripe, false, true},
    Artwork{"LProfileArrowBtn", "BtnListCenterFrameArrow^s", editor_up},
    Artwork{"LProfileArrowBtn", "BtnListCenterFrameArrow^s", editor_down},
    Artwork{"LProfileScrollBar", "WorkBenchScrollBarCorner^s", editor_scroll},
    Artwork{"LProfilePlayerTitlePage", "ProfileTitleBase^s", editor_divider},
};

inline constexpr std::array<float, 4> uv(Cell cell) {
    return {float(cell.x) / width, float(cell.y) / height,
            float(cell.x + cell.width) / width, float(cell.y + cell.height) / height};
}

} // namespace native_scene::passport_atlas
