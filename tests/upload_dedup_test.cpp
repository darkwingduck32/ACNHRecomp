#include "nvn_draw_state.h"
#include "nvn_extensions.h"
#include <algorithm>
#include <array>
#include <cstring>
#include <iostream>
#include <random>
#include <stdexcept>
#include <vector>

namespace {
std::vector<uint8_t> uploads(180ull << 20);
uint64_t used = 0, allocations = 0;
bool wrap_next_allocation = false;
void check(bool ok, const char* reason) { if (!ok) throw std::runtime_error(reason); }
}

namespace nx {
void log(const char*, ...) {}
uint64_t config_generation() { return 0; }
namespace nvn {
void write_back_before_read(const uint8_t*, uint64_t, const char*) {}
Upload upload_alloc(uint64_t size, uint64_t alignment) {
    if (wrap_next_allocation) {
        wrap_next_allocation = false;
        used = 0;
        replay::dedup_reset();
    }
    used = (used + alignment - 1) & ~(alignment - 1);
    check(size <= uploads.size() - used, "test upload ring exhausted");
    Upload result{VK_NULL_HANDLE, used, uploads.data() + used};
    used += size;
    ++allocations;
    return result;
}
namespace replay {
PerThread<State> g_state;
bool written_overlaps(const uint8_t*, uint64_t) { return false; }
}
}
}

static void check_patched_uploads() {
    using namespace nx;
    using namespace nx::nvn;
    using namespace nx::nvn::replay;
    auto first = [](const ShaderInfo*, const DescriptorBinding&, const uint8_t*, uint64_t size) {
        BytePatch patch(size);
        patch.write(1, uint8_t{7});
        return patch;
    };
    auto second = [](const ShaderInfo*, const DescriptorBinding&, const uint8_t* bytes, uint64_t size) {
        BytePatch patch(size);
        patch.write(1, uint8_t(bytes[1] + 1));
        return patch;
    };
    register_uniform_extension({"first", 0, [](const ShaderInfo*, int bank) { return bank == 1; },
        [](const ShaderInfo*, const DescriptorBinding&) { return true; }, nullptr, first, false,
        [](const ShaderInfo*, int bank) { return bank == 1 || bank == 2; }});
    register_uniform_extension({"second", 1, nullptr,
        [](const ShaderInfo*, const DescriptorBinding& b) { return b.nvn.index == 1; }, nullptr, second, true});
    freeze_uniform_extensions();
    ShaderInfo shader;
    check(!extension_uniform_may_own(&shader, 0), "unrelated bank requires a live ownership check");
    check(extension_uniform_may_own(&shader, 1) && extension_uniform_host_patch(&shader, 1),
          "active patch missing from eligible banks");
    check(extension_uniform_may_own(&shader, 2) && !extension_uniform_host_patch(&shader, 2),
          "temporarily inactive ownership was treated as impossible");
    DescriptorBinding binding;
    const std::array<uint8_t, 4> source{1, 2, 3, 4};
    for (int bank : {0, 1}) {
        std::fill_n(uploads.data(), 8, 0xff);
        used = allocations = 0;
        binding.nvn.index = bank;
        auto info = extension_uniform_patch(&shader, binding, source.data(), source.size(), 8);
        const std::array<uint8_t, 8> expected{1, uint8_t(7 + bank), 3, 4, 0, 0, 0, 0};
        check(info && allocations == 1 && info->range == expected.size(), "invalid patched upload");
        check(std::equal(expected.begin(), expected.end(), uploads.data() + info->offset),
              "incorrect patch ordering or nonzero upload padding");
        check(source[1] == 2, "patch changed the guest block");
    }
}

int main() {
    using namespace nx::nvn::replay;
    try {
        std::vector<uint8_t> data(72ull << 20, 0x31);
        auto reset = [&] { dedup_reset(); used = allocations = 0; };
        reset();
        auto original = dedup_upload(data.data(), 256, 512, 256);
        auto same = dedup_upload(data.data(), 256, 512, 256);
        check(original.ptr == same.ptr && allocations == 1, "unchanged upload was not reused");
        check(std::all_of(original.ptr + 256, original.ptr + 512, [](uint8_t b) { return b == 0; }),
              "uniform padding was not zeroed");
        dedup_upload(data.data() + 512, 256, 256, 256);
        dedup_invalidate(data.data() + 256, 256);  // touching endpoints do not overlap.
        check(dedup_upload(data.data(), 256, 512, 256).ptr == original.ptr, "adjacent update invalidated upload");
        data[255] = 0x72;
        dedup_invalidate(data.data() + 255, 258);  // overlaps both ranges, including their front-cache entries.
        check(dedup_upload(data.data(), 256, 512, 256).ptr != original.ptr, "overlapping update reused stale upload");
        check(dedup_upload(data.data(), 256, 512, 256).ptr[255] == 0x72, "updated byte was not uploaded");

        reset();
        auto large = dedup_upload(data.data(), 70ull << 20, 70ull << 20, 16);
        dedup_upload(data.data() + 64, 16, 16, 16);
        data[68ull << 20] = 0x5a;
        dedup_invalidate(data.data() + (68ull << 20), 1);
        auto changed = dedup_upload(data.data(), 70ull << 20, 70ull << 20, 16);
        check(changed.ptr != large.ptr && changed.ptr[68ull << 20] == 0x5a,
              "long overlapping upload hidden by a shorter entry was not invalidated");

        reset();
        const size_t alias_offset = 4ull << 20;  // aliases the first page stamp
        auto near_copy = dedup_upload(data.data(), 128, 128, 16);
        auto far_copy = dedup_upload(data.data() + alias_offset, 128, 128, 16);
        data[alias_offset + 20] = 0xa2;
        dedup_invalidate(data.data() + alias_offset + 20, 1);
        for (int i = 0; i < 2500; ++i) dedup_invalidate(data.data() + alias_offset + 256, 16);
        check(dedup_upload(data.data(), 128, 128, 16).ptr == near_copy.ptr,
              "disjoint writes invalidated a copy after history compaction");
        auto far_updated = dedup_upload(data.data() + alias_offset, 128, 128, 16);
        check(far_updated.ptr != far_copy.ptr && far_updated.ptr[20] == 0xa2,
              "history compaction lost a pending overlapping write");
        data[127] = 0xa3;
        dedup_invalidate(data.data() + 127, alias_offset);
        check(dedup_upload(data.data(), 128, 128, 16).ptr[127] == 0xa3 &&
              dedup_upload(data.data() + alias_offset, 128, 128, 16).ptr != far_updated.ptr,
              "large write did not invalidate both ends of its range");

        reset();
        std::mt19937 rng(0xAC2026);
        struct Reference { size_t at, size; bool valid; uint8_t* upload; };
        std::vector<Reference> reference;
        for (int step = 0; step < 4000; ++step) {
            if (step % 3 == 0 && !reference.empty()) {
                const size_t at = rng() % 65536, size = 1 + rng() % 2048;
                std::fill_n(data.data() + at, size, uint8_t(step));
                dedup_invalidate(data.data() + at, size);
                for (auto& e : reference)
                    if (e.at < at + size && at < e.at + e.size) e.valid = false;
            } else {
                const size_t at = 16 * (rng() % 4096), size = 1 + rng() % 2048;
                auto entry = std::find_if(reference.begin(), reference.end(), [&](const auto& e) { return e.at == at; });
                const bool hit = entry != reference.end() && entry->valid && entry->size == size;
                auto upload = dedup_upload(data.data() + at, size, size, 16);
                if (hit) check(upload.ptr == entry->upload, "valid cached range was not reused");
                check(std::memcmp(upload.ptr, data.data() + at, size) == 0, "cached upload differs from guest bytes");
                if (entry == reference.end()) reference.push_back({at, size, true, upload.ptr});
                else *entry = {at, size, true, upload.ptr};
            }
        }
        reset();
        data[0] = 0x91;
        check(dedup_upload(data.data(), 16, 16, 16).ptr[0] == 0x91, "submit reset retained stale entries");
        wrap_next_allocation = true;
        auto wrapped = dedup_upload(data.data() + 128, 64, 64, 16);
        check(dedup_upload(data.data() + 128, 64, 64, 16).ptr == wrapped.ptr,
              "new upload missing after an allocation reset the map");
        data[0] = 0x92;
        check(dedup_upload(data.data(), 16, 16, 16).ptr[0] == 0x92,
              "old upload retained across allocation reset");
        check_patched_uploads();
        std::cout << "Upload reuse, patch composition, padding, overlapping updates, long ranges, and randomized byte checks passed\n";
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
