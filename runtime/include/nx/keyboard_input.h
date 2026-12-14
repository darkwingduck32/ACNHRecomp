#pragma once

#include <array>
#include <cstdint>

namespace nx::plat {

using KeyboardInputReader = bool (*)(uint64_t guest_return_address, uint32_t& modifiers,
                                     std::array<uint8_t, 32>& keys);
void set_keyboard_input_reader(KeyboardInputReader reader);

} // namespace nx::plat
