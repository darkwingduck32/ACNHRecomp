#include "live_render.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <array>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>

namespace {

constexpr uint32_t width = 128, height = 96;
constexpr std::array<float, 16> identity{
    1, 0, 0, 0,
    0, 1, 0, 0,
    0, 0, 1, 0,
    0, 0, 0, 1,
};

void require(bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

struct Scratch {
    const std::filesystem::path root = std::filesystem::current_path() /
                                      ("native-scene-live-test-" + std::to_string(GetCurrentProcessId()));

    Scratch() {
        require(std::filesystem::create_directory(root), "could not create test directory");
    }

    ~Scratch() {
        std::error_code ignored;
        std::filesystem::remove_all(root, ignored);
    }
};

struct Dll {
    const HMODULE module;

    explicit Dll(const wchar_t* path) : module(LoadLibraryW(path)) {
        require(module != nullptr, "failed to load native_scene_live.dll");
    }

    ~Dll() { FreeLibrary(module); }

    template<typename Function>
    Function get(const char* name) const {
        const auto address = GetProcAddress(module, name);
        require(address != nullptr, name);
        return reinterpret_cast<Function>(address);
    }
};

template<typename T, size_t N>
void write(std::ofstream& file, const std::array<T, N>& bytes) {
    file.write(reinterpret_cast<const char*>(bytes.data()), sizeof(T) * N);
}

void write_assets(const std::filesystem::path& path) {
    std::ofstream file(path, std::ios::binary);
    file.exceptions(std::ios::failbit | std::ios::badbit);
    file.write("NXS1", 4);
    write(file, std::array<uint32_t, 4>{width, height, 1, 1});
    write(file, identity);
    write(file, std::array<uint32_t, 2>{3, 3});
    write(file, std::array<float, 9>{-.35f, -.45f, 0, .35f, -.45f, 0, 0, .45f, 0});
    write(file, std::array<uint32_t, 3>{0, 1, 2});
    write(file, std::array<uint32_t, 1>{0});
    write(file, std::array<float, 4>{1, 1, 1, 1});
    write(file, std::array<float, 12>{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, .3f});
    file.close();
}

void write_pose_assets(const std::filesystem::path& path) {
    std::ofstream file(path, std::ios::binary);
    file.exceptions(std::ios::failbit | std::ios::badbit);
    file.write("NXS5", 4);
    write(file, std::array<uint32_t, 4>{width, height, 1, 1});
    write(file, identity);
    write(file, std::array<uint32_t, 6>{0, 1, 1, 1, 0xffffffff, 1});
    write(file, std::array<float, 12>{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0});
    write(file, std::array<uint32_t, 3>{3, 3, 1});
    write(file, std::array<float, 1>{-1});
    write(file, std::array<uint32_t, 1>{1});
    write(file, std::array<float, 9>{-.35f, -.45f, 0, .35f, -.45f, 0, 0, .45f, 0});
    write(file, std::array<uint32_t, 3>{0, 1, 2});
    write(file, std::array<float, 6>{0, 0, 1, 0, .5f, 1});
    const std::array<uint8_t, 8> influence{0, 255, 255, 255, 255, 0, 0, 0};
    for (unsigned i = 0; i < 3; ++i) write(file, influence);
    write(file, std::array<uint32_t, 1>{0});
    write(file, std::array<float, 4>{1, 1, 1, 1});
    write(file, std::array<float, 12>{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, .3f});
    write(file, std::array<uint32_t, 1>{0});
}

std::string read_file(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    require(file.good(), "output file missing");
    return {std::istreambuf_iterator<char>(file), {}};
}

void check_image(const std::filesystem::path& path, int x, std::array<unsigned char, 3> color) {
    const auto bytes = read_file(path);
    const std::string header = "P6\n128 96\n255\n";
    require(bytes.starts_with(header) && bytes.size() == header.size() + width * height * 3,
            "invalid image dimensions");
    const auto offset = header.size() + (48 * width + x) * 3;
    for (size_t i = 0; i < color.size(); ++i)
        require(static_cast<unsigned char>(bytes[offset + i]) == color[i], "unexpected pixel color");
}

void run(const wchar_t* path) {
    const Dll dll(path);
    const auto open = dll.get<decltype(&native_scene_live_open)>("native_scene_live_open");
    const auto open_stats = dll.get<decltype(&native_scene_live_open_stats)>("native_scene_live_open_stats");
    const auto submit = dll.get<decltype(&native_scene_live_submit)>("native_scene_live_submit");
    const auto submit_drum = dll.get<decltype(&native_scene_live_submit_drum)>("native_scene_live_submit_drum");
    const auto submit_pose = dll.get<decltype(&native_scene_live_submit_pose)>("native_scene_live_submit_pose");
    const auto close = dll.get<decltype(&native_scene_live_close)>("native_scene_live_close");
    require(open(nullptr, nullptr) == nullptr, "accepted missing open arguments");
    close(nullptr);

    const Scratch scratch;
    const auto assets = scratch.root / L"assets.nxs";
    const auto output = scratch.root / L"output";
    require(open(assets.c_str(), (scratch.root / L"missing-assets").c_str()) == nullptr,
            "accepted missing asset snapshot");
    write_assets(assets);
    std::unique_ptr<NativeSceneLive, decltype(close)> session(open(assets.c_str(), output.c_str()), close);
    require(session != nullptr, "could not initialize live renderer");

    auto camera = identity;
    NativeSceneLiveInstance instance{0, {1, 0, 0, 1}, {1, 0, 0, -.5f, 0, 1, 0, 0, 0, 0, 1, .3f}};
    require(submit(session.get(), 7, width, height, camera.data(), &instance, 1) == NATIVE_SCENE_LIVE_OK,
            "first frame rejected");
    require(submit(session.get(), 7, width, height, camera.data(), &instance, 1) == NATIVE_SCENE_LIVE_FRAME_ORDER,
            "duplicate frame accepted");
    require(submit(session.get(), 8, width + 1, height, camera.data(), &instance, 1) ==
                NATIVE_SCENE_LIVE_INVALID_ARGUMENT,
            "viewport mismatch accepted");
    require(submit(session.get(), 8, width, height, camera.data(), &instance, NATIVE_SCENE_LIVE_MAX_INSTANCES + 1) ==
                NATIVE_SCENE_LIVE_INVALID_ARGUMENT,
            "oversized instance array accepted");
    instance.mesh = 1;
    require(submit(session.get(), 8, width, height, camera.data(), &instance, 1) ==
                NATIVE_SCENE_LIVE_INVALID_ARGUMENT,
            "unresolved mesh accepted");
    instance.mesh = 0;
    camera[0] = std::numeric_limits<float>::quiet_NaN();
    require(submit(session.get(), 8, width, height, camera.data(), &instance, 1) ==
                NATIVE_SCENE_LIVE_INVALID_ARGUMENT,
            "nonfinite camera accepted");

    camera = identity;
    camera[3] = .25f;
    instance.model[3] = .25f;
    instance.rgba[0] = 0;
    instance.rgba[2] = 1;
    require(submit(session.get(), 8, width, height, camera.data(), &instance, 1) == NATIVE_SCENE_LIVE_OK,
            "second frame rejected");
    camera.fill(0);
    instance = {};
    require(submit(session.get(), 9, width, height, identity.data(), nullptr, 0) == NATIVE_SCENE_LIVE_OK,
            "empty frame rejected");
    instance = {0, {0, 0, 1, 1}, {1, 0, 0, 1.4f, 0, 1, 0, 0, 0, 0, 1, .3f}};
    NativeSceneLiveDrum deformation{{0, -1.8f, 0, 0}, {0, 0, 1, 1}};
    require(submit_drum(session.get(), 10, width, height, identity.data(), &instance, 1, &deformation) ==
                NATIVE_SCENE_LIVE_INVALID_ARGUMENT,
            "active Drum with zero angle accepted");
    deformation.drum[2] = 0;
    deformation.wave[1] = std::numeric_limits<float>::infinity();
    require(submit_drum(session.get(), 10, width, height, identity.data(), &instance, 1, &deformation) ==
                NATIVE_SCENE_LIVE_INVALID_ARGUMENT,
            "nonfinite wave accepted");
    deformation.wave[1] = -1.8f;
    require(submit_drum(session.get(), 10, width, height, identity.data(), &instance, 1, &deformation) ==
                NATIVE_SCENE_LIVE_OK,
            "deformed frame rejected");
    deformation = {};
    session.reset();

    const auto first = output / L"frame_00000000000000000007.ppm";
    const auto second = output / L"frame_00000000000000000008.ppm";
    check_image(first, 32, {255, 0, 0});
    check_image(first, 96, {0, 0, 0});
    check_image(second, 96, {0, 0, 255});
    check_image(second, 32, {0, 0, 0});
    check_image(output / L"frame_00000000000000000009.ppm", 96, {0, 0, 0});
    check_image(output / L"frame_00000000000000000010.ppm", 96, {0, 0, 255});
    const auto log = read_file(output / L"native_scene_live.tsv");
    const auto first_line = log.find("\n7\t128\t96\t1\t1\t1\t1\t");
    const auto second_line = log.find("\n8\t128\t96\t1\t1\t1\t1\t");
    const auto empty_line = log.find("\n9\t128\t96\t1\t0\t0\t0\t");
    const auto deformed_line = log.find("\n10\t128\t96\t1\t1\t1\t1\t");
    require(first_line < second_line && second_line < empty_line && empty_line < deformed_line &&
                deformed_line != std::string::npos,
            "drained stats are incomplete or out of order");

    const auto stats = scratch.root / L"stats";
    session.reset(open_stats(assets.c_str(), stats.c_str()));
    require(session != nullptr, "could not initialize stats-only renderer");
    instance.model[3] = .25f;
    require(submit(session.get(), 12, width, height, identity.data(), &instance, 1) == NATIVE_SCENE_LIVE_OK,
            "stats-only frame rejected");
    session.reset();
    require(!std::filesystem::exists(stats / L"frame_00000000000000000012.ppm") &&
                read_file(stats / L"native_scene_live.tsv").find("\n12\t128\t96\t1\t1\t1\t1\t") !=
                    std::string::npos,
            "stats-only path must complete a draw without writing an image");

    const auto pose_assets = scratch.root / L"pose.nxs";
    const auto pose_output = scratch.root / L"poses";
    write_pose_assets(pose_assets);
    session.reset(open(pose_assets.c_str(), pose_output.c_str()));
    require(session != nullptr, "could not initialize resident skinned assets");
    instance = {0, {1, 0, 0, 1}, {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, .3f}};
    uint32_t offset = 0;
    NativeSceneLiveBone bone{{1, 0, 0, -.5f, 0, 1, 0, 0, 0, 0, 1, 0}};
    const NativeSceneLivePose pose{&offset, &bone, 1};
    const auto pose_frame = [&](uint64_t frame) {
        return submit_pose(session.get(), frame, width, height, identity.data(), &instance, 1, nullptr, &pose);
    };
    require(pose_frame(1) == NATIVE_SCENE_LIVE_OK, "first pose was rejected");
    offset = 1;
    require(pose_frame(2) == NATIVE_SCENE_LIVE_INVALID_ARGUMENT, "invalid palette offset was accepted");
    offset = 0;
    bone.model[3] = .5f;
    require(pose_frame(2) == NATIVE_SCENE_LIVE_OK, "second pose was rejected");
    bone = {};
    instance = {};
    session.reset();
    check_image(pose_output / L"frame_00000000000000000001.ppm", 32, {255, 0, 0});
    check_image(pose_output / L"frame_00000000000000000002.ppm", 96, {255, 0, 0});
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    try {
        require(argc == 2, "expected native_scene_live.dll path");
        run(argv[1]);
        std::cout << "Live Vulkan DLL copied and drained flat, empty, deformed, and skinned frames\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
