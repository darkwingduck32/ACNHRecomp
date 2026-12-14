#include "game_asset.h"

#include <algorithm>
#include <array>
#include <iostream>
#include <stdexcept>
#include <string_view>

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    try {
        const native_scene::GameLayout bell(argv[1], "LBellCounterRT");
        for (const auto pane : {"P_Icon_00", "P_IconBase_00", "W_BaseL_00", "W_BaseStripe_00"}) {
            const auto art = bell.art(pane, native_scene::GameLayoutArt::bell);
            const std::string_view name(pane);
            const uint32_t edge = name.starts_with("P_") ? 96 : 128;
            if (art.width != edge || art.height != edge || art.rgba.size() != size_t(edge) * edge * 4)
                throw std::runtime_error("wrong authored Bells artwork dimensions");
            bool transparent = false, covered = false;
            const std::array<uint8_t, 3> display_color = name == "W_BaseStripe_00" ?
                std::array<uint8_t, 3>{189, 166, 71} : std::array<uint8_t, 3>{255, 249, 227};
            for (size_t i = 3; i < art.rgba.size(); i += 4) {
                transparent |= art.rgba[i] == 0;
                covered |= art.rgba[i] == 255;
                if (name != "P_Icon_00" && art.rgba[i] == 255 &&
                    !std::equal(display_color.begin(), display_color.end(), art.rgba.begin() + i - 3))
                    throw std::runtime_error("Bells mask tint does not match the displayed stock color");
            }
            if (!transparent || !covered) throw std::runtime_error("missing Bells artwork coverage");
        }
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
