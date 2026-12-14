#include "nvn_pipeline.h"

#include <atomic>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <thread>

namespace {

namespace fs = std::filesystem;
constexpr uint8_t kDriverUuid = 42;
constexpr size_t kFreshCacheSize = 512;
std::string data_root;
std::string test_case;
std::atomic<bool> snapshot_requested{false};
size_t file_bytes_supplied = 0;
size_t driver_cache_size = 32;

void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

std::vector<uint8_t> cache_blob(size_t bytes, uint8_t uuid) {
    std::vector<uint8_t> data(bytes);
    data[0] = 32;  // little-endian Vulkan version-one header
    data[4] = 1;
    data[8] = 0xde;
    data[9] = 0x10;
    data[12] = 0x84;
    data[13] = 0x26;
    data[16] = uuid;
    return data;
}

void VKAPI_CALL properties(VkPhysicalDevice, VkPhysicalDeviceProperties* props) {
    props->vendorID = 0x10de;
    props->deviceID = 0x2684;
    props->pipelineCacheUUID[0] = kDriverUuid;
}

VkResult VKAPI_CALL create(VkDevice, const VkPipelineCacheCreateInfo* info, const VkAllocationCallbacks*,
                           VkPipelineCache* cache) {
    if (info->initialDataSize) {
        file_bytes_supplied = info->initialDataSize;
        if (test_case == "rejected") return VK_ERROR_INITIALIZATION_FAILED;
        const auto* blob = static_cast<const uint8_t*>(info->pInitialData);
        if (test_case != "ignored" && blob[16] == kDriverUuid) driver_cache_size = info->initialDataSize;
    }
    *cache = reinterpret_cast<VkPipelineCache>(uintptr_t{1});
    return VK_SUCCESS;
}

VkResult VKAPI_CALL snapshot(VkDevice, VkPipelineCache, size_t* bytes, void* out) {
    if (!out) {
        *bytes = driver_cache_size;
        return VK_SUCCESS;
    }
    snapshot_requested = true;
    if (test_case == "incomplete") return VK_INCOMPLETE;
    const auto blob = cache_blob(driver_cache_size, kDriverUuid);
    std::memcpy(out, blob.data(), blob.size());
    *bytes = blob.size();
    return VK_SUCCESS;
}

}  // namespace

namespace nx {
void log(const char*, ...) {}
namespace plat {
std::string data_root() { return ::data_root; }
FILE* fopen_utf8(const std::string& path, const char* mode) {
#ifdef _WIN32
    const auto wide = fs::u8path(path).wstring();
    return _wfopen(wide.c_str(), mode[0] == 'r' ? L"rb" : L"wb");
#else
    return std::fopen(path.c_str(), mode);
#endif
}
int fseek64(FILE* file, int64_t offset, int origin) {
#ifdef _WIN32
    return _fseeki64(file, offset, origin);
#else
    return fseeko(file, offset, origin);
#endif
}
int64_t ftell64(FILE* file) {
#ifdef _WIN32
    return _ftelli64(file);
#else
    return ftello(file);
#endif
}
uint64_t monotonic_ns() { return 0; }
}  // namespace plat
namespace vk {
PFN_vkGetPhysicalDeviceProperties p_vkGetPhysicalDeviceProperties = properties;
PFN_vkCreatePipelineCache p_vkCreatePipelineCache = create;
PFN_vkGetPipelineCacheData p_vkGetPipelineCacheData = snapshot;
}  // namespace vk
namespace nvn {
VkDevice vk_device() { return VK_NULL_HANDLE; }
VkPhysicalDevice vk_physical() { return VK_NULL_HANDLE; }
extern std::atomic<bool> g_saving;
}  // namespace nvn
}  // namespace nx

int main(int argc, char** argv) {
    try {
        check(argc == 2, "expected one cache test case");
        test_case = argv[1];
        if (test_case == "compute_key") {
            data_root = "pipeline-cache-test-" + test_case;
            fs::create_directories(data_root);
            const auto path = fs::path(data_root) / "pipelines_10de_2684.keys";
            std::error_code error;
            fs::remove(path, error);
            check(!error && nx::nvn::pipeline_cache(), "starting compute key test with an empty cache");
            nx::nvn::ShaderInfo shader;
            shader.hash = "23456789abcdef01";
            shader.stage = nx::nvn::ShaderStage::Compute;
            nx::nvn::warm_record_compute(shader);
            nx::nvn::warm_record_compute(shader);
            for (int i = 0; i < 10; ++i) nx::nvn::creation_log(60);
            std::vector<nx::nvn::WarmRec> loaded;
            check(nx::nvn::warm_load(loaded) && loaded.size() == 1, "duplicate compute warm key or failed save");
            check(!loaded.front().vs[0] && loaded.front().fs == shader.hash, "wrong compute warm key");
            for (int i = 0; nx::nvn::g_saving && i < 500; ++i)
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            check(!nx::nvn::g_saving, "cache snapshot did not finish");
            std::cout << "Compute warm key deduplicated and loaded\n";
            return 0;
        }
        const bool stale = test_case == "stale", incomplete = test_case == "incomplete";
        check(stale || incomplete || test_case == "rejected" || test_case == "ignored", "unknown cache test case");
        data_root = "pipeline-cache-test-" + test_case;
        fs::create_directories(data_root);
        const auto path = fs::path(data_root) / "pipelines_10de_2684.bin";
        const auto before = cache_blob(4096, stale ? 17 : kDriverUuid);
        {
            std::ofstream file(path, std::ios::binary);
            check(bool(file.write(reinterpret_cast<const char*>(before.data()), before.size())), "writing test cache");
        }
        check(nx::nvn::pipeline_cache() != VK_NULL_HANDLE, "creating pipeline cache");
        check(file_bytes_supplied == (stale ? 0 : before.size()), "stale header sent to driver or valid header dropped");
        driver_cache_size = incomplete ? 8192 : kFreshCacheSize;
        nx::nvn::pipeline_cache_save();
        for (int i = 0; nx::nvn::g_saving && i < 500; ++i)
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        check(!nx::nvn::g_saving && snapshot_requested, "driver's fresh snapshot was skipped or timed out");
        std::ifstream file(path, std::ios::binary);
        const std::vector<uint8_t> saved((std::istreambuf_iterator<char>(file)), {});
        check(saved == (incomplete ? before : cache_blob(kFreshCacheSize, kDriverUuid)),
              "an incomplete save damaged the previous file or a smaller fresh cache failed to replace it");
        std::cout << "Pipeline cache " << test_case << " passed\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
