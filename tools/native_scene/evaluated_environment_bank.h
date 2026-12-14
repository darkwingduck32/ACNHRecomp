#pragma once

#include <array>
#include <cstdint>
#include <optional>

namespace native_scene {

struct EvaluatedEnvironmentBank {
    uint32_t count;
    uint64_t entries, objects;

    template<class Reader>
    uint64_t object(uint64_t address, const Reader& read) const {
        uint64_t index_owner{}, index_address{}, result{};
        int16_t id{};
        std::array<uint16_t, 2> entry{};
        if (!read(&index_owner, address, sizeof(index_owner)) || !index_owner ||
            !read(&index_address, index_owner, sizeof(index_address)) || !index_address ||
            !read(&id, index_address, sizeof(id)) || id < 0 || uint32_t(id) >= count ||
            !read(entry.data(), entries + 4 * uint32_t(id), sizeof(entry)) || !entry[1] || entry[0] >= 4096 ||
            !read(&result, objects + 8 * uint32_t(entry[0]), sizeof(result))) return 0;
        return result;
    }
};

template<class Reader>
std::optional<EvaluatedEnvironmentBank> read_evaluated_environment_bank(uint64_t base, const Reader& read) {
    if (!base) return std::nullopt;
    const auto value = [&read]<class T>(uint64_t address) -> T {
        T result{};
        return address && read(&result, address, sizeof(result)) ? result : T{};
    };
    const auto pointer = [&](uint64_t address) { return value.template operator()<uint64_t>(address); };
    const auto outer = pointer(base + 0x4ab2200);
    const auto services = outer ? pointer(outer) : 0;
    const auto environment = services ? pointer(services + 0x58) : 0;
    const auto bank = environment ? pointer(environment + 0xe88) : 0;
    if (!bank) return std::nullopt;
    const auto count = value.template operator()<uint32_t>(bank + 0x4f20);
    const auto entries = pointer(bank + 0x4f28);
    const auto objects = pointer(bank + 0x4f38);
    if (!count || count > 4096 || !entries || !objects) return {};
    return EvaluatedEnvironmentBank{count, entries, objects};
}

}  // namespace native_scene
