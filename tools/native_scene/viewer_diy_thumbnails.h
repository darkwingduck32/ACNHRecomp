#pragma once

#include "frame_stream.h"
#include "game_asset.h"
#include "hud_capture/diy_recipe_atlas.h"
#include "render.h"

#include <algorithm>
#include <chrono>
#include <future>
#include <iostream>
#include <unordered_map>

namespace native_scene {

class LiveDiyThumbnails {
public:
    explicit LiveDiyThumbnails(std::filesystem::path romfs) : romfs_(std::move(romfs)) {}

    void resolve(TypedSceneFrame& frame) {
        std::vector<uint32_t> visible;
        for (auto& sprite : frame.sprites) {
            if (!diy_recipe_atlas::is_thumbnail(sprite.texture)) continue;
            if (const auto found = slots_.find(sprite.texture); found != slots_.end()) {
                if (found->second) sprite.texture = *found->second;
            } else if (std::ranges::find(visible, sprite.texture) == visible.end()) {
                visible.push_back(sprite.texture);
            }
        }
        // A changed category replaces unscheduled work from the prior view.
        requested_ = std::move(visible);
        std::erase_if(frame.sprites, [](const auto& sprite) { return diy_recipe_atlas::is_thumbnail(sprite.texture); });
        schedule();
    }

    bool poll(OffscreenRenderer& renderer, size_t budget) {
        using namespace std::chrono_literals;
        for (auto& active : pending_) {
            if (!active) continue;
            if (active->image.valid()) {
                if (active->image.wait_for(0s) != std::future_status::ready) continue;
                active->decoded = active->image.get();
            }
            if (active->decoded && texture_storage_bytes(*active->decoded) > budget) continue;
            const auto id = active->id;
            auto image = std::move(active->decoded);
            active.reset();
            std::optional<uint32_t> slot;
            if (image) {
                try {
                    slot = renderer.register_texture(*image);
                    texture_limit_ = std::max(texture_limit_, size_t(*slot) + 1);
                    std::cout << "live DIY thumbnail registered key=" << id << " slot=" << *slot << '\n';
                } catch (const std::length_error& error) {
                    std::cerr << "live DIY thumbnail cache " << error.what() << '\n';
                }
            }
            slots_.emplace(id, slot);
            schedule();
            if (slot) return true;
        }
        return false;
    }

    size_t texture_limit() const { return texture_limit_; }

private:
    using Archives = std::unordered_map<uint32_t, std::string>;
    struct Pending {
        uint32_t id;
        std::future<std::optional<Texture>> image;
        std::optional<Texture> decoded;
    };

    static Archives index(const std::filesystem::path& romfs) {
        using diy_recipe_atlas::Thumbnail;
        constexpr std::array families{
            std::pair<std::string_view, Thumbnail>{"Layout_DIYRecipeIcon_", Thumbnail::recipe},
            std::pair<std::string_view, Thumbnail>{"Layout_CookingIcon_", Thumbnail::cooking},
            std::pair<std::string_view, Thumbnail>{"Layout_MenuIcon_", Thumbnail::material},
            std::pair<std::string_view, Thumbnail>{"Layout_GardeningIcon_", Thumbnail::material},
        };
        constexpr std::string_view suffix = ".Nin_NX_NVN.zs";
        Archives result;
        for (const auto& file : std::filesystem::directory_iterator(romfs / "Model")) {
            auto archive = file.path().filename().string();
            if (!std::string_view(archive).ends_with(suffix)) continue;
            archive.resize(archive.size() - suffix.size());
            const auto family = std::ranges::find_if(families, [&](const auto& pair) {
                return std::string_view(archive).starts_with(pair.first);
            });
            if (family == families.end()) continue;
            const auto name = std::string_view(archive).substr(family->first.size());
            const auto id = diy_recipe_atlas::thumbnail_key(name, family->second);
            const auto [prior, inserted] = result.try_emplace(id, archive);
            if (inserted || prior->second.empty()) continue;
            const auto old = std::string_view(prior->second);
            const auto old_family = std::ranges::find_if(families, [&](const auto& pair) { return old.starts_with(pair.first); });
            if (name != old.substr(old_family->first.size())) prior->second.clear();
            else if (family < old_family) prior->second = std::move(archive);
        }
        return result;
    }

    void schedule() {
        if (requested_.empty()) return;
        if (!archives_.valid()) {
            archives_ = std::async(std::launch::async, [romfs = romfs_] { return index(romfs); }).share();
        }
        for (auto& active : pending_) {
            if (active) continue;
            const auto next = std::ranges::find_if(requested_, [&](uint32_t id) {
                return !slots_.contains(id) && std::ranges::none_of(pending_, [&](const auto& other) {
                    return other && other->id == id;
                });
            });
            if (next == requested_.end()) break;
            active = Pending{*next, std::async(std::launch::async, [id = *next, romfs = romfs_, archives = archives_] {
                try {
                    const auto& index = archives.get();
                    const auto found = index.find(id);
                    if (found != index.end() && !found->second.empty())
                        return std::optional{read_diy_recipe_thumbnail(romfs, found->second)};
                } catch (const std::exception& error) {
                    std::cerr << "live DIY thumbnail unavailable " << id << ' ' << error.what() << '\n';
                }
                return std::optional<Texture>{};
            })};
        }
    }

    std::filesystem::path romfs_;
    std::unordered_map<uint32_t, std::optional<uint32_t>> slots_;
    std::shared_future<Archives> archives_;
    std::vector<uint32_t> requested_;
    std::array<std::optional<Pending>, 2> pending_;
    size_t texture_limit_{};
};
}
