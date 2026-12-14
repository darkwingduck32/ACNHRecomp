#pragma once

#include "critterpedia_atlas.h"
#include "native_menu_art.h"
#include "native_road_picker.h"

#include <atomic>
#include <cstdio>

namespace native_critterpedia {

using namespace native_road_picker;
namespace art = native_scene::critterpedia_atlas;

struct Picture {
    Bounds bounds{};
    uint8_t alpha{};
    explicit operator bool() const { return alpha != 0; }
};

struct Label {
    Picture picture;
    Text text;
};

struct Entry {
    U part{};
    Picture frame, icon;
    uint32_t texture{};
    int index = -1, category = -1;
    bool matrix{}, focused{};
};

struct Illustration {
    Picture picture;
    uint32_t texture{};
    int category = -1;
};

struct Tab {
    Picture icon;
    Label label;
};

struct Page {
    U frame{}, root{};
    Picture background, scroll, matrix, categories, caption, donation;
    std::array<Tab, 3> tabs{};
    std::array<Label, 2> shoulders{};
    Label name;
    std::array<Entry, 96> entries{};
    size_t count{};
    std::array<Illustration, 24> illustrations{};
    size_t illustration_count{};
};

inline std::mutex mutex;
inline std::atomic<U> observed_frame{};
inline std::array<Page, 4> pages;

inline std::optional<Picture> picture(U pane) {
    const auto flags = read<uint32_t>(pane + 0x58);
    const auto opacity = uint8_t(flags >> 16);
    if (!(flags & 1) || !opacity) return {};
    const auto matrix = read<std::array<float, 12>>(pane + 0x70);
    const auto size = read<std::array<float, 2>>(pane + 0x50);
    const auto valid = [](float value) { return std::isfinite(value); };
    if (!std::ranges::all_of(matrix, valid) || !std::ranges::all_of(size, valid) ||
        size[0] <= 0 || size[1] <= 0 || size[0] > 20000 || size[1] > 2000) return {};
    const auto width = (std::abs(matrix[0]) * size[0] + std::abs(matrix[1]) * size[1]) / 1920.f;
    const auto height = (std::abs(matrix[4]) * size[0] + std::abs(matrix[5]) * size[1]) / 1080.f;
    const auto origin = flags >> 24;
    const auto x = .5f + matrix[3] / 1920.f - ((origin & 3) == 1 ? 0 : (origin & 3) == 2 ? width : width / 2);
    const auto y = .5f - matrix[7] / 1080.f - ((origin & 12) == 4 ? 0 : (origin & 12) == 8 ? height : height / 2);
    if (width <= 0 || height <= 0 || x + width <= 0 || y + height <= 0 || x >= 1 || y >= 1) return {};
    return Picture{{x, y, x + width, y + height}, opacity};
}

struct TextureName {
    std::array<char, 80> bytes{};
    std::string_view view() const { return bytes.data(); }
};

inline U texture_info(U pane) {
    if (const auto info = native_menu_art::picture_texture(pane)) return info;
    return native_menu_art::picture_texture(pane, 2);
}

inline TextureName texture_name(U info) {
    TextureName result;
    const auto record = read<U>(info ? info + 0x10 : 0);
    if (read<uint32_t>(record) != 0x49545242) return result;
    const auto str = read<U>(record + 0x60);
    const auto length = read<uint16_t>(str);
    if (!length || length >= result.bytes.size() ||
        !native_capture::read_metadata(result.bytes.data(), str + 2, length + 1) || result.bytes[length]) return {};
    return result;
}

inline int suffix(std::string_view name) {
    if (name.size() < 2 || name[name.size() - 2] < '0' || name[name.size() - 2] > '9' ||
        name.back() < '0' || name.back() > '9') return -1;
    return 10 * (name[name.size() - 2] - '0') + name.back() - '0';
}

struct Context {
    U entry{};
    int index = -1, tab = -1, illustration = -1;
    bool matrix{}, caption{}, scroll{};
};

inline std::optional<Context> context(U pane, U page) {
    Context result;
    auto p = parent(pane);
    for (unsigned step = 0; p && step < 20; ++step, p = parent(p)) {
        if (!(read<uint8_t>(p + 0x58) & 1)) return {};
        if (p == page) return result;
        const auto field = pane_name(p);
        const auto name = field.name();
        if (name.starts_with("L_Btn_") && name.size() == 8) {
            result.entry = p;
            result.index = suffix(name);
        } else if (name == "L_BtnListMatrix_00") result.matrix = true;
        else if (name == "L_BtnList_00") result.scroll = true;
        else if (name.starts_with("L_Category_") && name.size() == 13) result.tab = suffix(name);
        else if (name == "L_ItemName_00") result.caption = true;
        else if (name == "N_Insect_00") result.illustration = 0;
        else if (name == "N_Fish_00") result.illustration = 1;
        else if (name == "N_DiveFish_00") result.illustration = 2;
    }
    return {};
}

inline Entry* entry_for(Page& page, const Context& context) {
    const auto end = page.entries.begin() + page.count;
    const auto found = std::find_if(page.entries.begin(), end, [&](const Entry& entry) { return entry.part == context.entry; });
    if (found != end) return &*found;
    if (page.count == page.entries.size()) return nullptr;
    auto& entry = page.entries[page.count++];
    entry.part = context.entry;
    entry.index = context.index;
    entry.matrix = context.matrix;
    return &entry;
}

inline int category_of(std::string_view texture) {
    if (texture.find("DiveFish") != std::string_view::npos) return 2;
    if (texture.find("Fish") != std::string_view::npos) return 1;
    if (texture.find("Insect") != std::string_view::npos) return 0;
    return -1;
}

inline uint32_t known_icon(U info, std::string_view name) {
    if (const auto key = native_menu_art::dynamic_icon(info)) return key;
    using native_menu_art::icon::Family;
    const auto record = read<U>(info ? info + 0x10 : 0);
    if (read<uint32_t>(record + 0x1c) != 0x3006 || name.empty()) return 0;
    if (name.starts_with("Insect")) return native_menu_art::icon::key(name, Family::bug);
    if (name.starts_with("Fish")) return native_menu_art::icon::key(name, Family::fish);
    if (name.starts_with("DiveFish")) return native_menu_art::icon::key(name, Family::sea_creature);
    return 0;
}

enum class DetailArt { line, heading, season, month, current_month, hours, scale, current_time, caption, museum };
enum class DetailText { heading, month, hours, name, status };

struct DetailPart {
    Picture picture;
    DetailArt kind{};
    bool from_capture{};
};

struct DetailLabel {
    Label label;
    DetailText kind{};
    unsigned month{};
    bool from_capture{};
};

struct Detail {
    U frame{}, root{};
    Picture paper, capture_source, capture_destination;
    Illustration creature;
    std::array<DetailPart, 56> parts{};
    std::array<DetailLabel, 40> labels{};
    size_t part_count{}, label_count{};
    unsigned active_months{};
};

inline std::atomic<U> detail_frame{};
inline std::array<Detail, pages.size()> details;

inline void observe_detail(U frame, U pane, std::string_view name) {
    const bool is_creature = name == "P_DummyPic_00" || name == "P_Pic_01" || name == "P_Capture_00";
    const bool capture_root = name == "N_Capture_00";
    const bool is_text = name.starts_with("T_Title_") || name.starts_with("T_Time") || name.starts_with("T_Name_") ||
                         name == "T_Get_00" || name == "T_Museum_00" || name == "T_Text_00" || name == "T_Num_00";
    std::optional<DetailArt> art_kind;
    if (name.starts_with("W_Line_") || name.starts_with("W_SeasonLine_")) art_kind = DetailArt::line;
    else if (name.starts_with("W_Title_")) art_kind = DetailArt::heading;
    else if (name == "P_SeasonBase_00") art_kind = DetailArt::season;
    else if (name == "W_SeasonBase_00") art_kind = DetailArt::month;
    else if (name == "W_Now_00") art_kind = DetailArt::current_month;
    else if (name.starts_with("W_InsectBar_") || name.starts_with("W_FishBar_")) art_kind = DetailArt::hours;
    else if (name == "P_Line_00") art_kind = DetailArt::scale;
    else if (name == "P_NowLine_00") art_kind = DetailArt::current_time;
    else if (name.starts_with("P_InfoBase_")) art_kind = DetailArt::caption;
    else if (name == "P_Mark_00") art_kind = DetailArt::museum;
    const bool is_paper = name == "P_DetailBase_00";
    if (!is_paper && !is_creature && !capture_root && !is_text && !art_kind) return;
    const auto region = picture(pane);
    if (!region) return;

    U root{};
    int month = -1;
    bool under_capture{};
    for (U p = parent(pane), depth = 0; p && depth != 20; ++depth, p = parent(p)) {
        const auto field = pane_name(p);
        const auto branch = field.name();
        if (!(read<uint8_t>(p + 0x58) & 1)) return;
        if (branch == "N_Detail") {
            root = ancestor(p, {"N_InOut_00", "RootPane"});
            break;
        }
        if (branch.starts_with("L_Season_")) month = suffix(branch);
        if (branch == "N_Capture_00" && ancestor(p, {"N_InOut_00", "L_Detail_00"})) under_capture = true;
    }
    if (!root) return;
    std::lock_guard lock(mutex);
    auto& detail = details[frame % details.size()];
    if (detail.frame > frame) return;
    if (detail.frame != frame) detail = Detail{frame, root};
    if (detail.root != root) return;
    if (is_paper) {
        detail.paper = *region;
        detail_frame.store(frame, std::memory_order_relaxed);
    } else if (capture_root && ancestor(pane, {"N_InOut_00", "L_Detail_00"})) {
        detail.capture_source = *region;
    } else if (name == "P_Capture_00" && ancestor(pane, {"N_InOut_00", "L_Detail_00"})) {
        detail.capture_destination = *region;
    } else if (is_creature) {
        const auto info = texture_info(pane);
        const auto binding = texture_name(info);
        const auto key = known_icon(info, binding.view());
        if (key && (name == "P_DummyPic_00" || !detail.creature.texture))
            detail.creature = {*region, key, category_of(binding.view())};
    } else if (is_text && detail.label_count < detail.labels.size()) {
        const auto text = read_text(pane, region->bounds);
        if (!text.size) return;
        auto kind = DetailText::status;
        if (name.starts_with("T_Title_")) kind = DetailText::heading;
        else if (name.starts_with("T_Name_")) kind = DetailText::name;
        else if (name.starts_with("T_Time")) kind = DetailText::hours;
        else if (name == "T_Text_00" && month >= 0 && month < 12) kind = DetailText::month;
        else if (name == "T_Text_00") return;
        detail.labels[detail.label_count++] = {{*region, text}, kind, month >= 0 ? unsigned(month) : 0, under_capture};
    } else if (art_kind && detail.part_count < detail.parts.size()) {
        if (*art_kind == DetailArt::month && month >= 0 && month < 12) detail.active_months |= 1u << unsigned(month);
        detail.parts[detail.part_count++] = {*region, *art_kind, under_capture};
    }
}

inline void observe(U pane) {
    const U frame = native_capture::frame();
    if (!pane || !observing(frame)) return;
    const auto field = pane_name(pane);
    const auto name = field.name();
    observe_detail(frame, pane, name);
    if (name == "P_Base_00" && read<std::array<float, 2>>(pane + 0x50) == std::array{2450.f, 1500.f}) {
        const auto root = ancestor(pane, {"N_InOut_00", "RootPane"});
        const auto background = picture(pane);
        if (!root || !background || !(read<uint8_t>(parent(pane) + 0x58) & 1)) return;
        std::lock_guard lock(mutex);
        auto& page = pages[frame % pages.size()];
        if (page.frame > frame) return;
        if (page.frame != frame) page = Page{frame, root};
        if (page.root != root) return;
        page.background = *background;
        observed_frame.store(frame, std::memory_order_relaxed);
        return;
    }
    if (observed_frame.load(std::memory_order_relaxed) != frame) return;
    constexpr std::array relevant{"W_Base_00", "W_BaseMatrix_00", "W_CategoryBase_00", "P_Frame_00", "P_Icon_00",
                                  "P_Get_00", "P_Base_01", "T_Category_00", "P_InfoBase_00", "T_Name_00", "P_Mark_00",
                                  "T_L_00", "T_R_00"};
    if (std::ranges::find(relevant, name) == relevant.end()) return;
    const auto region = picture(pane);
    if (!region) return;
    std::lock_guard lock(mutex);
    auto& page = pages[frame % pages.size()];
    if (page.frame != frame) return;
    const auto branch = context(pane, page.root);
    if (!branch) return;
    if (branch->entry && (branch->matrix || branch->scroll) && (name == "P_Frame_00" || name == "P_Icon_00")) {
        auto* entry = entry_for(page, *branch);
        if (!entry) return;
        const auto info = texture_info(pane);
        const auto binding = texture_name(info);
        if (name == "P_Frame_00") {
            entry->frame = *region;
            entry->focused = binding.view().find("Focus") != std::string_view::npos;
        } else {
            entry->icon = *region;
            entry->category = category_of(binding.view());
            entry->texture = known_icon(info, binding.view());
        }
    } else if (branch->tab >= 0 && branch->tab < int(page.tabs.size())) {
        auto& tab = page.tabs[size_t(branch->tab)];
        if (name == "P_Icon_00") tab.icon = *region;
        else if (name == "T_Category_00") tab.label = {*region, read_text(pane, region->bounds)};
    } else if (branch->illustration >= 0 && (name == "P_Get_00" || name == "P_Base_01")) {
        if (page.illustration_count == page.illustrations.size()) return;
        const auto info = name == "P_Get_00" ? texture_info(pane) : 0;
        const auto binding = texture_name(info);
        const auto key = known_icon(info, binding.view());
        if (key || name == "P_Base_01") page.illustrations[page.illustration_count++] = {*region, key, branch->illustration};
    } else if (branch->caption) {
        if (name == "P_InfoBase_00") page.caption = *region;
        else if (name == "P_Mark_00") page.donation = *region;
        else if (name == "T_Name_00") page.name = {*region, read_text(pane, region->bounds)};
    } else if (name == "W_Base_00" && pane_name(parent(pane)).name() == "N_Pos_00") page.scroll = *region;
    else if (name == "W_BaseMatrix_00") page.matrix = *region;
    else if (name == "W_CategoryBase_00") page.categories = *region;
    else if (name == "T_L_00" || name == "T_R_00")
        page.shoulders[name == "T_R_00"] = {*region, read_text(pane, region->bounds)};
}

struct Result {
    int category = -1, focused = -1;
    unsigned entries{}, known{};
    int cursor_x = -1, cursor_y = -1;
    bool matrix{}, detail{};
    uint32_t creature{};
    uint64_t detail_name{};
    unsigned detail_labels{}, active_months{}, hour_ranges{};
};

inline uint64_t name_key(const Text& text) {
    if (!text.size) return 0;
    auto key = uint64_t{14695981039346656037ull};
    for (const auto c : text.view()) {
        const auto folded = c >= u'A' && c <= u'Z' ? c + (u'a' - u'A') : c;
        key = (key ^ folded) * 1099511628211ull;
    }
    return key;
}

inline std::optional<Result> append(U frame, std::vector<NativeSceneLiveSprite>& sprites) {
    const bool showing_detail = detail_frame.load(std::memory_order_relaxed) == frame;
    if (!showing_detail && observed_frame.load(std::memory_order_relaxed) != frame) return {};
    Page page;
    Detail detail;
    {
        std::lock_guard lock(mutex);
        if (showing_detail) detail = details[frame % details.size()];
        else page = pages[frame % pages.size()];
    }
    if (showing_detail ? detail.frame != frame || !detail.paper : page.frame != frame || !page.background) return {};
    constexpr Bounds white{1, 1, 1, 1}, screen{0, 0, 1, 1};
    const auto add = [&](uint32_t texture, const Bounds& rect, const Bounds& uv, const Bounds& color,
                         const Bounds& clip = {0, 0, 1, 1}) {
        const Bounds clipped{std::max({rect[0], clip[0], 0.f}), std::max({rect[1], clip[1], 0.f}),
                             std::min({rect[2], clip[2], 1.f}), std::min({rect[3], clip[3], 1.f})};
        if (clipped[0] >= clipped[2] || clipped[1] >= clipped[3]) return;
        NativeSceneLiveSprite sprite{texture};
        for (size_t i = 0; i < clipped.size(); ++i) {
            const auto k = i % 2;
            sprite.rect[i] = clipped[i];
            sprite.uv[i] = std::lerp(uv[k], uv[k + 2], (clipped[i] - rect[k]) / (rect[k + 2] - rect[k]));
            sprite.rgba[i] = color[i];
        }
        if (sprite.uv[0] < sprite.uv[2] && sprite.uv[1] < sprite.uv[3]) sprites.push_back(sprite);
    };
    const auto draw = [&](const Picture& p, art::Cell cell, Bounds rgba = {1, 1, 1, 1}) {
        if (!p) return;
        rgba[3] *= p.alpha / 255.f;
        add(art::texture, p.bounds, art::uv(cell), rgba);
    };
    const auto draw_text = [&](const Label& text, float scale, const Bounds& color, bool left_aligned = false) {
        if (!text.text.size || !text.picture) return;
        const auto& rect = text.picture.bounds;
        float width = 0;
        for (const auto c : text.text.view()) width += native_dialogue::find_glyph(c).box[4] * scale;
        auto ink = color;
        ink[3] *= text.picture.alpha / 255.f;
        const auto x = left_aligned ? rect[0] * 1280.f : (rect[0] + rect[2]) * 640.f - width * .5f;
        const auto y = (rect[1] + rect[3]) * 360.f + 10.f * scale;
        const auto start = sprites.size();
        native_dialogue::label_sprites(sprites, text.text.view(), x, x + width + 1.f, y, ink, scale);
        sprites.erase(std::remove_if(sprites.begin() + start, sprites.end(), [](const auto& glyph) {
            return !std::ranges::all_of(glyph.rect, [](float v) { return v >= 0.f && v <= 1.f; });
        }), sprites.end());
    };
    const auto capsule = [&](const Picture& p, art::Cell left, art::Cell right, const Bounds& tint) {
        if (!p) return;
        const auto& r = p.bounds;
        const auto aspect = float(left.width) / left.height;
        const auto cap = std::min((r[2] - r[0]) * .49f, (r[3] - r[1]) * (720.f / 1280.f) * aspect);
        auto color = tint;
        color[3] *= p.alpha / 255.f;
        const art::Cell center{left.x + left.width - 2, left.y, 1, left.height};
        add(art::texture, {r[0], r[1], r[0] + cap, r[3]}, art::uv(left), color);
        add(art::texture, {r[0] + cap, r[1], r[2] - cap, r[3]}, art::uv(center), color);
        add(art::texture, {r[2] - cap, r[1], r[2], r[3]}, art::uv(right), color);
    };
    const auto icon = [&](const Picture& p, uint32_t texture) {
        if (p && texture) add(texture, p.bounds, screen, {1, 1, 1, p.alpha / 255.f});
    };
    const auto guides = [&] {
        append_labels(frame, 0, -1, sprites, [&](const Bounds& rect, const Bounds& uv, const Bounds& rgba) {
            add(native_road_picker::atlas_texture, rect, uv, rgba);
        });
    };

    Result result;
    if (showing_detail) {
        result.detail = true;
        const auto outline = [&](const Picture& p, const Bounds& ink) {
            const auto& r = p.bounds;
            constexpr float x = .0011f, y = .0017f;
            draw({{r[0], r[1], r[2], r[1] + y}, p.alpha}, art::solid, ink);
            draw({{r[0], r[3] - y, r[2], r[3]}, p.alpha}, art::solid, ink);
            draw({{r[0], r[1] + y, r[0] + x, r[3] - y}, p.alpha}, art::solid, ink);
            draw({{r[2] - x, r[1] + y, r[2], r[3] - y}, p.alpha}, art::solid, ink);
        };
        constexpr Bounds ink{.32f, .29f, .17f, 1.f}, lines{.39f, .33f, .21f, .46f};
        const auto project_capture = [&](Picture p) -> Picture {
            if (!detail.capture_source || !detail.capture_destination) return {};
            const auto& from = detail.capture_source.bounds;
            const auto& to = detail.capture_destination.bounds;
            for (size_t i = 0; i < p.bounds.size(); ++i) {
                const auto axis = i % 2;
                p.bounds[i] = std::lerp(to[axis], to[axis + 2], (p.bounds[i] - from[axis]) / (from[axis + 2] - from[axis]));
            }
            return p;
        };
        const auto highlight = [&](Picture p, float horizontal, float vertical) {
            if (!p) return;
            auto& r = p.bounds;
            const auto inset_x = horizontal * (r[2] - r[0]);
            const auto inset_y = vertical * (r[3] - r[1]);
            r = {r[0] + inset_x, r[1] + inset_y, r[2] - inset_x, r[3] - inset_y};
            draw(p, art::solid, {.90f, .80f, .10f, .94f});
        };
        draw({screen, 255}, art::background);
        draw(detail.paper, art::background, {.99f, .96f, .82f, .65f});
        outline(detail.paper, lines);
        for (size_t i = 0; i < detail.part_count; ++i) {
            const auto& [picture, kind, from_capture] = detail.parts[i];
            const auto p = from_capture ? project_capture(picture) : picture;
            switch (kind) {
            case DetailArt::line: draw(p, art::detail_line, lines); break;
            case DetailArt::heading:
                capsule(p, art::detail_heading, art::detail_heading_right, {.68f, .70f, .25f, .58f}); break;
            case DetailArt::season: outline(p, lines); break;
            case DetailArt::month: highlight(p, .04f, .15f); break;
            case DetailArt::current_month: outline(p, {.86f, .37f, .20f, .9f}); break;
            case DetailArt::hours:
                highlight(p, 0.f, .23f);
                ++result.hour_ranges;
                break;
            case DetailArt::scale: draw(p, art::time_scale, ink); break;
            case DetailArt::current_time: draw(p, art::time_now, {.88f, .35f, .20f, 1.f}); break;
            case DetailArt::caption: capsule(p, art::detail_caption, art::detail_caption_right, white); break;
            case DetailArt::museum: draw(p, art::museum, ink); break;
            }
        }
        for (size_t i = 0; i < detail.label_count; ++i) {
            auto [label, kind, month, from_capture] = detail.labels[i];
            if (from_capture) label.picture = project_capture(label.picture);
            auto tint = ink;
            float scale = .75f;
            if (kind == DetailText::hours) scale = .56f;
            else if (kind == DetailText::month && !(detail.active_months & (1u << month))) tint[3] = .37f;
            else if (kind == DetailText::name) {
                scale = .86f;
                result.detail_name = name_key(label.text);
            }
            draw_text(label, scale, tint, kind == DetailText::heading || kind == DetailText::hours || from_capture);
        }
        icon(detail.creature.picture, detail.creature.texture);
        guides();
        result.creature = detail.creature.texture;
        result.detail_labels = static_cast<unsigned>(detail.label_count);
        result.active_months = detail.active_months;
        return result;
    }
    result.matrix = bool(page.matrix);
    result.detail_name = name_key(page.name.text);
    draw(page.background, art::background);
    const auto& paper = page.matrix ? page.matrix : page.scroll;
    draw(paper, art::background, {.99f, .98f, .95f, .72f});
    if (paper) {
        const auto& r = paper.bounds;
        const float edge = std::min(.018f, (r[3] - r[1]) * .15f);
        draw({{r[0], r[1], r[2], r[1] + edge}, paper.alpha}, art::top, {.8f, .74f, .55f, .24f});
        draw({{r[0], r[3] - edge, r[2], r[3]}, paper.alpha}, art::bottom, {.8f, .74f, .55f, .24f});
    }
    for (size_t i = 0; i < page.illustration_count; ++i) {
        const auto& illustration = page.illustrations[i];
        if (illustration.texture) icon(illustration.picture, illustration.texture);
        else draw(illustration.picture, art::ring[size_t(illustration.category)], {.64f, .51f, .33f, .65f});
    }
    capsule(page.categories, art::category_cap, art::category_cap_right, {.94f, .86f, .72f, 1.f});
    for (size_t i = 0; i < page.tabs.size(); ++i) {
        const auto& tab = page.tabs[i];
        const bool active = tab.label.text.size && tab.label.picture.alpha > 160;
        if (active) result.category = static_cast<int>(i);
        draw(tab.icon, art::category[i], active ? Bounds{.94f, .72f, .24f, 1.f} : Bounds{.48f, .42f, .31f, 1.f});
        draw_text(tab.label, .62f, {.35f, .21f, .12f, 1.f});
    }
    for (size_t i = 0; i < page.shoulders.size(); ++i) {
        auto shoulder = page.shoulders[i];
        if (shoulder.text.size == 1 && shoulder.text.units[0] >= u'\ue000') shoulder.text.units[0] = i ? u'R' : u'L';
        draw_text(shoulder, .65f, {.39f, .27f, .17f, 1.f});
    }
    for (size_t i = 0; i < page.count; ++i) {
        const auto& entry = page.entries[i];
        ++result.entries;
        if (entry.focused) result.focused = entry.index;
        if (entry.texture) ++result.known;
        const auto& frames = entry.matrix ? art::matrix_frame : art::strip_frame;
        draw(entry.frame, frames[entry.focused], {.65f, .54f, .31f, .62f});
        if (entry.texture) icon(entry.icon, entry.texture);
        else if (const auto category = entry.category >= 0 ? entry.category : result.category; category >= 0) {
            auto placeholder = entry.icon;
            if (!placeholder && entry.frame) {
                placeholder = entry.frame;
                auto& r = placeholder.bounds;
                const auto inset_x = (r[2] - r[0]) * (entry.matrix ? 32.f / 184.f : 17.f / 130.f);
                const auto inset_y = (r[3] - r[1]) * (entry.matrix ? 38.f / 196.f : 11.f / 118.f);
                r = {r[0] + inset_x, r[1] + inset_y, r[2] - inset_x, r[3] - inset_y};
            }
            draw(placeholder, art::unknown_icon[size_t(category)], {.72f, .65f, .44f, .65f});
        }
    }
    capsule(page.caption, art::caption, art::caption_right, white);
    draw(page.donation, art::museum, {.48f, .31f, .19f, 1.f});
    draw_text(page.name, .95f, {.31f, .20f, .12f, 1.f});
    Cursor cursor;
    {
        std::lock_guard lock(picker_mutex);
        cursor = cursors[frame % cursors.size()];
    }
    if (cursor.frame == frame && !cursor.conflict) {
        result.cursor_x = int(cursor.bounds[0] * 1280.f);
        result.cursor_y = int(cursor.bounds[1] * 720.f);
        add(native_road_picker::atlas_texture, cursor.bounds,
            native_scene::road_picker_atlas::uv(native_scene::road_picker_atlas::cursor), {1, 1, 1, cursor.alpha / 255.f});
    }
    guides();
    return result;
}

inline void report(U frame, const std::optional<Result>& book) {
    if (book && book->detail)
        std::fprintf(stderr, "native scene live Critterpedia detail: frame %llu creature %08x name %016llx labels %u months %03x hours %u\n",
                     static_cast<unsigned long long>(frame), book->creature, static_cast<unsigned long long>(book->detail_name),
                     book->detail_labels, book->active_months, book->hour_ranges);
    else if (book) {
        std::fprintf(stderr, "native scene live Critterpedia: frame %llu category %d rows %u known %u focus %d cursor %d %d matrix %u\n",
                     static_cast<unsigned long long>(frame), book->category, book->entries, book->known, book->focused,
                     book->cursor_x, book->cursor_y, unsigned(book->matrix));
        if (book->detail_name)
            std::fprintf(stderr, "native scene live Critterpedia selection: frame %llu name %016llx\n",
                         static_cast<unsigned long long>(frame), static_cast<unsigned long long>(book->detail_name));
    }
}

}
