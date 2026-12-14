#pragma once

#include <array>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <utility>
#include <vector>

namespace native_ao {

struct Node {
    uint64_t manager, address;

    auto operator<=>(const Node&) const = default;
};

using Model = std::array<uint32_t, 12>;

class SourceRoster {
public:
    void remember(Node node, const Model& model) {
        const auto [entry, added] = source_.try_emplace(node, model);
        if (!added && entry->second != model) rejected_ = true;
    }

    const Model* accept(Node node) {
        const auto entry = source_.find(node);
        if (entry == source_.end()) return nullptr;
        if (!selected_.insert(node).second || !matrices_.insert(entry->second).second) {
            rejected_ = true;
            return nullptr;
        }
        accepted_.push_back(entry->second);
        return &entry->second;
    }

    std::optional<std::vector<Model>> seal() const {
        if (rejected_ || accepted_.empty()) return std::nullopt;
        return accepted_;
    }

private:
    std::map<Node, Model> source_;
    std::set<Node> selected_;
    std::set<Model> matrices_;
    std::vector<Model> accepted_;
    bool rejected_ = false;
};

class DrawOrder {
public:
    explicit DrawOrder(std::vector<Model> accepted) : accepted_(std::move(accepted)) {}

    const Model* match(const Model& observed) {
        if (rejected_ || !remaining()) return nullptr;
        if (accepted_[next_] != observed) {
            reject();
            return nullptr;
        }
        return &accepted_[next_++];
    }

    void reject() { rejected_ = true; }
    void consume_validated_span() { next_ = accepted_.size(); }
    std::size_t remaining() const { return accepted_.size() - next_; }
    std::span<const Model> models() const { return accepted_; }

private:
    std::vector<Model> accepted_;
    std::size_t next_ = 0;
    bool rejected_ = false;
};

struct PairWitness {
    uint64_t child;
    Model placement;
};

struct SpanPlan {
    size_t last;
    uint64_t child;
};

struct RecordedIdentity {
    uint64_t frame, child, epoch, fingerprint;

    bool operator==(const RecordedIdentity&) const = default;
};

inline constexpr size_t max_recorded_members = 4096;

inline bool can_extend_recorded(const RecordedIdentity& previous, const RecordedIdentity& next,
                                size_t members, bool boundary) {
    return !boundary && members && members < max_recorded_members && previous == next;
}

inline std::optional<SpanPlan> plan_span(size_t first, size_t command_count, std::span<const Model> models,
                                        const auto& read_pair) {
    if (models.size() < 2 || first >= command_count || models.size() > (command_count - first) / 2)
        return std::nullopt;
    uint64_t child = 0;
    for (size_t i = 0; i < models.size(); ++i) {
        const auto pair = read_pair(first + i * 2);
        if (!pair || !pair->child || (child && pair->child != child) || pair->placement != models[i])
            return std::nullopt;
        child = pair->child;
    }
    return SpanPlan{first + models.size() * 2 - 1, child};
}

}  // namespace native_ao
