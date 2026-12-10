#include "present_render.h"
#include "frame_input.h"

#include "render_vulkan.h"

#include <condition_variable>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <locale>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

using native_scene::MeshUse;
using native_scene::RenderFrameInput;
using native_scene::copy_frame_data;
using native_scene::copy_sprites;
using native_scene::mesh_uses;
using native_scene::RenderedFrame;
using std::filesystem::path;

enum class WorkerState { starting, ready, failed };

std::string frame_name(uint64_t frame) {
    const auto digits = std::to_string(frame);
    return "frame_" + std::string(20 - digits.size(), '0') + digits + ".ppm";
}

void write_ppm(const path& output, const RenderedFrame& frame) {
    auto partial = output;
    partial += L".part";
    try {
        std::ofstream file(partial, std::ios::binary);
        file.exceptions(std::ios::failbit | std::ios::badbit);
        file.imbue(std::locale::classic());
        file << "P6\n" << frame.width << ' ' << frame.height << "\n255\n";
        std::vector<char> row(static_cast<size_t>(frame.width) * 3);
        const auto* rgba = frame.rgba.data();
        for (uint32_t y = 0; y < frame.height; ++y) {
            for (uint32_t x = 0; x < frame.width; ++x)
                std::memcpy(row.data() + 3 * x, rgba + 4 * x, 3);
            file.write(row.data(), static_cast<std::streamsize>(row.size()));
            rgba += static_cast<size_t>(frame.width) * 4;
        }
        file.close();
        std::filesystem::rename(partial, output);
    } catch (...) {
        std::error_code ignored;
        std::filesystem::remove(partial, ignored);
        throw;
    }
}

void write_stats(std::ofstream& log, uint64_t id, const RenderedFrame& frame) {
    const auto& report = frame.report;
    log << id << '\t' << frame.width << '\t' << frame.height << '\t'
        << report.meshes << '\t' << report.instances << '\t' << report.draws << '\t'
        << report.triangles << '\t' << report.instance_capacity << '\t'
        << std::fixed << std::setprecision(3) << report.cpu_submission_ms << '\t';
    if (report.gpu_render_ms)
        log << *report.gpu_render_ms;
    else
        log << "unavailable";
    log << '\n' << std::flush;
    if (!log)
        throw std::runtime_error("cannot write the live renderer log");
}

}  // namespace

struct NativeSceneLive {
    void run(std::stop_token stop, const path& snapshot, const path& output, bool read_pixels);
    void fail(std::ofstream& log, const char* message);

    std::mutex mutex;
    std::condition_variable_any changed;
    WorkerState state = WorkerState::starting;
    uint32_t width{}, height{};
    std::vector<MeshUse> meshes;
    std::optional<uint64_t> last_accepted;
    std::deque<RenderFrameInput> pending;
    // Destruction requests stop and joins before any of the worker's state is destroyed.
    std::jthread worker;
};

void NativeSceneLive::fail(std::ofstream& log, const char* message) {
    {
        std::lock_guard lock(mutex);
        state = WorkerState::failed;
        pending.clear();
    }
    changed.notify_all();
    if (log)
        log << "# error\t" << message << '\n' << std::flush;
}

void NativeSceneLive::run(std::stop_token stop, const path& snapshot, const path& output, bool read_pixels) {
    std::ofstream log;
    try {
        std::filesystem::create_directories(output);
        log.open(output / L"native_scene_live.tsv", std::ios::binary);
        log.imbue(std::locale::classic());
        log << "frame\twidth\theight\tmeshes\tinstances\tdraws\ttriangles\tinstance_capacity"
               "\tcpu_submission_ms\tgpu_render_ms\n" << std::flush;
        if (!log)
            throw std::runtime_error("cannot open the live renderer log");

        auto assets = native_scene::load_snapshot(snapshot);
        native_scene::OffscreenRenderer renderer(assets.width, assets.height, assets.meshes, assets.textures,
                                                  {.read_pixels = read_pixels});
        {
            std::lock_guard lock(mutex);
            width = assets.width;
            height = assets.height;
            meshes = mesh_uses(assets.meshes);
            state = WorkerState::ready;
        }
        assets = {};
        changed.notify_all();

        for (;;) {
            RenderFrameInput next;
            {
                std::unique_lock lock(mutex);
                if (!changed.wait(lock, stop, [&] { return !pending.empty(); }))
                    return;
                next = std::move(pending.front());
                pending.pop_front();
            }
            const auto image = renderer.render(next.camera, next.instances, next.deformation, next.bone_palette, next.grass);
            if (read_pixels)
                write_ppm(output / frame_name(next.id), image);
            write_stats(log, next.id, image);
        }
    } catch (const std::exception& error) {
        fail(log, error.what());
    } catch (...) {
        fail(log, "unexpected worker failure");
    }
}

namespace {

NativeSceneLive* open_session(const wchar_t* asset_snapshot, const wchar_t* output_dir, bool read_pixels) {
    if (!asset_snapshot || !*asset_snapshot || !output_dir || !*output_dir)
        return nullptr;
    try {
        auto session = std::make_unique<NativeSceneLive>();
        session->worker = std::jthread([handle = session.get(),
                                        snapshot = std::filesystem::absolute(asset_snapshot),
                                        output = std::filesystem::absolute(output_dir),
                                        read_pixels](std::stop_token stop) {
            handle->run(stop, snapshot, output, read_pixels);
        });
        std::unique_lock lock(session->mutex);
        session->changed.wait(lock, [&] { return session->state != WorkerState::starting; });
        if (session->state == WorkerState::ready)
            return session.release();
    } catch (...) {
        return nullptr;
    }
    return nullptr;
}

}  // namespace

NativeSceneLive* NATIVE_SCENE_LIVE_CALL
native_scene_live_open(const wchar_t* asset_snapshot, const wchar_t* output_dir) {
    return open_session(asset_snapshot, output_dir, true);
}

NativeSceneLive* NATIVE_SCENE_LIVE_CALL
native_scene_live_open_stats(const wchar_t* asset_snapshot, const wchar_t* output_dir) {
    return open_session(asset_snapshot, output_dir, false);
}

int32_t NATIVE_SCENE_LIVE_CALL
native_scene_live_submit(NativeSceneLive* session, uint64_t frame, uint32_t width, uint32_t height,
                         const float* vulkan_view_projection, const NativeSceneLiveInstance* instances,
                         uint32_t count) {
    return native_scene_live_submit_drum(session, frame, width, height, vulkan_view_projection, instances, count,
                                         nullptr);
}

int32_t NATIVE_SCENE_LIVE_CALL
native_scene_live_submit_drum(NativeSceneLive* session, uint64_t frame, uint32_t width, uint32_t height,
                              const float* vulkan_view_projection, const NativeSceneLiveInstance* instances,
                              uint32_t count, const NativeSceneLiveDrum* deformation) {
    return native_scene_live_submit_pose(session, frame, width, height, vulkan_view_projection, instances, count,
                                         deformation, nullptr);
}

int32_t NATIVE_SCENE_LIVE_CALL
native_scene_live_submit_pose(NativeSceneLive* session, uint64_t frame, uint32_t width, uint32_t height,
                              const float* vulkan_view_projection, const NativeSceneLiveInstance* instances,
                              uint32_t count, const NativeSceneLiveDrum* deformation, const NativeSceneLivePose* pose) {
    const NativeSceneLiveFrameInput input{deformation, pose, nullptr};
    return native_scene_live_submit_parameters(session, frame, width, height, vulkan_view_projection, instances, count, &input);
}

int32_t NATIVE_SCENE_LIVE_CALL
native_scene_live_submit_parameters(NativeSceneLive* session, uint64_t frame, uint32_t width, uint32_t height,
                                    const float* vulkan_view_projection, const NativeSceneLiveInstance* instances,
                                    uint32_t count, const NativeSceneLiveFrameInput* input) {
    if (!session || !vulkan_view_projection || (count && !instances) ||
        count > NATIVE_SCENE_LIVE_MAX_INSTANCES)
        return NATIVE_SCENE_LIVE_INVALID_ARGUMENT;
    try {
        {
            std::lock_guard lock(session->mutex);
            if (session->state != WorkerState::ready)
                return NATIVE_SCENE_LIVE_STOPPED;
            if (width != session->width || height != session->height)
                return NATIVE_SCENE_LIVE_INVALID_ARGUMENT;
            if (session->last_accepted && frame <= *session->last_accepted)
                return NATIVE_SCENE_LIVE_FRAME_ORDER;
            if (session->pending.size() == NATIVE_SCENE_LIVE_QUEUE_CAPACITY)
                return NATIVE_SCENE_LIVE_QUEUE_FULL;

            RenderFrameInput next;
            next.id = frame;
            if (!copy_frame_data(next, vulkan_view_projection, instances, count, session->meshes, input))
                return NATIVE_SCENE_LIVE_INVALID_ARGUMENT;
            session->pending.push_back(std::move(next));
            session->last_accepted = frame;
        }
        session->changed.notify_one();
        return NATIVE_SCENE_LIVE_OK;
    } catch (...) {
        return NATIVE_SCENE_LIVE_ERROR;
    }
}

void NATIVE_SCENE_LIVE_CALL native_scene_live_close(NativeSceneLive* session) {
    delete session;
}

struct NativeScenePresent {
    NativeScenePresent(const native_scene::VulkanDeviceContext& context, const native_scene::Scene& assets,
                       native_scene::RenderOptions options)
        : width(assets.width), height(assets.height), texture_count(assets.textures.size()), meshes(mesh_uses(assets.meshes)),
          renderer(context, width, height, assets.meshes, assets.textures, options) {}

    uint32_t width, height;
    std::size_t texture_count;
    std::vector<MeshUse> meshes;
    native_scene::OffscreenRenderer renderer;
    RenderFrameInput input;
};

NativeScenePresent* NATIVE_SCENE_LIVE_CALL
native_scene_present_open(const wchar_t* asset_snapshot, const NativeScenePresentDevice* device) {
    return native_scene_present_open_options(asset_snapshot, device, 0);
}

NativeScenePresent* NATIVE_SCENE_LIVE_CALL
native_scene_present_open_options(const wchar_t* asset_snapshot, const NativeScenePresentDevice* device, uint32_t flags) {
    constexpr uint32_t known = NATIVE_SCENE_PRESENT_FRUSTUM_CULL | NATIVE_SCENE_PRESENT_QUEUE_ORDERED;
    if (!asset_snapshot || !*asset_snapshot || !device || (flags & ~known))
        return nullptr;
    try {
        const native_scene::VulkanDeviceContext context{
            device->physical, device->device, device->queue, device->queue_family,
        };
        auto assets = native_scene::load_snapshot(asset_snapshot);
        return new NativeScenePresent(context, assets, {.frustum_culling = bool(flags & NATIVE_SCENE_PRESENT_FRUSTUM_CULL),
                                                       .read_pixels = false,
                                                       .queue_ordered = bool(flags & NATIVE_SCENE_PRESENT_QUEUE_ORDERED)});
    } catch (...) {
        return nullptr;
    }
}

int32_t NATIVE_SCENE_LIVE_CALL
native_scene_present_frame(NativeScenePresent* session, uint32_t width, uint32_t height,
                           const float* vulkan_view_projection, const NativeSceneLiveInstance* instances,
                           uint32_t count, const NativeSceneLiveDrum* deformation, NativeScenePresentImage* image) {
    return native_scene_present_pose(session, width, height, vulkan_view_projection, instances, count,
                                     deformation, nullptr, image);
}

int32_t NATIVE_SCENE_LIVE_CALL
native_scene_present_pose(NativeScenePresent* session, uint32_t width, uint32_t height,
                          const float* vulkan_view_projection, const NativeSceneLiveInstance* instances,
                          uint32_t count, const NativeSceneLiveDrum* deformation, const NativeSceneLivePose* pose,
                          NativeScenePresentImage* image) {
    const NativeSceneLiveFrameInput input{deformation, pose, nullptr};
    return native_scene_present_parameters(session, width, height, vulkan_view_projection, instances, count, &input, image);
}

int32_t NATIVE_SCENE_LIVE_CALL
native_scene_present_parameters(NativeScenePresent* session, uint32_t width, uint32_t height,
                                const float* vulkan_view_projection, const NativeSceneLiveInstance* instances,
                                uint32_t count, const NativeSceneLiveFrameInput* parameters, NativeScenePresentImage* image) {
    return native_scene_present_composite(session, width, height, vulkan_view_projection, instances, count, parameters,
                                          nullptr, 0, image);
}

int32_t NATIVE_SCENE_LIVE_CALL
native_scene_present_composite(NativeScenePresent* session, uint32_t width, uint32_t height,
                               const float* vulkan_view_projection, const NativeSceneLiveInstance* instances,
                               uint32_t count, const NativeSceneLiveFrameInput* parameters,
                               const NativeSceneLiveSprite* sprites, uint32_t sprite_count, NativeScenePresentImage* image) {
    const NativeScenePresentLayers layers{sprites, sprite_count, nullptr};
    return native_scene_present_layers(session, width, height, vulkan_view_projection, instances, count, parameters,
                                       &layers, image);
}

int32_t NATIVE_SCENE_LIVE_CALL
native_scene_present_layers(NativeScenePresent* session, uint32_t width, uint32_t height,
                            const float* vulkan_view_projection, const NativeSceneLiveInstance* instances,
                            uint32_t count, const NativeSceneLiveFrameInput* parameters,
                            const NativeScenePresentLayers* layers, NativeScenePresentImage* image) {
    if (image) *image = {};
    const auto* sprites = layers ? layers->sprites : nullptr;
    const auto sprite_count = layers ? layers->sprite_count : 0;
    if (!session || !image || width != session->width || height != session->height || !vulkan_view_projection ||
        (count && !instances) || count > NATIVE_SCENE_LIVE_MAX_INSTANCES ||
        (sprite_count && !sprites) || sprite_count > native_scene::max_sprites)
        return NATIVE_SCENE_LIVE_INVALID_ARGUMENT;
    try {
        auto& input = session->input;
        if (!copy_frame_data(input, vulkan_view_projection, instances, count, session->meshes, parameters,
                             layers ? layers->foliage_v : nullptr))
            return NATIVE_SCENE_LIVE_INVALID_ARGUMENT;
        if (!copy_sprites(input.sprites, sprites, sprite_count, session->texture_count))
            return NATIVE_SCENE_LIVE_INVALID_ARGUMENT;
        session->renderer.render(input.camera, input.instances, input.deformation, input.bone_palette, input.grass, input.sprites);
        const auto target = session->renderer.gpu_image();
        *image = {target.image, target.extent, target.format, target.layout};
        return NATIVE_SCENE_LIVE_OK;
    } catch (...) {
        return NATIVE_SCENE_LIVE_ERROR;
    }
}

void NATIVE_SCENE_LIVE_CALL native_scene_present_close(NativeScenePresent* session) {
    delete session;
}
