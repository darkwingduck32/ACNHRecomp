#pragma once

#include "live_assets_channel.h"
#include "render.h"
#include "viewer_playback.h"

#include <condition_variable>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <mutex>
#include <thread>

namespace native_scene {

class LiveFurniture {
public:
    LiveFurniture(std::wstring_view channel, std::filesystem::path romfs, std::filesystem::path cache,
                  std::filesystem::path python, std::filesystem::path untiler)
        : registry_(channel, false), romfs_(std::move(romfs)), cache_(std::move(cache)),
          python_(std::move(python)), untiler_(std::move(untiler)),
          worker_([this](std::stop_token stop) { decode(stop); }) {}

    void poll(OffscreenRenderer& renderer, std::vector<MeshUse>& meshes) {
        const auto count = registry_.size();
        if (requests_ < count) {
            std::lock_guard lock(mutex_);
            while (requests_ < count) {
                const auto request = registry_.at(requests_);
                queue_.push_back({requests_, request, {}});
                ++requests_;
            }
            changed_.notify_one();
        }
        Result result;
        {
            std::lock_guard lock(mutex_);
            if (ready_.empty()) return;
            result = std::move(ready_.front());
            ready_.pop_front();
            changed_.notify_one();
        }
        if (!result.scene) return;
        uint32_t first = 0;
        try {
            first = renderer.register_rigid_asset(*result.scene);
        } catch (const std::length_error& error) {
            std::cerr << "live asset unavailable " << asset_channel::Asset::name(result.asset.model)
                      << " " << error.what() << std::endl;
            return;
        }
        if (first != meshes.size()) throw std::logic_error("live furniture mesh IDs are misaligned");
        const auto uses = mesh_uses(result.scene->meshes);
        meshes.insert(meshes.end(), uses.begin(), uses.end());
        resident_[result.index] = {first, static_cast<uint32_t>(uses.size())};
        std::cout << "live asset uploaded " << asset_channel::Asset::name(result.asset.model)
                  << " id=" << result.index << " meshes=" << uses.size() << std::endl;
    }

    void resolve(TypedSceneFrame& frame) {
        const auto references = std::ranges::count_if(frame.instances, [](const auto& item) {
            return item.mesh & asset_channel::dynamic_bit;
        });
        if (!references) return;
        size_t remaining = NATIVE_SCENE_LIVE_MAX_INSTANCES - (frame.instances.size() - references);
        instances_.clear();
        palettes_.clear();
        foliage_.clear();
        for (size_t index = 0; index < frame.instances.size(); ++index) {
            auto item = frame.instances[index];
            const auto palette = frame.palette_offsets.empty() ? UINT32_MAX : frame.palette_offsets[index];
            const auto foliage = frame.foliage_v.empty() ? no_foliage : frame.foliage_v[index];
            if (!(item.mesh & asset_channel::dynamic_bit)) {
                instances_.push_back(item);
                palettes_.push_back(palette);
                foliage_.push_back(foliage);
                continue;
            }
            const auto id = item.mesh & ~asset_channel::dynamic_bit;
            if (id >= asset_channel::capacity || palette != UINT32_MAX || foliage != no_foliage)
                throw std::invalid_argument("invalid live furniture instance");
            const auto [first, count] = resident_[id];
            if (!count || count > remaining) continue;
            remaining -= count;
            if (!last_placement_[id] || frame.id > last_placement_[id] + 30) {
                std::cout << "live asset " << (last_placement_[id] ? "reused" : "placed") << " id=" << id
                          << " frame=" << frame.id << std::endl;
            }
            last_placement_[id] = frame.id;
            for (uint32_t offset = 0; offset < count; ++offset) {
                item.mesh = first + offset;
                instances_.push_back(item);
                palettes_.push_back(UINT32_MAX);
                foliage_.push_back(no_foliage);
            }
        }
        instances_.swap(frame.instances);
        if (!frame.palette_offsets.empty()) palettes_.swap(frame.palette_offsets);
        if (!frame.foliage_v.empty()) foliage_.swap(frame.foliage_v);
    }

private:
    struct Result {
        uint32_t index{};
        asset_channel::Asset asset;
        std::optional<Scene> scene;
    };
    struct Range { uint32_t first{}, count{}; };

    Scene fetch(const Result& request, std::stop_token stop) const {
        namespace fs = std::filesystem;
        using asset_channel::Asset;
        fs::create_directories(cache_);
        const auto result = cache_ / (L"job-" + std::to_wstring(GetCurrentProcessId()) + L"-" +
                                      std::to_wstring(request.index) + L".txt");
        struct Cleanup {
            fs::path path;
            ~Cleanup() { std::error_code error; fs::remove(path, error); }
        } cleanup{result};
        const auto text = [](const auto& field) {
            const auto name = Asset::name(field);
            return name.empty() ? std::wstring(L"-") : std::wstring(name.begin(), name.end());
        };
        std::wstring command = L"\"" + python_.wstring() + L"\" -m tools.native_scene.stream_furniture";
        const auto path = [&](std::wstring_view flag, const fs::path& value) {
            command += L" " + std::wstring(flag) + L" \"" + value.wstring() + L"\"";
        };
        path(L"--romfs", romfs_);
        path(L"--untiler", untiler_);
        path(L"--cache", cache_);
        path(L"--result", result);
        const auto& asset = request.asset;
        command += L" " + text(asset.archive) + L" " + text(asset.model) + L" " + text(asset.body) +
                   L" " + text(asset.fabric) + L" " + std::to_wstring(asset.bone_count) +
                   L" " + std::to_wstring(asset.body_digest) + L" " + std::to_wstring(asset.fabric_digest);
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        startup.dwFlags = STARTF_USESTDHANDLES;
        startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
        startup.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
        startup.hStdError = GetStdHandle(STD_ERROR_HANDLE);
        PROCESS_INFORMATION process{};
        if (!CreateProcessW(python_.c_str(), command.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW,
                            nullptr, nullptr, &startup, &process))
            throw std::runtime_error("could not launch the furniture decoder");
        win32_channel::Handle child(process.hProcess), thread(process.hThread);
        const auto deadline = GetTickCount64() + 45000;
        DWORD status = WAIT_TIMEOUT;
        while (!stop.stop_requested() && GetTickCount64() < deadline && status == WAIT_TIMEOUT)
            status = WaitForSingleObject(child.get(), 100);
        if (status != WAIT_OBJECT_0) {
            TerminateProcess(child.get(), 1);
            WaitForSingleObject(child.get(), 5000);
            throw std::runtime_error("furniture decode cancelled or timed out");
        }
        DWORD exit_code{};
        if (!GetExitCodeProcess(child.get(), &exit_code) || exit_code)
            throw std::runtime_error("furniture decoder rejected the asset");
        std::ifstream input(result);
        std::string digest;
        if (!(input >> digest) || !frame_stream::valid_digest(digest))
            throw std::runtime_error("furniture decoder did not return a cache key");
        return load_snapshot(cache_ / (digest + ".nxs"));
    }

    void decode(std::stop_token stop) {
        while (!stop.stop_requested()) {
            Result result;
            {
                std::unique_lock lock(mutex_);
                if (!changed_.wait(lock, stop, [&] { return !queue_.empty(); })) return;
                result = std::move(queue_.front());
                queue_.pop_front();
            }
            try {
                result.scene.emplace(fetch(result, stop));
            } catch (const std::exception& error) {
                std::cerr << "live asset unavailable " << asset_channel::Asset::name(result.asset.model)
                          << " " << error.what() << std::endl;
            }
            std::unique_lock lock(mutex_);
            if (!changed_.wait(lock, stop, [&] { return ready_.size() < 2; })) return;
            ready_.push_back(std::move(result));
        }
    }

    asset_channel::Registry registry_;
    std::filesystem::path romfs_, cache_, python_, untiler_;
    std::mutex mutex_;
    std::condition_variable_any changed_;
    std::deque<Result> queue_, ready_;
    uint32_t requests_{};
    std::array<Range, asset_channel::capacity> resident_{};
    std::array<uint64_t, asset_channel::capacity> last_placement_{};
    std::vector<NativeSceneLiveInstance> instances_;
    std::vector<uint32_t> palettes_;
    std::vector<float> foliage_;
    std::jthread worker_;
};

}  // namespace native_scene
