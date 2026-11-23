#pragma once
#include <cstdint>
#include <map>
#include <set>

namespace nx::nvn {

// Keep pool order for flushes and address lookups. Texture finalization
// visits only pools that registered the guest, including older registrations.
class PoolTextures {
    std::map<uint64_t, std::set<uint64_t>> by_pool_;
    std::multimap<uint64_t, uint64_t> by_texture_;

public:
    const auto& pools() const { return by_pool_; }

    void insert(uint64_t pool, uint64_t guest) {
        if (by_pool_[pool].insert(guest).second) by_texture_.emplace(guest, pool);
    }

    void remove(uint64_t guest, uint64_t replacement = 0) {
        if (replacement == guest && replacement) return;
        auto row = by_texture_.lower_bound(guest);
        while (row != by_texture_.end() && row->first == guest) {
            const uint64_t pool = row->second;
            row = by_texture_.erase(row);
            auto entry = by_pool_.find(pool);
            entry->second.erase(guest);
            if (replacement) insert(pool, replacement);
            else if (entry->second.empty()) by_pool_.erase(entry);
        }
    }
};

}  // namespace nx::nvn
