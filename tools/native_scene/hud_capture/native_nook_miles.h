#pragma once

#include "native_menu_art.h"
#include "native_road_picker.h"
#include "nook_miles_atlas.h"

#include <cstdio>

namespace native_nook_miles {

using namespace native_road_picker;
namespace art = native_scene::nook_miles_atlas;

struct Picture {
    Bounds bounds{};
    uint8_t alpha{};
    explicit operator bool() const { return alpha != 0; }
};

inline std::optional<Picture> picture(U pane) {
    const auto flags = read<uint32_t>(pane + 0x58);
    const auto alpha = uint8_t(flags >> 16);
    if (!(flags & 1) || !alpha) return {};
    const auto matrix = read<std::array<float, 12>>(pane + 0x70);
    const auto size = read<std::array<float, 2>>(pane + 0x50);
    const auto finite = [](float n) { return std::isfinite(n); };
    if (!std::ranges::all_of(matrix, finite) || !std::ranges::all_of(size, finite) ||
        size[0] <= 0 || size[1] <= 0 || size[0] > 2600 || size[1] > 1500) return {};
    const auto width = (std::abs(matrix[0]) * size[0] + std::abs(matrix[1]) * size[1]) / 1920.f;
    const auto height = (std::abs(matrix[4]) * size[0] + std::abs(matrix[5]) * size[1]) / 1080.f;
    const auto origin = flags >> 24;
    const auto x = .5f + matrix[3] / 1920.f - ((origin & 3) == 1 ? 0 : (origin & 3) == 2 ? width : width / 2);
    const auto y = .5f - matrix[7] / 1080.f - ((origin & 12) == 4 ? 0 : (origin & 12) == 8 ? height : height / 2);
    if (width <= 0 || height <= 0 || x + width <= 0 || y + height <= 0 || x >= 1 || y >= 1) return {};
    return Picture{{x, y, x + width, y + height}, alpha};
}

struct Label {
    Picture picture;
    Text text;
};

struct Stamp { Picture blank, ink; int art = -1; };
struct Achievement {
    U part{};
    Picture card;
    Label title;
    std::array<Stamp, 6> stamps;
    unsigned category{};
};

struct Milestone {
    Picture slot, flag, ring, link;
    std::array<Stamp, 2> ink;
    Label target, date;
};

struct Details {
    U part{};
    Picture card, message, nook, progress, ready;
    Label title, count, slash, target, notice, claim, claim_icon;
    native_dialogue::Page description;
    Picture description_region;
    std::array<Milestone, 6> milestones;
    std::array<Picture, 4> links;
    unsigned category{};
};

struct Award {
    Picture panel, action, animal, tail, flag, icon, profile;
    std::array<Picture, 4> lines;
    std::array<Label, 2> keywords;
    Label heading, titles, amount;
    int pose = -1;
};

struct Quest {
    U part{};
    Picture body, icon, reward_icon, bonus_background;
    Label reward, count, target, slash, bonus, bonus_unit;
    uint32_t texture{};
};

struct Page {
    U frame{}, selected_quest{};
    Picture top, counter, counter_icon, quest_ground, scroll, scrollbar, guide;
    std::array<Picture, 3> clouds;
    Label balance, quest_title, guide_label;
    std::array<Achievement, 28> achievements;
    std::array<Quest, 6> daily, mini;
    std::array<Details, 3> details;
    Picture detail_backdrop;
    std::array<Picture, 2> arrows;
    Award award;
};

inline std::mutex mutex;
inline std::array<Page, 4> pages;

struct Name {
    std::array<char, 80> bytes{};
    std::string_view view() const { return bytes.data(); }
};

inline U texture_info(U pane) {
    if (const auto info = native_menu_art::picture_texture(pane)) return info;
    return native_menu_art::picture_texture(pane, 2);
}

inline Name texture_name(U info) {
    Name result;
    const auto record = read<U>(info ? info + 0x10 : 0);
    if (read<uint32_t>(record) != 0x49545242) return result;
    const auto text = read<U>(record + 0x60);
    const auto length = read<uint16_t>(text);
    if (!length || length >= result.bytes.size() ||
        !native_capture::read_metadata(result.bytes.data(), text + 2, length + 1) || result.bytes[length]) return {};
    return result;
}

inline int index(std::string_view name) {
    if (name.size() < 2 || name[name.size() - 2] < '0' || name[name.size() - 2] > '9' ||
        name.back() < '0' || name.back() > '9') return -1;
    return 10 * (name[name.size() - 2] - '0') + name.back() - '0';
}

struct Branch {
    U card{}, daily{}, mini{}, detail{};
    int stamp = -1, milestone = -1, arrow = -1, keyword = -1;
    bool title{}, counter{}, guide{}, scroll{}, sky{}, fill_stamp{};
    bool detail_list{}, award{};
};

inline std::optional<Branch> branch(U pane) {
    Branch result;
    unsigned depth = 24;
    for (U p = parent(pane); p && depth; p = parent(p), --depth) {
        if (!(read<uint8_t>(p + 0x58) & 1)) return {};
        const auto field = pane_name(p);
        const auto name = field.name();
        if (name.starts_with("L_ResultBtn_") && index(name) >= 0) result.card = p;
        else if (name.starts_with("L_Quest_") && index(name) >= 0) result.mini = p;
        else if (name.starts_with("L_Btn_") && name.size() == 8) {
            const auto size = read<std::array<float, 2>>(p + 0x50);
            if (size[0] > 375.f && size[0] < 390.f && size[1] > 595.f && size[1] < 610.f) result.daily = p;
            else if (ancestor(p, {"N_SlideArea_00", "N_Scissor_00", "L_ResultWinBtnList_00"})) result.detail = p;
        } else if (name.starts_with("L_Stamp_") && name.size() == 10) result.stamp = index(name);
        else if (name.starts_with("N_Target_") && name.size() == 11) result.milestone = index(name);
        else if (name == "L_ResultWinBtnList_00") result.detail_list = true;
        else if (name == "L_Prev_00" || name == "L_Next_00") result.arrow = name == "L_Next_00";
        else if ((name == "N_DialogL_00" || name == "N_DialogS_00") && ancestor(p, {"N_Get_00", "RootPane"})) result.award = true;
        else if (name == "L_KeywordL_00" || name == "L_KeywordR_00") result.keyword = name == "L_KeywordR_00";
        else if (name == "N_StampBase_00") result.fill_stamp = true;
        else if (name == "P_TitleBase_00" && read<std::array<float, 2>>(p + 0x50) == std::array{2200.f, 600.f}) result.title = true;
        else if (name == "N_BU_00") result.counter = true;
        else if (name == "P_BtmFrame_01") result.guide = true;
        else if (name == "L_ScrollBar_00") result.scroll = true;
        else if (name == "N_BgPattern_00") result.sky = true;
    }
    return depth ? std::optional{result} : std::nullopt;
}

inline void observe_detail(Details& item, U pane, const Branch& branch, std::string_view name,
                           const Picture& region, unsigned category) {
    const auto text = [&] { return Label{region, read_text(pane, region.bounds)}; };
    const auto slot = index(name);
    const auto tier_slot = std::max(branch.stamp, branch.milestone);
    auto* tier = tier_slot >= 0 && tier_slot < int(item.milestones.size()) ? &item.milestones[size_t(tier_slot)] : nullptr;
    if (name == "W_Card_00") item.card = region;
    else if (category) item.category = category;
    else if (name == "T_Title_00") item.title = text();
    else if (name == "P_TextBase_00") item.message = region;
    else if (name == "P_Nook_00") item.nook = region;
    else if (name.starts_with("T_Text_00")) {
        if (const auto body = native_dialogue::read_page(pane)) {
            item.description = *body;
            item.description_region = region;
        }
    } else if (name == "W_NumBase_00") item.progress = region;
    else if (name == "T_Number_00") item.count = text();
    else if (name == "T_Slash_00") item.slash = text();
    else if (name == "T_TargetNumber_00") item.target = text();
    else if (name == "W_ClearBase") item.ready = region;
    else if (name == "T_Clear_00") item.notice = text();
    else if (name == "T_Guide_00") item.claim = text();
    else if (name == "T_Icon_00") item.claim_icon = text();
    else if (name.starts_with("P_StampBase_") && slot >= 0 && slot < int(item.milestones.size())) item.milestones[size_t(slot)].slot = region;
    else if (name.starts_with("P_Flag_") && slot >= 0 && slot < int(item.milestones.size())) item.milestones[size_t(slot)].flag = region;
    else if (name.starts_with("P_Line_") && slot >= 0 && slot < int(item.links.size()) && !tier) item.links[size_t(slot)] = region;
    else if (tier) {
        if (name.starts_with("P_NumBase_")) tier->ring = region;
        else if (name.starts_with("P_Line_")) tier->link = region;
        else if (name.starts_with("T_TargetNum_")) tier->target = text();
        else if (name.starts_with("T_Date_")) tier->date = text();
        else if (name.starts_with("P_Stamp_") && slot >= 0) {
            const auto binding = texture_name(texture_info(pane));
            const auto asset = std::ranges::find(art::stamp_names, binding.view());
            if (asset != art::stamp_names.end()) tier->ink[unsigned(slot) % 2] = {{}, region, int(asset - art::stamp_names.begin())};
        }
    }
}

inline void observe_award(Award& award, U pane, const Branch& branch, std::string_view name, const Picture& region) {
    const auto text = [&] { return Label{region, read_text(pane, region.bounds)}; };
    if (name == "P_CaptureBase_00" || name == "P_CaptureBaseS_00") award.panel = region;
    else if (name == "T_GetTitle_00" || name == "T_GetTitle_02") award.heading = text();
    else if (name == "T_GetTitle_01") award.titles = text();
    else if (name == "T_Point_00") award.amount = text();
    else if (name == "P_DeviceIcon_00") award.profile = region;
    else if (name == "P_Flag_00") award.flag = region;
    else if (name == "P_Icon_00" && texture_name(texture_info(pane)).view() == "IconMilePict^s") award.icon = region;
    else if (name == "W_BaseL_00") award.action = region;
    else if (name == "P_Tail_00" || name == "P_Tail_01") award.tail = region;
    else if (name == "P_Body_00" || name == "P_Sit_00") {
        award.animal = region;
        award.pose = -1;
        const auto binding = texture_name(texture_info(pane));
        if (binding.view().starts_with("PointDialogAnim_") && binding.view().size() >= 19) {
            const char digit = binding.view()[17];
            if (digit >= '0' && digit <= '4') award.pose = digit - '0';
        }
    } else if (name.starts_with("P_Line_") && index(name) >= 0 && index(name) < int(award.lines.size())) {
        award.lines[size_t(index(name))] = region;
    } else if (name.starts_with("T_") && branch.keyword >= 0) award.keywords[size_t(branch.keyword)] = text();
}

template<class T, size_t Size>
T* entry(std::array<T, Size>& entries, U field) {
    const auto found = std::ranges::find_if(entries, [field](const T& candidate) { return candidate.part == field || !candidate.part; });
    if (found == entries.end()) return nullptr;
    found->part = field;
    return &*found;
}

inline void observe(U pane) {
    const auto frame = native_capture::frame();
    if (!pane || !observing(frame)) return;
    const auto field = pane_name(pane);
    const auto name = field.name();
    constexpr std::array<std::string_view, 13> categories{
        "W_Animal_00", "W_Bell_00", "W_Grass_00", "W_DIY_00", "W_Event_00", "W_Fish_00", "W_Tool_00",
        "W_Make_00", "W_MyDe_00", "W_Negative_00", "W_SmartPhone_00", "W_Cook_00", "W_Hotel_00"};
    const auto category = std::ranges::find(categories, name);
    const bool stamp = name.starts_with("P_Stamp_") || name.starts_with("P_StampBase_");
    constexpr std::string_view panes[]{
        "W_Card_00", "W_Card_01", "T_Title_00", "T_Title_00_JP", "P_Capture_00", "P_Capture_01", "P_Icon_00",
        "T_PointNum_00", "T_PointNum_01", "P_PointIcon_00", "P_PointIcon_01", "T_Num_00", "T_Num_01", "T_Num_02",
        "T_Num_03", "T_Num_04", "T_Num_05", "T_Num_06", "T_Num_07", "T_Slash_00", "T_Slash_01", "T_Slash_02",
        "T_Slash_03", "T_BonusNum_00", "T_BonusNum_01", "T_BonusNumUnit_00", "T_BonusNumUnit_01", "P_Bonus_00",
        "W_BaseL_00", "P_BtmFrame_01", "T_Guide_01", "P_Pattern_00", "P_Pattern_01", "P_Pattern_02", "P_TitleBase_00",
        "W_ScrollBar_00", "W_SlideButton_01", "W_Base_00", "P_Base_00", "P_TextBase_00", "P_Nook_00", "W_NumBase_00",
        "T_Number_00", "T_TargetNumber_00", "W_ClearBase", "T_Clear_00", "T_Guide_00", "T_Icon_00", "P_Arrow_00",
        "P_CaptureBase_00", "P_CaptureBaseS_00", "P_DeviceIcon_00", "P_Body_00", "P_Sit_00", "P_Tail_00",
        "P_Tail_01", "T_Point_00", "T_Keyword_00", "T_Word_00"};
    constexpr std::string_view detail_prefixes[]{"T_Text_00", "T_TargetNum_", "T_Date_", "P_Line_", "P_Flag_",
                                                  "P_NumBase_", "T_GetTitle_"};
    if (!stamp && category == categories.end() && std::ranges::find(panes, name) == std::end(panes) &&
        std::ranges::none_of(detail_prefixes, [name](auto prefix) { return name.starts_with(prefix); })) return;
    const auto region = picture(pane);
    if (!region) return;
    const auto path = branch(pane);
    if (!path) return;
    const bool ground = name == "P_TitleBase_00" && read<std::array<float, 2>>(pane + 0x50) == std::array{2200.f, 600.f};
    if (!path->card && !path->detail && !path->detail_list && !path->award && !path->daily && !path->mini &&
        !path->title && !path->counter && !path->guide &&
        !path->scroll && !path->sky && !ground && name != "P_BtmFrame_01") return;
    const auto text = [&] { return Label{*region, read_text(pane, region->bounds)}; };
    std::lock_guard lock(mutex);
    auto& page = pages[frame % pages.size()];
    if (page.frame > frame) return;
    if (page.frame != frame) page = Page{frame};
    if (path->award) observe_award(page.award, pane, *path, name, *region);
    else if (path->detail) {
        auto* detail = entry(page.details, path->detail);
        if (detail) observe_detail(*detail, pane, *path, name, *region,
                                  category == categories.end() ? 0 : unsigned(category - categories.begin()) + 1);
    } else if (path->detail_list && path->arrow >= 0 && name == "P_Arrow_00") page.arrows[size_t(path->arrow)] = *region;
    else if (path->detail_list && name == "P_Base_00" && pane_name(parent(pane)).name() == "L_ResultWinBtnList_00")
        page.detail_backdrop = *region;
    else if (path->card) {
        auto* card = entry(page.achievements, path->card);
        if (!card) return;
        if (name == "W_Card_00" || name == "W_Card_01") card->card = *region;
        else if (category != categories.end()) card->category = unsigned(category - categories.begin()) + 1;
        else if (name == "T_Title_00" || name == "T_Title_00_JP") card->title = text();
        else if (name.starts_with("P_Stamp_") && path->stamp >= 0 && path->stamp < int(card->stamps.size())) {
            const auto binding = texture_name(texture_info(pane));
            const auto art_name = std::ranges::find(art::stamp_names, binding.view());
            if (art_name != art::stamp_names.end()) {
                auto& mark = card->stamps[size_t(path->stamp)];
                mark.ink = *region;
                mark.art = int(art_name - art::stamp_names.begin());
            }
        } else if (name.starts_with("P_StampBase_") && path->fill_stamp) {
            const auto slot = index(name);
            if (slot >= 0 && slot < int(card->stamps.size())) card->stamps[size_t(slot)].blank = *region;
        }
    } else if (path->daily || path->mini) {
        auto* quest = path->daily ? entry(page.daily, path->daily) : entry(page.mini, path->mini);
        if (!quest) return;
        if (name == "P_Capture_00" || name == "P_Capture_01") quest->body = *region;
        else if (name == "P_Icon_00") {
            const auto info = texture_info(pane);
            const auto binding = texture_name(info);
            quest->icon = *region;
            quest->texture = native_menu_art::dynamic_icon(info);
            if (!quest->texture && binding.view().starts_with("DailyQuest"))
                quest->texture = native_scene::menu_icon::key(binding.view(), native_scene::menu_icon::Family::daily_quest);
        } else if (name == "T_PointNum_00" || name == "T_PointNum_01") quest->reward = text();
        else if (name == "P_PointIcon_00" || name == "P_PointIcon_01") quest->reward_icon = *region;
        else if (name == "T_Num_00" || name == "T_Num_03" || name == "T_Num_05" || name == "T_Num_07") quest->count = text();
        else if (name.starts_with("T_Num_")) quest->target = text();
        else if (name.starts_with("T_Slash_")) quest->slash = text();
        else if (name.starts_with("T_BonusNum_")) quest->bonus = text();
        else if (name.starts_with("T_BonusNumUnit_")) quest->bonus_unit = text();
        else if (name == "P_Bonus_00") quest->bonus_background = *region;
    } else if (path->counter) {
        if (name == "T_Num_00") page.balance = text();
        else if (name == "W_BaseL_00") page.counter = *region;
        else if (name == "P_Icon_00") {
            const auto binding = texture_name(texture_info(pane));
            if (binding.view() == "IconMileColor^w") page.counter_icon = *region;
        }
    } else if (path->title && name == "T_Title_00") {
        page.quest_title = text();
        if (const auto caption = native_dialogue::read_page(pane); caption && caption->size)
            page.selected_quest = native_dialogue::page_key(*caption);
    }
    else if (path->guide && name == "T_Guide_01") page.guide_label = text();
    else if (path->guide && name == "W_Base_00") page.guide = *region;
    else if (path->sky && name.starts_with("P_Pattern_") && index(name) >= 0 && index(name) < 3)
        page.clouds[size_t(index(name))] = *region;
    else if (path->scroll && name == "W_SlideButton_01") page.scroll = *region;
    else if (path->scroll && name == "W_ScrollBar_00") page.scrollbar = *region;
    else if (name == "P_BtmFrame_01") page.top = *region;
    else if (ground) page.quest_ground = *region;
}

struct Result {
    unsigned mode{}, cards{}, balance{}, titles{};
    int cursor_x = -1, cursor_y = -1;
    U selected_quest{};
    uint64_t detail_title{}, detail_body{};
    unsigned milestones{}, claimed{}, progress{}, target{}, award{};
    bool claimable{};
};

inline unsigned number(const Text& text) {
    unsigned value{};
    for (const auto c : text.view())
        if (c >= u'0' && c <= u'9' && value < 100000000) value = value * 10 + unsigned(c - u'0');
    return value;
}

inline uint64_t label_key(const Text& text) {
    native_dialogue::Page page;
    std::copy_n(text.units.begin(), text.size, page.text.begin());
    page.size = static_cast<uint16_t>(text.size);
    return page.size ? native_dialogue::page_key(page) : 0;
}

inline std::optional<Result> append(U frame, std::vector<NativeSceneLiveSprite>& sprites) {
    if (!observing(frame)) return {};
    Page page;
    {
        std::lock_guard lock(mutex);
        page = pages[frame % pages.size()];
    }
    if (page.frame != frame) return {};
    const auto result_count = std::ranges::count_if(page.achievements, [](const Achievement& card) { return bool(card.card); });
    const auto daily_count = std::ranges::count_if(page.daily, [](const Quest& quest) { return bool(quest.body); });
    const auto detail_count = std::ranges::count_if(page.details, [](const Details& card) { return bool(card.card); });
    const bool award = page.award.panel && page.award.heading.text.size;
    if (!result_count && !daily_count && !detail_count && !award) return {};
    constexpr Bounds full{0, 0, 1, 1}, white{1, 1, 1, 1}, cream{.997f, .975f, .885f, 1.f},
                     ink{.32f, .26f, .14f, 1.f};
    auto add = [&](uint32_t texture, const Bounds& rect, const Bounds& uv, const Bounds& color) {
        const Bounds clipped{std::max(rect[0], 0.f), std::max(rect[1], 0.f), std::min(rect[2], 1.f), std::min(rect[3], 1.f)};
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
    auto draw = [&](const Picture& piece, art::Cell cell, Bounds tint = {1, 1, 1, 1}) {
        if (!piece) return;
        tint[3] *= piece.alpha / 255.f;
        add(art::texture, piece.bounds, art::uv(cell), tint);
    };
    auto label = [&](const Label& item, float scale, Bounds color, bool left_aligned = false) {
        if (!item.text.size || !item.picture) return;
        const auto& r = item.picture.bounds;
        float advance = 0;
        for (const auto c : item.text.view()) advance += native_dialogue::find_glyph(c).box[4];
        if (advance <= 0) return;
        const auto width = (r[2] - r[0]) * 1280.f;
        scale = std::min(scale, width / advance);
        const auto left = left_aligned ? r[0] * 1280.f : (r[0] + r[2]) * 640.f - advance * scale * .5f;
        const auto base = (r[1] + r[3]) * 360.f + 10.f * scale;
        color[3] *= item.picture.alpha / 255.f;
        const auto start = sprites.size();
        native_dialogue::label_sprites(sprites, item.text.view(), left, left + advance * scale + 1.f, base, color, scale);
        sprites.erase(std::remove_if(sprites.begin() + start, sprites.end(), [](const auto& glyph) {
            return !std::ranges::all_of(glyph.rect, [](float v) { return v >= 0.f && v <= 1.f; });
        }), sprites.end());
    };
    auto capsule = [&](const Picture& piece, art::Cell left, art::Cell right, const Bounds& tint) {
        if (!piece) return;
        const auto& r = piece.bounds;
        const auto cap = std::min((r[2] - r[0]) * .49f, (r[3] - r[1]) * (720.f / 1280.f) * left.width / left.height);
        const art::Cell center{left.x + left.width - 2, left.y, 1, left.height};
        draw({{r[0], r[1], r[0] + cap, r[3]}, piece.alpha}, left, tint);
        draw({{r[0] + cap, r[1], r[2] - cap, r[3]}, piece.alpha}, center, tint);
        draw({{r[2] - cap, r[1], r[2], r[3]}, piece.alpha}, right, tint);
    };
    const auto draw_icon = [&](const Quest& quest) {
        if (quest.icon && quest.texture)
            add(quest.texture, quest.icon.bounds, full, {1, 1, 1, quest.icon.alpha / 255.f});
    };
    const auto draw_bonus = [&](const Quest& quest, bool small) {
        draw(quest.bonus_background, art::bonus, {.93f, .50f, .20f, 1.f});
        const auto color = small ? Bounds{.91f, .42f, .19f, 1.f} : white;
        label(quest.bonus_unit, .56f, color);
        label(quest.bonus, .64f, color);
    };
    auto card_paper = [&](const Picture& card, unsigned category) {
        if (!card) return;
        const auto& r = card.bounds;
        const float cap_x = std::min((r[2] - r[0]) * .25f, .018f);
        const float cap_y = std::min((r[3] - r[1]) * .25f, .032f);
        const std::array<float, 4> x{r[0], r[0] + cap_x, r[2] - cap_x, r[2]};
        const std::array<float, 4> y{r[1], r[1] + cap_y, r[3] - cap_y, r[3]};
        const auto lu = art::card_corner, ru = art::card_corner_right, ld = art::card_bottom, rd = art::card_bottom_right;
        const std::array cap{lu, art::Cell{lu.x + lu.width - 2, lu.y, 1, lu.height}, ru,
            art::Cell{lu.x, lu.y + lu.height - 2, lu.width, 1}, art::Cell{lu.x + lu.width - 2, lu.y + lu.height - 2, 1, 1},
            art::Cell{ru.x, ru.y + ru.height - 2, ru.width, 1}, ld, art::Cell{ld.x + ld.width - 2, ld.y, 1, ld.height}, rd};
        for (size_t row = 0; row < 3; ++row)
            for (size_t col = 0; col < 3; ++col)
                draw({{x[col], y[row], x[col + 1], y[row + 1]}, card.alpha}, cap[row * 3 + col]);
        constexpr std::array<Bounds, 14> palette{{{.79f, .81f, .91f, 1}, {.98f, .83f, .56f, 1},
            {.99f, .80f, .57f, 1}, {.82f, .90f, .58f, 1}, {.96f, .87f, .59f, 1}, {.98f, .80f, .69f, 1},
            {.62f, .87f, .86f, 1}, {.96f, .87f, .58f, 1}, {.82f, .83f, .96f, 1}, {.86f, .84f, .94f, 1},
            {.84f, .81f, .94f, 1}, {.81f, .86f, .95f, 1}, {.96f, .83f, .58f, 1}, {.97f, .80f, .73f, 1}}};
        draw({{r[0] + .006f, r[1] + .008f, r[2] - .006f, r[3] - .008f}, card.alpha}, art::paper, palette[category]);
    };
    auto grid_card = [&](const Achievement& item) {
        if (!item.card) return;
        card_paper(item.card, item.category);
        for (const auto& stamp : item.stamps) {
            draw(stamp.blank, art::stamp_base, cream);
            if (stamp.art >= 0) draw(stamp.ink, art::stamp(unsigned(stamp.art)), {.23f, .40f, .58f, .94f});
        }
        label(item.title, .73f, ink);
    };

    const auto description = [&](const Details& item) {
        if (!item.description_region || !item.description.size) return;
        const auto& r = item.description_region.bounds;
        const auto width = (r[2] - r[0]) * 1280.f;
        const auto visible = item.description.reveal.value_or(item.description.size);
        std::u16string_view text(item.description.text.data(), visible);
        float widest = 0, current = 0;
        for (const auto c : text) {
            if (c == u'\n') {
                widest = std::max(widest, current);
                current = 0;
            } else current += native_dialogue::find_glyph(c).box[4];
        }
        const auto scale = std::min(.92f, text.find(u'\n') != std::u16string_view::npos ?
            (width - 2.f) / std::max({widest, current, 1.f}) : .92f);
        if (scale <= 0) return;
        const auto line_step = 40.f * std::max(.72f, scale);
        std::array<std::u16string_view, 8> lines;
        size_t n = 0;
        while (!text.empty() && n != lines.size()) {
            size_t end = 0, space = 0;
            float advance = 0;
            for (; end < text.size() && text[end] != u'\n'; ++end) {
                if (text[end] == u' ') space = end;
                advance += scale * native_dialogue::find_glyph(text[end]).box[4];
                if (advance > width && end) {
                    if (space) end = space;
                    break;
                }
            }
            lines[n++] = text.substr(0, end);
            if (end < text.size() && (text[end] == u' ' || text[end] == u'\n')) ++end;
            if (!end) break;
            text.remove_prefix(end);
        }
        auto tint = ink;
        tint[3] *= item.description_region.alpha / 255.f;
        const auto start = sprites.size();
        float y = (r[1] + r[3]) * 360.f - (n ? n - 1 : 0) * line_step / 2.f + 9.f;
        for (size_t i = 0; i < n; ++i, y += line_step)
            native_dialogue::label_sprites(sprites, lines[i], r[0] * 1280.f, r[2] * 1280.f + 1.f, y, tint, scale);
        sprites.erase(std::remove_if(sprites.begin() + start, sprites.end(), [](const auto& glyph) {
            return !std::ranges::all_of(glyph.rect, [](float v) { return v >= 0.f && v <= 1.f; });
        }), sprites.end());
    };

    const auto draw_detail = [&](const Details& item) {
        if (!item.card) return;
        card_paper(item.card, item.category);
        const auto& r = item.card.bounds;
        if (item.category == 6) {
            for (unsigned row = 0; row < 8; ++row) {
                const float y = std::lerp(r[1], r[3], .22f + row * .093f);
                for (unsigned col = 0; col < 5; ++col) {
                    const float left = std::lerp(r[0], r[2], .020f + col * .19f);
                    const float right = std::lerp(r[0], r[2], .020f + (col + 1) * .19f);
                    draw({{left, y, right, y + .012f}, item.card.alpha}, art::detail_fish, {.91f, .99f, .80f, .33f});
                }
            }
        }
        draw(item.message, art::detail_message, {.91f, .99f, .89f, 1.f});
        draw(item.nook, art::detail_nook);
        label(item.title, 1.14f, ink);
        description(item);
        for (const auto& link : item.links) draw(link, art::detail_link, cream);
        constexpr Bounds accent{.14f, .62f, .60f, 1.f};
        for (const auto& milestone : item.milestones) {
            if (milestone.link && milestone.ring && item.progress) {
                const auto a = milestone.ring.bounds;
                const auto b = item.progress.bounds;
                for (unsigned dash = 0; dash < 8; ++dash) {
                    const float t = .15f + dash * .10f;
                    const float x = std::lerp((a[0] + a[2]) / 2.f, (b[0] + b[2]) / 2.f, t);
                    const float y = std::lerp((a[1] + a[3]) / 2.f, b[3] - .015f, t);
                    draw({{x - .0023f, y - .004f, x + .0023f, y + .004f}, milestone.link.alpha}, art::stamp_base, accent);
                }
            }
            draw(milestone.slot, art::stamp_base, cream);
            if (milestone.ring) {
                draw(milestone.ring, art::stamp_base, accent);
                auto inner = milestone.ring;
                const auto b = inner.bounds;
                inner.bounds = {std::lerp(b[0], b[2], .10f), std::lerp(b[1], b[3], .10f),
                                std::lerp(b[0], b[2], .90f), std::lerp(b[1], b[3], .90f)};
                draw(inner, art::stamp_base, cream);
            }
            constexpr std::array<Bounds, 2> stamp_tints{{{.98f, .73f, .17f, 1.f}, {.18f, .45f, .64f, 1.f}}};
            for (size_t i = 0; i < milestone.ink.size(); ++i) {
                const auto& stamp = milestone.ink[i];
                if (stamp.art >= 0) draw(stamp.ink, art::stamp(unsigned(stamp.art)), stamp_tints[i]);
            }
            draw(milestone.flag, art::detail_flag);
            label(milestone.target, .68f, accent);
            label(milestone.date, .66f, ink);
        }
        capsule(item.progress, art::counter_cap, art::counter_cap_right, accent);
        label(item.count, .92f, white);
        label(item.slash, .68f, white);
        label(item.target, .71f, white);
        capsule(item.ready, art::detail_ready, art::detail_ready_right, white);
        label(item.notice, 1.02f, white);
        label(item.claim, .82f, ink);
        namespace guide = native_scene::road_picker_atlas;
        if (item.claim_icon.picture && item.claim_icon.text.size == 1) {
            const auto icon = unsigned(item.claim_icon.text.units[0]) - unsigned(guide::first_guide_icon);
            if (icon < guide::guide_icons.size()) {
                const auto r = item.claim_icon.picture.bounds;
                const Bounds glyph{std::lerp(r[0], r[2], .16f), std::lerp(r[1], r[3], .16f),
                                   std::lerp(r[0], r[2], .84f), std::lerp(r[1], r[3], .84f)};
                add(atlas_texture, glyph, guide::uv(guide::guide_icons[icon]), {.45f, .38f, .31f, item.claim_icon.picture.alpha / 255.f});
            }
        }
    };

    const auto draw_award = [&](const Award& claim) {
        draw({full, claim.panel.alpha}, art::paper, {.29f, .32f, .51f, .51f});
        capsule(claim.panel, art::award_panel, art::award_panel_right, cream);
        for (const auto& line : claim.lines) draw(line, art::detail_link, {.52f, .56f, .45f, .66f});
        draw(claim.profile, art::award_profile);
        label(claim.heading, 1.14f, ink);
        label(claim.titles, .91f, ink);
        for (const auto& keyword : claim.keywords) label(keyword, .87f, ink);
        draw(claim.tail, art::award_tail);
        draw(claim.animal, claim.pose < 0 ? art::award_sit : art::award_run(unsigned(claim.pose)));
        draw(claim.flag, art::detail_flag);
        constexpr Bounds award_ink{.81f, .89f, 1.f, 1.f};
        capsule(claim.action, art::award_button, art::award_button_right, {.28f, .43f, .79f, 1.f});
        draw(claim.icon, art::reward_icon, award_ink);
        label(claim.amount, 1.54f, award_ink, true);
    };

    Result result{daily_count ? 1u : 0u, unsigned(daily_count ? daily_count : result_count)};
    auto alpha = uint8_t{};
    for (const auto& achievement : page.achievements) alpha = std::max(alpha, achievement.card.alpha);
    for (const auto& quest : page.daily) alpha = std::max(alpha, quest.body.alpha);
    draw({full, alpha}, art::paper, daily_count ? Bounds{.68f, .78f, .94f, 1.f} : Bounds{.76f, .81f, .95f, 1.f});
    if (detail_count) {
        const auto shade = page.detail_backdrop ? std::min(255u, unsigned(page.detail_backdrop.alpha) * 3 / 2) : 255u;
        draw({full, uint8_t(shade)}, art::paper, {.75f, .79f, .93f, 1.f});
        const Details* center = nullptr;
        const auto distance = [](const Details& detail) { return std::abs(detail.card.bounds[0] + detail.card.bounds[2] - 1.f); };
        for (const auto& item : page.details) {
            draw_detail(item);
            if (item.card && (!center || distance(item) < distance(*center))) center = &item;
        }
        for (unsigned i = 0; i < page.arrows.size(); ++i) {
            auto top = page.arrows[i], bottom = page.arrows[i];
            top.bounds[3] = bottom.bounds[1] = (top.bounds[1] + top.bounds[3]) * .5f;
            draw(top, i ? art::detail_arrow_mirror : art::detail_arrow, cream);
            draw(bottom, i ? art::detail_arrow_mirror_bottom : art::detail_arrow_bottom, cream);
        }
        result.mode = 2;
        result.cards = unsigned(detail_count);
        if (center) {
            result.detail_title = label_key(center->title.text);
            result.detail_body = center->description.size ? native_dialogue::page_key(center->description) : 0;
            result.progress = number(center->count.text);
            result.target = number(center->target.text);
            result.claimable = bool(center->ready) && center->notice.text.size;
            for (const auto& milestone : center->milestones) {
                result.milestones += bool(milestone.slot);
                result.claimed += milestone.date.text.size != 0;
            }
        }
    } else if (!daily_count) {
        for (const auto& achievement : page.achievements) {
            grid_card(achievement);
            if (achievement.card && achievement.title.text.size) ++result.titles;
        }
        draw(page.scrollbar, art::scroll_track, {.28f, .39f, .69f, .60f});
        draw(page.scroll, art::scroll, {.25f, .37f, .70f, 1.f});
        if (page.top) {
            const auto top_end = std::clamp(page.top.bounds[3], .12f, .23f);
            draw({{0, 0, 1, top_end - .02f}, page.top.alpha}, art::paper, cream);
            for (unsigned i = 0; i < 10; ++i) {
                const auto x = i / 10.f;
                draw({{x, top_end - .04f, x + .1f, top_end + .005f}, page.top.alpha}, art::bar, cream);
            }
        }
        for (const auto& quest : page.mini) {
            draw(quest.icon, art::gauge, cream);
            draw_icon(quest);
            draw_bonus(quest, true);
        }
        capsule(page.guide, art::counter_cap, art::counter_cap_right, cream);
        label(page.guide_label, .65f, ink);
    } else {
        for (size_t layer = 0; layer < page.clouds.size(); ++layer) {
            const auto& clouds = page.clouds[layer];
            if (!clouds) continue;
            const auto& r = clouds.bounds;
            const float tile = (r[2] - r[0]) * 400.f / 1920.f;
            for (unsigned i = 0; i < 5; ++i) {
                const auto x = r[0] + i * tile;
                draw({{x, r[1], std::min(r[2], x + tile), r[3]}, clouds.alpha},
                     layer == 1 ? art::quest_shadow : art::quest_pattern,
                     layer == 1 ? Bounds{.89f, .92f, 1.f, .75f} : white);
            }
        }
        if (page.quest_ground) draw(page.quest_ground, art::ground, {.82f, .91f, .53f, 1.f});
        else if (page.quest_title.picture)
            draw({{0, page.quest_title.picture.bounds[1] - .055f, 1, 1}, page.quest_title.picture.alpha}, art::paper,
                 {.81f, .89f, .50f, 1.f});
        for (const auto& quest : page.daily) {
            if (!quest.body) continue;
            capsule(quest.body, art::quest_cap, art::quest_cap_right, cream);
            draw(quest.icon, art::gauge, {.85f, .80f, .66f, .75f});
            draw_icon(quest);
            draw(quest.reward_icon, art::reward_icon, {.62f, .51f, .31f, 1.f});
            label(quest.reward, .88f, ink);
            label(quest.count, .8f, ink);
            label(quest.target, .62f, ink);
            label(quest.slash, .65f, ink);
            draw_bonus(quest, false);
        }
        label(page.quest_title, 1.12f, ink);
        result.selected_quest = page.selected_quest;
    }
    capsule(page.counter, art::counter_cap, art::counter_cap_right, {.33f, .52f, .83f, 1.f});
    draw(page.counter_icon, art::miles_icon);
    label(page.balance, .95f, white);
    result.balance = number(page.balance.text);
    if (award) {
        draw_award(page.award);
        result.mode = 3;
        result.award = number(page.award.amount.text);
    }
    Cursor cursor;
    {
        std::lock_guard lock(picker_mutex);
        cursor = cursors[frame % cursors.size()];
    }
    if (cursor.frame == frame && !cursor.conflict && (!detail_count || award)) {
        result.cursor_x = int(cursor.bounds[0] * 1280.f);
        result.cursor_y = int(cursor.bounds[1] * 720.f);
        add(native_road_picker::atlas_texture, cursor.bounds, native_scene::road_picker_atlas::uv(native_scene::road_picker_atlas::cursor),
            {1, 1, 1, cursor.alpha / 255.f});
    }
    append_labels(frame, 0, -1, sprites, [&](const Bounds& rect, const Bounds& uv, const Bounds& rgba) {
        add(native_road_picker::atlas_texture, rect, uv, rgba);
    });
    return result;
}

inline void report(U frame, const std::optional<Result>& miles) {
    if (miles) {
        std::fprintf(stderr, "native scene live Nook Miles: frame %llu mode %u cards %u balance %u cursor %d %d titles %u quest %016llx\n",
                     static_cast<unsigned long long>(frame), miles->mode, miles->cards, miles->balance,
                     miles->cursor_x, miles->cursor_y, miles->titles, static_cast<unsigned long long>(miles->selected_quest));
        if (miles->mode >= 2)
            std::fprintf(stderr, "native scene live Nook Miles detail: frame %llu mode %u title %016llx text %016llx milestones %u claimed %u progress %u target %u claimable %u reward %u balance %u\n",
                         static_cast<unsigned long long>(frame), miles->mode, static_cast<unsigned long long>(miles->detail_title),
                         static_cast<unsigned long long>(miles->detail_body), miles->milestones, miles->claimed,
                         miles->progress, miles->target, unsigned(miles->claimable), miles->award, miles->balance);
    }
}

}
