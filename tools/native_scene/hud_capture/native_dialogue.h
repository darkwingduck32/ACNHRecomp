#pragma once

#include "live_render.h"
#include "live_window.h"
#include "native_capture.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <mutex>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace native_dialogue {
using native_capture::U;
using NativeSceneLiveSpriteList = std::vector<NativeSceneLiveSprite>;
using Rect = std::array<float, 4>;

struct Glyph {
    char16_t code;
    Rect uv;
    std::array<float, 5> box;  // Left and top bearings, width, height, advance.
};
#include "live_dialogue_catalog.h"

inline bool observing(U frame) {
    static const bool enabled = [] {
        const char* setting = std::getenv("NX_NATIVE_SCENE_LIVE_DIALOGUE");
        return setting && std::string_view(setting) == "1";
    }();
    return enabled && native_capture::live::frame_window().contains(frame);
}

// All observers at the solved-pane hook see the same pane. Share its readable
// fields and ancestor identities only while that hook is running.
class SolvedPaneReads {
public:
    explicit SolvedPaneReads(U pane) : pane_(pane), previous_(active_) { active_ = this; }
    ~SolvedPaneReads() { active_ = previous_; }
    SolvedPaneReads(const SolvedPaneReads&) = delete;
    SolvedPaneReads& operator=(const SolvedPaneReads&) = delete;

    static bool copy(void* target, U address, size_t size) {
        return active_ && active_->copy_pane(target, address, size);
    }

    static U parent(U pane) {
        if (const auto* entry = active_ ? active_->identity(pane) : nullptr) return entry->parent;
        U result{};
        if (pane && !copy(&result, pane + parent_offset, sizeof(result)))
            native_capture::read_metadata(&result, pane + parent_offset, sizeof(result));
        return result;
    }

    static std::array<char, 25> name(U pane) {
        if (const auto* entry = active_ ? active_->identity(pane) : nullptr) return entry->name;
        std::array<char, 25> result{};
        if (pane && !copy(result.data(), pane + name_offset, result.size()))
            native_capture::read_metadata(result.data(), pane + name_offset, result.size());
        result.back() = 0;
        return result;
    }

private:
    static constexpr U parent_offset = 0x18, name_offset = 0xb0;
    using Span = std::array<uint8_t, name_offset - parent_offset + 25>;
    struct Identity {
        U pane{}, parent{};
        std::array<char, 25> name{};
    };

    bool copy_pane(void* target, U address, size_t size) {
        if (!pane_ || address < pane_) return false;
        const auto offset = address - pane_;
        if (offset < parent_offset || offset - parent_offset >= fields_.size() ||
            size > fields_.size() - (offset - parent_offset)) return false;
        if (!attempted_) {
            attempted_ = true;
            readable_ = native_capture::read_metadata(fields_.data(), pane_ + parent_offset, fields_.size());
        }
        if (!readable_) return false;
        std::memcpy(target, fields_.data() + offset - parent_offset, size);
        return true;
    }

    const Identity* identity(U pane) {
        if (!pane || pane == pane_) return nullptr;
        auto& entry = ancestors_[(pane >> 4) % ancestors_.size()];
        if (entry.pane == pane) return &entry;
        Span fields;
        if (!native_capture::read_metadata(fields.data(), pane + parent_offset, fields.size())) return nullptr;
        entry.pane = pane;
        std::memcpy(&entry.parent, fields.data(), sizeof(entry.parent));
        std::memcpy(entry.name.data(), fields.data() + name_offset - parent_offset, entry.name.size());
        entry.name.back() = 0;
        return &entry;
    }

    U pane_;
    SolvedPaneReads* previous_;
    Span fields_;
    bool attempted_{}, readable_{};
    std::array<Identity, 24> ancestors_{};
    static inline thread_local SolvedPaneReads* active_{};
};

template<class T>
T read(U address) {
    T value{};
    if (address && !SolvedPaneReads::copy(&value, address, sizeof(value)))
        native_capture::read_metadata(&value, address, sizeof(value));
    return value;
}

inline bool pane_is(U pane, std::string_view name) {
    const auto field = SolvedPaneReads::name(pane);
    return name == field.data();
}

inline U dialogue_root(U pane, std::span<const std::string_view> ancestors) {
    for (const auto name : ancestors) {
        if (!pane) return 0;
        pane = SolvedPaneReads::parent(pane);
        if (!pane_is(pane, name)) return 0;
    }
    return pane;
}

struct Page {
    std::array<char16_t, 256> text{};
#ifdef NX_RUNTIME_DIALOGUE_ATLAS
    std::array<bool, 256> highlight{};
#endif
    uint16_t size = 0;
    std::optional<uint16_t> reveal;
    bool operator==(const Page&) const = default;
};

inline uint64_t page_key(const Page& page) {
    uint64_t hash = 14695981039346656037ull;
    for (const char16_t code : std::u16string_view(page.text.data(), page.size))
        hash = (hash ^ uint64_t(code)) * 1099511628211ull;
    return hash;
}

inline std::optional<Page> decode(std::u16string_view source) {
    Page page;
#ifdef NX_RUNTIME_DIALOGUE_ATLAS
    bool highlight = false;
#endif
    if (source.size() > page.text.size()) return {};
    for (size_t i = 0; i < source.size();) {
        const auto code = source[i++];
        if (code == 0x0e) {
            if (source.size() - i < 3) return {};
            const auto group = source[i++], tag = source[i++], bytes = source[i++];
            if ((bytes & 1) || bytes / 2 > source.size() - i) return {};
            if (group == 199 && tag == 0) {
                if (bytes != 2 || page.reveal) return {};
                page.reveal = page.size;
            }
#ifdef NX_RUNTIME_DIALOGUE_ATLAS
            if (group == 0 && tag == 3 && bytes == 2) highlight = source[i] == 1;
#endif
            i += bytes / 2;
        } else if (code == 0x0f) {
            if (source.size() - i < 2) return {};
            i += 2;
        } else if (code >= 32 || code == '\n') {
            if (code >= 0xd800 && code <= 0xdbff && i < source.size() &&
                source[i] >= 0xdc00 && source[i] <= 0xdfff) ++i;
#ifdef NX_RUNTIME_DIALOGUE_ATLAS
            page.highlight[page.size] = highlight;
#endif
            page.text[page.size++] = (code >= 0xd800 && code <= 0xdfff) ? u'?' : code;
        }
    }
    return page;
}

inline std::optional<Page> read_page(U pane) {
    const auto size = read<uint16_t>(pane + 0x112);
    const auto string = read<U>(pane + 0xd8);
    std::array<char16_t, 256> units{};
    if (!size || size > units.size() || !string ||
        !native_capture::read_metadata(units.data(), string, size * sizeof(char16_t))) return {};
    if (read<uint16_t>(pane + 0x112) != size || read<U>(pane + 0xd8) != string) return {};
    const auto page = decode({units.data(), size});
    return page && page->size ? page : std::nullopt;
}

inline bool save_completion(U pane, U base) {
    if (!pane || nx::ld<U>(pane) != base + 0x4a875b8 || !nx::ld<uint8_t>(pane + 0x5a)) return false;
    const auto page = read_page(pane);
    if (!page) return false;
    uint64_t hash = 14695981039346656037ull;
    for (const auto code : std::u16string_view(page->text.data(), page->size)) {
        if ((code >= u'a' && code <= u'z') || (code >= u'A' && code <= u'Z'))
            hash = (hash ^ uint64_t(code | 0x20)) * 1099511628211ull;
    }
    // The letters in the US English SYS_CloseMenu save-completion message.
    return hash == 0x8fe9724b2797de01ull;
}

struct Sample {
    U frame = 0, root = 0;
    bool conflict = false, confirm = false;
    std::optional<Page> message, speaker;
    uint8_t opacity = 0;
};
inline std::mutex dialogue_mutex;
inline std::array<Sample, 4> samples;

inline void observe(U pane, U base) {
    const U frame = native_capture::frame();
    if (!pane || !observing(frame)) return;
    // The evaluator has just written this pane's flags and inherited opacity.
    const auto type = nx::ld<U>(pane);
    if (type != base + 0x4a875b8 && type != base + 0x4a8f128) return;
    const uint8_t opacity = nx::ld<uint8_t>(pane + 0x5a);
    if (!opacity) return;
    using namespace std::string_view_literals;
    const bool confirm = type == base + 0x4a8f128;
    const bool speaker = !confirm && pane_is(pane, "T_Name_00");
    U root = 0;
    if (confirm) {
        if (!pane_is(pane, "L_Abtn_00")) return;
        constexpr std::array path{"N_ChgHardShake_01"sv, "N_InHardShake_01"sv, "N_InOut_01"sv,
                                  "N_TypePos_00"sv, "RootPane"sv};
        root = dialogue_root(pane, path);
        if (!root) {
            constexpr std::array self_path{"N_InOut_00"sv, "RootPane"sv};
            root = dialogue_root(pane, self_path);
        }
    } else if (speaker) {
        constexpr std::array path{"N_Type_04"sv, "N_NameRotate_00"sv, "N_CaptureName_00"sv, "N_Name_00"sv,
                                  "N_NameOff_00"sv, "N_Region_00"sv, "N_TypeDAL_01"sv,
                                  "N_InOutName_00"sv, "N_TypePos_00"sv, "RootPane"sv};
        root = dialogue_root(pane, path);
    } else {
        const bool timed = pane_is(pane, "T_Msg_01");
        if (!timed && !pane_is(pane, "T_Msg_00")) return;
        const std::array path{timed ? "N_TypeTime_01"sv : "N_Type_01"sv, "N_ChgHardShake_01"sv,
                              "N_InHardShake_01"sv, "N_InOut_01"sv, "N_TypePos_00"sv, "RootPane"sv};
        root = dialogue_root(pane, path);
        if (!timed && !root) {
            constexpr std::array self_path{"N_InOut_00"sv, "RootPane"sv};
            root = dialogue_root(pane, self_path);
        }
    }
    if (!root) return;
    std::optional<Page> page;
    if (!confirm) {
        page = read_page(pane);
        if (!page) return;
    }
    std::lock_guard guard(dialogue_mutex);
    if (native_capture::frame() != frame) return;
    auto& sample = samples[frame % samples.size()];
    if (!sample.root || sample.frame != frame) sample = Sample{frame, root};
    if (sample.root != root) {
        sample.conflict = true;
    } else if (confirm) {
        sample.confirm = true;
    } else {
        auto& entry = speaker ? sample.speaker : sample.message;
        if (entry && *entry != *page) sample.conflict = true;
        entry = page;
        if (!speaker) sample.opacity = opacity;
    }
}

inline const Glyph& find_glyph(char16_t code) {
    if (code == u'\u00a0' || code == u'\u202f') code = u' ';
    const auto glyph = std::ranges::lower_bound(glyphs, code, {}, &Glyph::code);
    constexpr size_t fallback = u'?' - u' ';
    static_assert(glyphs[fallback].code == u'?');
    return glyph != glyphs.end() && glyph->code == code ? *glyph : glyphs[fallback];
}

inline void sprite(NativeSceneLiveSpriteList& sprites, Rect pixels, const Rect& uv, const Rect& color) {
    NativeSceneLiveSprite item{atlas_texture};
    for (size_t i = 0; i < 4; ++i) {
        item.rect[i] = pixels[i] / (i % 2 ? 720.f : 1280.f);
        item.uv[i] = uv[i];
        item.rgba[i] = color[i];
    }
    sprites.push_back(item);
}

inline void character(NativeSceneLiveSpriteList& sprites, const Glyph& glyph, float x, float baseline,
                      const Rect& color, float scale = 1.f) {
    const auto [left, top, width, height, advance] = glyph.box;
    if (width > 0 && height > 0)
        sprite(sprites, {x + left * scale, baseline + top * scale,
                         x + (left + width) * scale, baseline + (top + height) * scale}, glyph.uv, color);
}

inline void label_sprites(NativeSceneLiveSpriteList& sprites, std::u16string_view label,
                          float x, float right, float baseline, const Rect& color, float scale = 1.f) {
    for (const auto code : label) {
        if (code == u'\n') break;
        const auto& glyph = find_glyph(code);
        if (x + glyph.box[4] * scale >= right) break;
        character(sprites, glyph, x, baseline, color, scale);
        x += glyph.box[4] * scale;
    }
}

inline void message_sprites(NativeSceneLiveSpriteList& sprites, const Page& page, const Rect& color) {
#ifdef NX_RUNTIME_DIALOGUE_ATLAS
    constexpr float left = 282, right = 1002, line_spacing = 56;
    float x = left, baseline = 512;
#else
    constexpr float left = panel_pixels[0] + 26, right = panel_pixels[2] - 26;
    constexpr float line_spacing = 29;
    float x = left, baseline = panel_pixels[1] + 74;
#endif
    const size_t visible = page.reveal.value_or(page.size);
    std::array<const Glyph*, 256> prepared{};
    for (size_t i = 0; i < page.size; ++i) prepared[i] = &find_glyph(page.text[i]);
    for (size_t i = 0; i < visible && baseline < panel_pixels[3] - 7;) {
        if (page.text[i] == u'\n') {
            x = left;
            baseline += line_spacing;
            ++i;
            continue;
        }
        if (prepared[i]->code == u' ') {
            if (x > left) x += prepared[i]->box[4];
            ++i;
            continue;
        }
        // Measure the full word before drawing its revealed prefix.
        float width = 0;
        size_t end = i;
        while (end < page.size && page.text[end] != u'\n' && prepared[end]->code != u' ')
            width += prepared[end++]->box[4];
        if (x > left && x + width > right) {
            x = left;
            baseline += line_spacing;
        }
        for (; i < end && i < visible && baseline < panel_pixels[3] - 7; ++i) {
            const auto& glyph = *prepared[i];
            if (x + glyph.box[4] > right) {
                x = left;
                baseline += line_spacing;
                if (baseline >= panel_pixels[3] - 7) break;
            }
#ifdef NX_RUNTIME_DIALOGUE_ATLAS
            const Rect highlight{0, .71f, .84f, color[3]};
            character(sprites, glyph, x, baseline, page.highlight[i] ? highlight : color);
#else
            character(sprites, glyph, x, baseline, color);
#endif
            x += glyph.box[4];
        }
    }
}

inline void append(U frame, NativeSceneLiveSpriteList& sprites) {
    if (!observing(frame)) return;
    Sample sample;
    {
        std::lock_guard guard(dialogue_mutex);
        const auto& current = samples[frame % samples.size()];
        if (current.frame != frame || current.conflict || !current.message) return;
        sample = current;
    }
    const auto& body = *sample.message;
    const float alpha = float(sample.opacity) / 255.f;
#ifdef NX_RUNTIME_DIALOGUE_ATLAS
    sprite(sprites, panel_pixels, dialogue_panel_uv, {1, .973f, .888f, alpha});
    if (sample.confirm && !body.reveal) sprite(sprites, prompt_pixels, prompt_uv, {1, .57f, .02f, alpha});
    if (sample.speaker) {
        constexpr float scale = .72f;
        const std::u16string_view label(sample.speaker->text.data(), sample.speaker->size);
        float width = 0;
        for (const auto code : label) width += find_glyph(code).box[4] * scale;
        const auto right = std::clamp(256.f + width + 56.f, 370.f, 540.f);
        sprite(sprites, {240, 406, right, 469}, speaker_uv, {1, .96f, .55f, alpha});
        label_sprites(sprites, label, 271, right - 18, 448, {.93f, .56f, .08f, alpha}, scale);
    }
    message_sprites(sprites, body, {.46f, .40f, .30f, alpha});
#else
    const Rect ink{1, 1, 1, alpha};
    sprite(sprites, panel_pixels, panel_uv, ink);
    if (sample.confirm && !body.reveal) sprite(sprites, prompt_pixels, prompt_uv, ink);
    if (sample.speaker)
        label_sprites(sprites, {sample.speaker->text.data(), sample.speaker->size}, panel_pixels[0] + 26,
                      prompt_pixels[0] - 16, panel_pixels[1] + 32, {.62f, .91f, .83f, alpha});
    message_sprites(sprites, body, ink);
#endif
}

}  // namespace native_dialogue
