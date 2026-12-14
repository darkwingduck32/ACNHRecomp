#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <set>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace native_scene {

// Queued work follows the latest view. Already running archive reads complete.
class LiveManifestQueue {
public:
    bool empty() const { return pending_.empty(); }
    bool required(uint32_t id) const { return near_.contains(id); }
    bool approaching(uint32_t id) const { return approaching_.contains(id); }
    bool has_work(bool background) const {
        return background ? !empty() : std::ranges::any_of(pending_, [&](uint32_t id) { return required(id); });
    }

    void update(std::span<const uint32_t> added, std::set<uint32_t> visible_ids,
                std::set<uint32_t> approaching_ids = {}) {
        pending_.insert(pending_.end(), added.begin(), added.end());
        near_ = std::move(visible_ids);
        approaching_ = std::move(approaching_ids);
    }

    template<class Archive>
    std::vector<uint32_t> take(Archive archive, bool background = true) {
        auto end = pending_.begin();
        if (!near_.empty())
            end = std::stable_partition(pending_.begin(), pending_.end(), [&](auto id) { return near_.contains(id); });
        if (end == pending_.begin() && background) {
            // Match the existing decoder's three parallel archive workers.
            // Keep all sections in each selected archive together.
            std::array<std::string_view, 3> groups{};
            size_t count = 0;
            const bool has_approach = std::ranges::any_of(pending_, [&](auto id) { return approaching(id); });
            for (const auto id : pending_) {
                if (has_approach && !approaching(id)) continue;
                const auto group = archive(id);
                const auto found = std::find(groups.begin(), groups.begin() + count, group);
                if (found != groups.begin() + count) continue;
                groups[count++] = group;
                if (count == groups.size()) break;
            }
            const std::span selected(groups.data(), count);
            end = std::stable_partition(pending_.begin(), pending_.end(), [&](auto id) {
                return std::ranges::find(selected, archive(id)) != selected.end();
            });
        }
        std::vector<uint32_t> result(pending_.begin(), end);
        pending_.erase(pending_.begin(), end);
        return result;
    }

    template<class Queue, class Id>
    void prioritize_ready(Queue& ready, Id id) const {
        if (!near_.empty())
            std::stable_partition(ready.begin(), ready.end(), [&](const auto& item) { return near_.contains(id(item)); });
    }

private:
    std::vector<uint32_t> pending_;
    std::set<uint32_t> near_, approaching_;
};

}  // namespace native_scene
