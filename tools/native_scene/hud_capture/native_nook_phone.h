#pragma once

#include "native_road_picker.h"
#include "native_camera_guide.h"
#include "phone_atlas_layout.h"

#include <span>

namespace native_nook_phone {
using namespace native_road_picker;
namespace atlas = native_scene::phone_atlas;
#if __has_include("live_nook_phone_catalog.h")
#include "live_nook_phone_catalog.h"
#else
inline constexpr uint32_t atlas_texture = atlas::runtime_texture;
#endif

struct Picture {
    Bounds bounds{};
    uint8_t alpha = 0;
    explicit operator bool() const { return alpha != 0; }
};

struct App {
    Picture background, icon, notification, empty;
    std::optional<std::array<uint8_t, 3>> color;
    int artwork = -1;
    bool available = false, focused = false, notification_read = false, recipe_plus = false;
};

struct Phone {
    U frame = 0, root = 0;
    Picture shell, signal, battery, selected_page;
    std::optional<Bounds> scissor;
    std::array<Picture, 2> page_dots;
    std::array<App, 18> apps;
    std::array<Text, 6> text;
    std::array<uint8_t, 6> text_alpha{};
};

inline std::mutex phone_mutex;
inline std::array<Phone, 4> phones;

inline U home(U pane) {
    const auto shell = ancestor(pane, {"N_InOut_00", "P_Base_00"});
    if (!shell || read<std::array<float, 2>>(shell + 0x50) != std::array{870.f, 840.f}) return 0;
    return ancestor(shell, {"N_All_00", "RootPane"});
}

struct AppPosition { U root; size_t index; };

inline std::optional<AppPosition> app_position(U button) {
    const auto part = parent(button);
    const auto field = pane_name(part);
    const auto label = field.name();
    if (pane_name(button).name() != "N_Btn_00" || label.size() != 14 ||
        !label.starts_with("L_Page0") || (label[7] != '0' && label[7] != '1') ||
        label.substr(8, 5) != "Btn_0" || label.back() < '0' || label.back() > '8') return {};
    const auto scissor = ancestor(part, {label[7] == '0' ? "N_Page_00" : "N_Page_01", "N_Scissor_00"});
    const auto root = home(scissor);
    if (!root) return {};
    return AppPosition{root, size_t(label[7] - '0') * 9 + size_t(label.back() - '0')};
}

inline constexpr std::array<std::string_view, atlas::icons.size()> app_types{
    "N_Friend", "N_Book", "N_Book2", "N_Shop", "N_ChatLog", "N_ClientList", "N_License", "N_Map", "N_Mile",
    "N_Mydesign", "N_Camera", "N_Profile", "N_Recipe", "N_RecipeType_01", "N_Rescue", "N_Share", "N_Study", "N_Tips"};

inline constexpr std::array<std::string_view, 6> text_panes{
    "T_Title_00", "T_Hour_00", "T_Colon_00", "T_Minute_00", "T_Ampm_00", "T_Ampm_01"};

inline std::optional<std::array<uint8_t, 3>> picture_color(U pane) {
    // The picture's material stores its evaluated output color after its first RGBA value.
    const auto material = read<U>(pane + 0xd8);
    if (!material) return {};
    const auto rgba = read<std::array<uint8_t, 4>>(material + 0xc);
    if (!rgba[3]) return {};
    return std::array<uint8_t, 3>{rgba[0], rgba[1], rgba[2]};
}

struct WipePicture {
    Picture picture;
    Bounds tint{1, 1, 1, 1};
    atlas::Cell cell{};
};

struct DeviceWipe {
    U frame{}, root{};
    WipePicture background, effect, icon;
};

inline std::array<DeviceWipe, phones.size()> device_wipes;

inline Bounds wipe_tint(U pane) {
    const auto authored = picture_color(pane);
    Bounds color{1, 1, 1, 1};
    if (authored) {
        for (size_t i = 0; i < authored->size(); ++i) {
            const float value = (*authored)[i] / 255.f;
            color[i] = value <= .0031308f ? 12.92f * value : 1.055f * std::pow(value, 1.f / 2.4f) - .055f;
        }
    }
    return color;
}

inline std::optional<unsigned> wipe_texture(U pane, std::span<const std::string_view> textures) {
    const auto material = read<U>(pane + 0xd8);
    const auto maps = read<U>(material + 0x18);
    const auto record = read<U>(read<U>(maps + 8) + 0x10);
    if (read<uint32_t>(record) != 0x49545242) return {};
    const auto address = read<U>(record + 0x60);
    const auto length = read<uint16_t>(address);
    std::array<char, 48> name{};
    if (!length || length >= name.size() || !read_metadata(name.data(), address + 2, length + 1) || name[length])
        return {};
    const auto index = std::ranges::find(textures, std::string_view(name.data(), length));
    return index == textures.end() ? std::nullopt : std::optional{unsigned(index - textures.begin())};
}

inline bool observe_wipe(U frame, U pane, std::string_view name) {
    U group{}, root{};
    const auto size = read<std::array<float, 2>>(pane + 0x50);
    const bool background = name == "P_Base_00" && size == std::array{2940.f, 2272.f};
    const bool effect = name == "P_Ef_04" && size == std::array{300.f, 300.f};
    const bool icon = name == "P_Icon_00" && size == std::array{180.f, 180.f};
    if (background) group = parent(pane);
    else if (icon) group = parent(ancestor(pane, {"N_Loop_00", "N_Center_00"}));
    else if (!effect) return false;
    if (effect) root = parent(pane);
    else {
        const auto group_name = pane_name(group);
        const auto in_out = group_name.name();
        if (in_out != "N_InOut_00" && in_out != "N_InOut_01") return false;
        root = parent(group);
    }
    if (pane_name(root).name() != "RootPane") return false;
    auto cell = atlas::wipe_solid;
    if (effect || icon) {
        const auto index = effect ? wipe_texture(pane, atlas::wipe_effects) : wipe_texture(pane, atlas::wipe_icons);
        if (!index) return false;
        cell = effect ? atlas::wipe_effect(*index) : atlas::wipe_icon(*index);
    }
    const auto alpha = read<uint8_t>(pane + 0x5a);
    if (!alpha) return true;
    for (U active = pane; active; active = parent(active)) {
        if (!(read<uint8_t>(active + 0x58) & 1)) return true;
        if (active == root) break;
    }
    auto bounds = background ? std::optional<Bounds>{} : solved_bounds(pane);
    if (background) {
        const auto matrix = read<std::array<float, 12>>(pane + 0x70);
        if (!std::ranges::all_of(matrix, [](float value) { return std::isfinite(value); })) return true;
        const float x = .5f + matrix[3] / 1920.f;
        const float y = .5f - matrix[7] / 1080.f;
        const float half_x = (std::abs(matrix[0]) * size[0] + std::abs(matrix[1]) * size[1]) / 3840.f;
        const float half_y = (std::abs(matrix[4]) * size[0] + std::abs(matrix[5]) * size[1]) / 2160.f;
        if (!(half_x > 0.f && half_y > 0.f)) return true;
        bounds = Bounds{x - half_x, y - half_y, x + half_x, y + half_y};
    }
    if (!bounds) return true;
    const WipePicture picture{{*bounds, alpha}, wipe_tint(pane), cell};
    std::lock_guard lock(phone_mutex);
    auto& wipe = device_wipes[frame % device_wipes.size()];
    if (wipe.frame > frame) return true;
    if (wipe.frame != frame) wipe = DeviceWipe{frame, root};
    if (wipe.root != root) return true;
    if (background) wipe.background = picture;
    else if (effect) wipe.effect = picture;
    else wipe.icon = picture;
    return true;
}

inline void observe(U pane, U module_base) {
    const U frame = native_capture::frame();
    if (!pane || !observing(frame)) return;
    const auto label = pane_name(pane);
    const auto name = label.name();
    native_camera_guide::observe(frame, pane, name, module_base);
    if ((name == "P_Base_00" || name == "P_Icon_00" || name == "P_Ef_04") && observe_wipe(frame, pane, name)) return;
    const auto text = std::ranges::find(text_panes, name);
    const auto type = std::ranges::find(app_types, name);
    U root = 0, button = 0;
    if (name == "P_Base_00") {
        if (read<std::array<float, 2>>(pane + 0x50) == std::array{870.f, 840.f})
            root = ancestor(pane, {"N_All_00", "RootPane"});
        button = ancestor(pane, {"N_NonSelect_00", "N_Valid_00", "N_Btn_00"});
    } else if (name == "P_Icon_00" || name == "P_Icon_01") {
        root = home(pane);
        if (name == "P_Icon_00") button = ancestor(pane, {"N_NonSelect_00", "N_Valid_00", "N_Btn_00"});
    } else if (name == "N_Valid_00" || name == "P_Invalid_00") button = parent(pane);
    else if (name == "N_Select_00") button = ancestor(pane, {"N_Valid_00", "N_Btn_00"});
    else if (name == "N_RecipeType_01") button = ancestor(pane, {"N_Recipe", "N_Select_00", "N_Valid_00", "N_Btn_00"});
    else if (type != app_types.end()) button = ancestor(pane, {"N_Select_00", "N_Valid_00", "N_Btn_00"});
    else if (name == "P_UnreadMark_00" || name == "P_UnreadMark_01")
        button = ancestor(pane, {"N_Unread_00", "N_Valid_00", "N_Btn_00"});
    else if (name == "P_Point_00" || name == "P_Indicator_00" || name == "P_Indicator_01")
        root = home(ancestor(pane, {"N_Indicator_00", "L_Indicator_00"}));
    else if (name == "N_Scissor_00" || text == text_panes.begin()) root = home(pane);
    else if (text != text_panes.end()) root = home(ancestor(pane, {"N_TimeAll_00"}));
    else return;
    const auto found = app_position(button);
    if (found) root = found->root;
    if (!root) return;

    const auto alpha = read<uint8_t>(pane + 0x5a);
    const bool visible = read<uint8_t>(pane + 0x58) & 1;
    const auto rect = solved_bounds(pane);
    const auto word = text != text_panes.end() && rect && alpha && visible ? read_text(pane, *rect) : Text{};
    const auto picture = rect ? Picture{*rect, alpha} : Picture{};
    std::lock_guard lock(phone_mutex);
    auto& phone = phones[frame % phones.size()];
    if (phone.frame > frame) return;
    if (phone.frame != frame) phone = Phone{frame, root};
    if (phone.root != root) return;
    if (found) {
        auto& app = phone.apps[found->index];
        if (name == "P_Base_00") {
            app.background = picture;
            app.color = picture_color(pane);
        }
        else if (name == "P_Icon_00") app.icon = picture;
        else if (name == "N_Valid_00") app.available = visible && alpha != 0;
        else if (name == "P_Invalid_00" && visible) app.empty = picture;
        else if (name == "N_Select_00") app.focused = alpha > 128;
        else if (name == "N_RecipeType_01") app.recipe_plus = visible;
        else if (type != app_types.end()) {
            // The type animation sets local visibility per app, even on the inactive display branch.
            if (visible) app.artwork = int(type - app_types.begin());
        } else if (picture && visible) {
            app.notification = picture;
            app.notification_read = name == "P_UnreadMark_01";
        }
    } else if (name == "P_Base_00" && visible) phone.shell = picture;
    else if (name == "N_Scissor_00") phone.scissor = rect;
    else if (name == "P_Icon_00" && visible) phone.signal = picture;
    else if (name == "P_Icon_01" && visible) phone.battery = picture;
    else if (name == "P_Point_00" && visible) phone.selected_page = picture;
    else if (name.starts_with("P_Indicator_") && visible) phone.page_dots[size_t(name.back() - '0')] = picture;
    else if (text != text_panes.end()) {
        const auto index = size_t(text - text_panes.begin());
        phone.text[index] = word;
        phone.text_alpha[index] = alpha;
    }
}

struct Result {
    uint32_t available = 0;
    int focused_app = -1;
    uint8_t opacity = 0;
};

inline void append_wipe(U frame, std::vector<NativeSceneLiveSprite>& sprites) {
    if (!observing(frame)) return;
    DeviceWipe wipe;
    {
        std::lock_guard lock(phone_mutex);
        wipe = device_wipes[frame % device_wipes.size()];
    }
    if (wipe.frame != frame || !wipe.background.picture) return;
    const auto begin = sprites.size();
    for (const auto* layer : {&wipe.background, &wipe.effect, &wipe.icon}) {
        const auto& picture = layer->picture;
        if (!picture) continue;
        const auto& rect = picture.bounds;
        const Bounds clipped{std::max(rect[0], 0.f), std::max(rect[1], 0.f),
                             std::min(rect[2], 1.f), std::min(rect[3], 1.f)};
        if (clipped[0] >= clipped[2] || clipped[1] >= clipped[3]) continue;
        NativeSceneLiveSprite sprite{atlas_texture};
        const auto uv = atlas::uv(layer->cell);
        std::ranges::copy(layer->tint, sprite.rgba);
        sprite.rgba[3] *= picture.alpha / 255.f;
        for (size_t i = 0; i < clipped.size(); ++i) {
            const auto axis = i % 2;
            sprite.rect[i] = clipped[i];
            sprite.uv[i] = std::lerp(uv[axis], uv[axis + 2],
                                     (clipped[i] - rect[axis]) / (rect[axis + 2] - rect[axis]));
        }
        sprites.push_back(sprite);
    }
    if (sprites.size() != begin)
        std::fprintf(stderr, "native scene live NookPhone wipe: frame %llu opacity %u icon %u effect %u\n",
                     static_cast<unsigned long long>(frame), unsigned(wipe.background.picture.alpha),
                     unsigned(wipe.icon.picture.alpha), unsigned(wipe.effect.picture.alpha));
}

inline void report(U frame, const std::optional<Result>& phone) {
    if (phone)
        std::fprintf(stderr, "native scene live NookPhone: frame %llu available %05x focus %d opacity %u\n",
                     static_cast<unsigned long long>(frame), phone->available, phone->focused_app,
                     unsigned(phone->opacity));
}

inline std::optional<Result> append(U frame, std::vector<NativeSceneLiveSprite>& sprites) {
    native_camera_guide::append(frame, sprites);
    if (!observing(frame)) return {};
    Phone phone;
    {
        std::lock_guard lock(phone_mutex);
        phone = phones[frame % phones.size()];
    }
    if (phone.frame != frame || !phone.shell || !phone.scissor) return {};
    Result result{0, -1, phone.shell.alpha};
    const Bounds screen{0, 0, 1, 1};
    const auto sprite = [&](uint32_t slot, Bounds rect, Bounds source, const Bounds& rgba, const Bounds& clip) {
        const Bounds clipped{std::max({rect[0], clip[0], 0.f}), std::max({rect[1], clip[1], 0.f}),
                             std::min({rect[2], clip[2], 1.f}), std::min({rect[3], clip[3], 1.f})};
        if (clipped[0] >= clipped[2] || clipped[1] >= clipped[3]) return;
        NativeSceneLiveSprite instance{atlas_texture};
        instance.texture = slot;
        for (size_t i = 0; i < clipped.size(); ++i) {
            const auto axis = i % 2;
            instance.rect[i] = clipped[i];
            instance.uv[i] = std::lerp(source[axis], source[axis + 2],
                                        (clipped[i] - rect[axis]) / (rect[axis + 2] - rect[axis]));
            instance.rgba[i] = rgba[i];
        }
        sprites.push_back(instance);
    };
    const auto paint = [&](const Picture& picture, atlas::Cell cell, const Bounds& tint, const Bounds& clip) {
        if (!picture) return;
        auto color = tint;
        color[3] *= float(picture.alpha) / 255.f;
        sprite(atlas_texture, picture.bounds, atlas::uv(cell), color, clip);
    };
    const auto color = [](std::array<uint8_t, 3> linear, float alpha = 1.f) {
        Bounds tint{};
        for (size_t i = 0; i < linear.size(); ++i) {
            const float c = linear[i] / 255.f;
            tint[i] = c <= .0031308f ? 12.92f * c : 1.055f * std::pow(c, 1.f / 2.4f) - .055f;
        }
        tint[3] = alpha;
        return tint;
    };
    constexpr Bounds white{1, 1, 1, 1};
    auto shell = phone.shell;
    const auto shrink = (shell.bounds[2] - shell.bounds[0]) / 6.f;
    shell.bounds[0] += shrink;
    shell.bounds[2] -= shrink;
    paint(shell, atlas::shell, color({237, 232, 208}), screen);
    paint(phone.signal, atlas::signal, color({178, 165, 135}, .55f), screen);
    paint(phone.battery, atlas::battery, color({178, 165, 135}, .55f), screen);
    const auto draw_text = [&](const Text& text, float font, float ascent, const Bounds& ink) {
        if (!text.size) return;
        float width = 0.f;
        for (const auto code : text.view()) width += native_dialogue::find_glyph(code).box[4] * font;
        const float x = (text.bounds[0] + text.bounds[2]) * 640.f - width * .5f;
        const float baseline = (text.bounds[1] + text.bounds[3]) * 360.f + ascent;
        const auto begin = sprites.size();
        native_dialogue::label_sprites(sprites, text.view(), x, x + width + 1.f, baseline, ink, font);
        sprites.erase(std::remove_if(sprites.begin() + begin, sprites.end(), [](const NativeSceneLiveSprite& glyph) {
            return !std::ranges::all_of(glyph.rect, [](float c) { return c >= 0.f && c <= 1.f; });
        }), sprites.end());
    };
    draw_text(phone.text[0], .88f, 11.f, color({65, 50, 35}, phone.text_alpha[0] / 255.f));
    const auto& hour = phone.text[1];
    const auto& separator = phone.text[2];
    const auto& minute = phone.text[3];
    if (hour.size && minute.size) {
        Text clock{Bounds{hour.bounds[0], hour.bounds[1], minute.bounds[2], minute.bounds[3]}};
        const auto include = [&](std::u16string_view word) {
            if (word.size() > clock.units.size() - clock.size) return;
            std::ranges::copy(word, clock.units.begin() + clock.size);
            clock.size += word.size();
        };
        if (phone.text[4].size) {
            include(phone.text[4].view());
            include(u" ");
        }
        include(hour.view());
        include(separator.size ? separator.view() : u":");
        include(minute.view());
        if (phone.text[5].size) {
            include(u" ");
            include(phone.text[5].view());
        }
        const float opacity = std::min(phone.text_alpha[1], phone.text_alpha[3]) / 255.f;
        draw_text(clock, .55f, 6.f, color({178, 165, 135}, opacity));
    }
    for (const auto& app : phone.apps) {
        if (!app.available || app.artwork < 0 || !app.color) {
            paint(app.empty, atlas::dot, color({255, 255, 255}, .25f), *phone.scissor);
            continue;
        }
        auto background = app.background;
        auto icon = app.icon;
        if (app.focused) background.alpha = icon.alpha = phone.shell.alpha;
        const auto index = static_cast<unsigned>(app.artwork + (app.artwork == 12 && app.recipe_plus ? 1 : 0));
        result.available |= 1u << index;
        if (app.focused) result.focused_app = static_cast<int>(index);
        paint(background, atlas::tile, color(*app.color), *phone.scissor);
        paint(icon, atlas::icon(index), white, *phone.scissor);
        paint(app.notification, app.notification_read ? atlas::notice : atlas::unread, white, *phone.scissor);
    }
    for (const auto& page : phone.page_dots) paint(page, atlas::dot, color({160, 158, 138}, .55f), screen);
    paint(phone.selected_page, atlas::page_selection, color({0, 123, 104}), screen);
    Cursor cursor;
    {
        std::lock_guard lock(picker_mutex);
        cursor = cursors[frame % cursors.size()];
    }
    if (cursor.frame == frame && !cursor.conflict && cursor.bounds[0] >= shell.bounds[0] &&
        cursor.bounds[2] <= shell.bounds[2] && cursor.bounds[1] >= shell.bounds[1] && cursor.bounds[3] <= shell.bounds[3])
        paint({cursor.bounds, cursor.alpha}, atlas::cursor, white, screen);
    append_labels(frame, 0, -1, sprites, [&](const Bounds& rect, const Bounds& uv, const Bounds& rgba) {
        sprite(native_road_picker::atlas_texture, rect, uv, rgba, screen);
    });
    return result;
}

}
