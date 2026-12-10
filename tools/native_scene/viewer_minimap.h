#pragma once

#include "asset_decoder_process.h"
#include "island_layout_channel.h"
#include "render.h"
#include "frame_stream.h"

#include <condition_variable>
#include <fstream>
#include <iostream>
#include <map>
#include <mutex>
#include <thread>

namespace native_scene {

class LiveMinimap {
public:
    LiveMinimap(std::wstring_view channel, const std::array<std::filesystem::path, 4>& paths)
        : mailbox_(channel, false), romfs_(paths[0]), cache_(paths[1]), python_(paths[2]), untiler_(paths[3]),
          worker_([this](std::stop_token stop) { decode(stop); }) {}

    void poll(OffscreenRenderer& renderer) {
        if (auto update = mailbox_.updated(requested_)) {
            requested_ = update->revision;
            {
                std::lock_guard lock(mutex_);
                pending_ = std::move(update);
            }
            changed_.notify_one();
        }
        std::optional<Atlas> ready;
        {
            std::lock_guard lock(mutex_);
            ready = std::exchange(ready_, std::nullopt);
        }
        if (!ready || ready->revision != requested_) return;
        const auto match = uploaded_.find(ready->key);
        if (match != uploaded_.end()) {
            texture_ = match->second;
        } else {
            try {
                texture_ = renderer.register_texture(ready->texture);
            } catch (const std::length_error& error) {
                std::cerr << "live minimap unavailable " << error.what() << std::endl;
                return;
            }
            uploaded_.emplace(ready->key, texture_);
        }
        texture_limit_ = std::max(texture_limit_, size_t(texture_) + 1);
        presented_revision_ = ready->revision;
        std::cout << "live minimap registered revision=" << ready->revision << " texture=" << texture_ << std::endl;
    }

    void resolve(TypedSceneFrame& frame) {
        std::erase_if(frame.sprites, [&](const auto& sprite) {
            return (sprite.texture & asset_channel::dynamic_bit) &&
                   ((sprite.texture & ~asset_channel::dynamic_bit) != presented_revision_ || !presented_revision_);
        });
        for (auto& sprite : frame.sprites) {
            if (!(sprite.texture & asset_channel::dynamic_bit)) continue;
            sprite.texture = texture_;
            if (traced_revision_ != presented_revision_) {
                std::cout << "live minimap placed revision=" << presented_revision_ << " frame=" << frame.id << std::endl;
                traced_revision_ = presented_revision_;
            }
        }
    }

    std::size_t texture_limit() const noexcept { return texture_limit_; }

private:
    struct Atlas {
        uint32_t revision;
        std::string key;
        Texture texture;
    };

    Atlas fetch(const island_layout::Update& update, std::stop_token stop) const {
        namespace fs = std::filesystem;
        fs::create_directories(cache_);
        const auto job = cache_ / (L"layout-job-" + std::to_wstring(GetCurrentProcessId()) +
                                   L"-" + std::to_wstring(update.revision));
        const auto source = fs::path(job).replace_extension(L".bin");
        const auto result = fs::path(job).replace_extension(L".txt");
        struct Cleanup {
            fs::path source, result;
            ~Cleanup() {
                std::error_code error;
                fs::remove(source, error);
                fs::remove(result, error);
            }
        } cleanup{source, result};
        {
            std::ofstream out(source, std::ios::binary | std::ios::trunc);
            const auto& layout = update.layout;
            if (!out.write(reinterpret_cast<const char*>(layout.tiles.data()), sizeof(layout.tiles)) ||
                !out.write(reinterpret_cast<const char*>(layout.acres.data()), sizeof(layout.acres)))
                throw std::runtime_error("could not pass live island data to the map decoder");
        }
        std::wstring command = L"\"" + python_.wstring() + L"\" -m tools.native_scene.stream_minimap";
        const auto path = [&](std::wstring_view flag, const fs::path& value) {
            command += L" " + std::wstring(flag) + L" \"" + value.wstring() + L"\"";
        };
        path(L"--romfs", romfs_);
        path(L"--untiler", untiler_);
        path(L"--cache", cache_);
        path(L"--input", source);
        path(L"--result", result);
        run_asset_decoder(python_, std::move(command), stop);
        std::ifstream response(result);
        std::string key;
        if (!(response >> key) || !frame_stream::valid_digest(key))
            throw std::runtime_error("minimap decoder did not return a cache key");
        auto snapshot = load_snapshot(cache_ / ("map-" + key + ".nxs"));
        if (snapshot.textures.size() != 1) throw std::invalid_argument("invalid cached minimap texture");
        return {update.revision, std::move(key), std::move(snapshot.textures.front())};
    }

    void decode(std::stop_token stop) {
        while (!stop.stop_requested()) {
            std::optional<island_layout::Update> next;
            {
                std::unique_lock lock(mutex_);
                if (!changed_.wait(lock, stop, [&] { return pending_.has_value(); })) return;
                next = std::exchange(pending_, std::nullopt);
            }
            try {
                auto atlas = fetch(*next, stop);
                std::lock_guard lock(mutex_);
                ready_ = std::move(atlas);
            } catch (const std::exception& error) {
                std::cerr << "live minimap unavailable " << error.what() << std::endl;
            }
        }
    }

    island_layout::Mailbox mailbox_;
    std::filesystem::path romfs_, cache_, python_, untiler_;
    std::mutex mutex_;
    std::condition_variable_any changed_;
    std::optional<island_layout::Update> pending_;
    std::optional<Atlas> ready_;
    std::map<std::string, uint32_t> uploaded_;
    uint32_t requested_{}, texture_{}, presented_revision_{}, traced_revision_{};
    size_t texture_limit_{};
    std::jthread worker_;
};

}  // namespace native_scene
