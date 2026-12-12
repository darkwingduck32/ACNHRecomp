#pragma once

#include <array>
#include <string_view>

namespace native_scene::reaction_atlas {

struct Cell { unsigned x, y, width, height; };
inline constexpr unsigned width = 1452, height = 1504;
inline constexpr Cell cloud{0, 1320, 180, 180}, empty{184, 1320, 106, 106}, bubble_dot{294, 1320, 44, 44};

// Reaction IDs index the original Manpu icon resource table. Empty entries have no icon archive.
inline constexpr std::array<std::string_view, 105> names{
    "", "Smiling", "Laughing", "HappyFlower", "Love", "HappyDance", "", "Outraged", "", "Worried",
    "Sighing", "Thinking", "SadSpiral", "Frantic", "Crying", "Shocked", "Aha", "", "Surprised",
    "ColdChill", "Shaking", "Nodding", "IdeaBulb", "QuestionMark", "BrokenHeart", "Sleepy", "Blushing",
    "OhGeez", "Scheming", "Clapping", "Sneezing", "Cheering", "Greeting", "SmugFace", "", "Grin",
    "WrySmile", "", "", "Hesitate", "Negative", "Oops", "Dance", "AbsentMindedness", "Shaki", "Sleep", "",
    "Silent", "Hello", "", "", "", "", "", "Apologize", "Assent", "", "", "Pardon", "", "AddPrank",
    "AddScaring", "AddSitDown", "AddYoga", "AddHereYouGo", "AddGymnastics", "AddTakePictures", "AddSmell",
    "AddPraise", "AddWaveHands", "AddExcited", "AddConfetti", "AddViva", "AddEntice", "AddDance", "",
    "RequestWillingness", "RequestOkay", "AddRadioGymnastics01", "AddRadioGymnastics02",
    "AddRadioGymnastics03", "AddRadioGymnastics04", "AddRadioGymnastics05", "AddRadioGymnastics06",
    "AddRadioGymnastics07", "AddHula", "AddGreetingBothHands", "AddListen", "AddMusclePose", "AddRhythm",
    "AddStretch", "AddRequestLook", "AddPoseCool", "AddPoseNaturel", "AddKKFesUpper", "AddKKFesRight",
    "AddKKFesLeft", "AddKKFesLower", "AddKKFesPosing00", "AddKKFesPosing01", "AddKKFesPosing02",
    "AddKKFesPosing03", "AddKKFesPosing04", "AddKKFesPosing05", "AddKKFesPosing06",
};

constexpr Cell icon(unsigned reaction) {
    return {reaction % 11 * 132, reaction / 11 * 132, 128, 128};
}

constexpr std::array<float, 4> uv(Cell cell) {
    return {float(cell.x) / width, float(cell.y) / height,
            float(cell.x + cell.width) / width, float(cell.y + cell.height) / height};
}

}  // namespace native_scene::reaction_atlas
