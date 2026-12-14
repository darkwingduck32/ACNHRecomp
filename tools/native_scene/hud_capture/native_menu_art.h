#pragma once

#include "native_dialogue.h"
#include "menu_icon_key.h"

#include <mutex>
#include <unordered_map>

namespace native_menu_art {

using native_capture::U;
using native_dialogue::read;
namespace icon = native_scene::menu_icon;

struct Binding { U descriptor; uint32_t key; };
inline std::mutex mutex;
inline std::unordered_map<U, Binding> bindings;

inline void observe_assignment(U request, U texture_info, bool assigned) {
    if (!texture_info || !native_dialogue::observing(native_capture::frame())) return;
    const auto name_pointer = request ? read<U>(request + 0x60) : 0;
    std::array<char, 128> filename{};
    if (assigned && name_pointer)
        native_capture::read_metadata(filename.data(), name_pointer, filename.size() - 1);
    std::string_view name(filename.data());
    if (name.starts_with("Model/")) name.remove_prefix(6);
    constexpr std::string_view suffix = ".Nin_NX_NVN.zs";
    if (name.ends_with(suffix)) name.remove_suffix(suffix.size());
    const uint32_t key = icon::archive_key(name);
    const auto descriptor = read<U>(texture_info + 8);
    std::lock_guard lock(mutex);
    if (!key || descriptor == UINT64_MAX) {
        bindings.erase(texture_info);
        return;
    }
    if (bindings.size() >= 1024 && !bindings.contains(texture_info)) bindings.erase(bindings.begin());
    bindings.insert_or_assign(texture_info, Binding{descriptor, key});
}

inline U picture_texture(U pane, unsigned map_count = 1) {
    const auto material = read<U>(pane + 0xd8);
    if (!material || (read<uint32_t>(material + 0x14) & 3) != map_count) return 0;
    const auto maps = read<U>(material + 0x18);
    return maps ? read<U>(maps + 8) : 0;
}

inline uint32_t dynamic_icon(U texture_info) {
    if (!texture_info) return 0;
    const auto descriptor = read<U>(texture_info + 8);
    std::lock_guard lock(mutex);
    const auto found = bindings.find(texture_info);
    return found != bindings.end() && found->second.descriptor == descriptor ? found->second.key : 0;
}

inline uint32_t pocket_icon(U pane) {
    const auto texture_info = picture_texture(pane, 2);
    if (const auto key = dynamic_icon(texture_info)) return key;
    if (!texture_info) return 0;

    // An ordinary BNTX binding carries its own texture name and format.
    const auto record = read<U>(texture_info + 0x10);
    if (read<uint32_t>(record) != 0x49545242) return 0;
    const auto format = read<uint32_t>(record + 0x1c);
    if ((format != 0x2d06 && format != 0x1c06) ||
        read<uint32_t>(record + 0x24) != 128 || read<uint32_t>(record + 0x28) != 128)
        return 0;
    const auto name = read<U>(record + 0x60);
    const auto length = read<uint16_t>(name);
    std::array<char, 96> spelling{};
    if (!length || length >= spelling.size() ||
        !native_capture::read_metadata(spelling.data(), name + 2, length + 1) || spelling[length])
        return 0;
    const std::string_view basename(spelling.data(), length);
    if (basename.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_") !=
        std::string_view::npos) return 0;
    return icon::key(basename, icon::Family::pocket);
}

} // namespace native_menu_art
