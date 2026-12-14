#include "source_roster.h"

#include <iostream>

int main() {
    using namespace native_ao;
    const Node first{11, 100}, second{11, 156}, unknown{12, 100};
    Model a{}, b{};
    a[3] = 10;
    b[3] = 20;

    SourceRoster roster;
    roster.remember(second, b);
    roster.remember(first, a);
    roster.accept(unknown);
    roster.accept(first);
    roster.accept(second);
    const auto accepted = roster.seal();
    if (!accepted || *accepted != std::vector{a, b}) {
        std::cerr << "the source roster must preserve known selector order\n";
        return 1;
    }

    DrawOrder issued(*accepted);
    if (!issued.match(a) || issued.remaining() != 1 || !issued.match(b) || issued.remaining() || issued.match(a)) {
        std::cerr << "the draw guard must admit each source placement once\n";
        return 2;
    }
    DrawOrder reordered(*accepted);
    if (reordered.match(b) || reordered.match(a)) {
        std::cerr << "a mismatch must keep the rest of this frame on stock draws\n";
        return 3;
    }

    SourceRoster conflicting;
    conflicting.remember(first, a);
    conflicting.remember(first, b);
    conflicting.accept(first);
    if (conflicting.seal()) {
        std::cerr << "a conflicting author must reject the frame\n";
        return 4;
    }
    SourceRoster repeated;
    repeated.remember(first, a);
    repeated.accept(first);
    repeated.accept(first);
    if (repeated.seal()) {
        std::cerr << "a repeated selector node must reject the frame\n";
        return 5;
    }

    constexpr size_t first_bind = 12;
    const auto original = [&](size_t ordinal) -> std::optional<PairWitness> {
        if (ordinal == 12) return PairWitness{29, a};
        if (ordinal == 14) return PairWitness{29, b};
        return std::nullopt;
    };
    const auto span = plan_span(first_bind, 23, *accepted, original);
    if (!span || span->last != 15 || span->child != 29) {
        std::cerr << "two verified bind/call pairs must replace precisely four physical commands\n";
        return 6;
    }
    const auto may_change_child = [&](size_t ordinal) -> std::optional<PairWitness> {
        if (ordinal == 14) return PairWitness{30, b};
        return original(ordinal);
    };
    const auto may_change_model = [&](size_t ordinal) -> std::optional<PairWitness> {
        if (ordinal == 14) return PairWitness{29, a};
        return original(ordinal);
    };
    if (plan_span(first_bind, 23, *accepted, may_change_child) ||
            plan_span(first_bind, 23, *accepted, may_change_model) || plan_span(first_bind, 15, *accepted, original)) {
        std::cerr << "an unexpected child, model, or missing command must keep the original whole span\n";
        return 7;
    }

    const RecordedIdentity recorded{1380, 29, 40, 51};
    if (!can_extend_recorded(recorded, recorded, 579, false) ||
            can_extend_recorded(recorded, {1381, 29, 40, 51}, 579, false) ||
            can_extend_recorded(recorded, {1380, 29, 41, 51}, 579, false) ||
            can_extend_recorded(recorded, {1380, 29, 40, 52}, 579, false) ||
            can_extend_recorded(recorded, recorded, 579, true) ||
            can_extend_recorded(recorded, recorded, 4096, false)) {
        std::cerr << "span extension must preserve exact frame, incarnation, and recording boundaries\n";
        return 8;
    }
}
