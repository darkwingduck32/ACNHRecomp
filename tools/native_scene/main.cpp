#include "render.h"
#include "snapshot.h"

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <vector>

#ifdef _WIN32
#include "viewer_playback.h"
#include "windows_catalog.h"
#endif

namespace native_scene {
namespace {

void write_ppm(const std::filesystem::path& output, const RenderedFrame& frame) {
    std::ofstream file(output, std::ios::binary);
    if (!file)
        throw std::runtime_error("cannot open output PPM");
    file << "P6\n" << frame.width << ' ' << frame.height << "\n255\n";
    std::vector<char> rgb(static_cast<std::size_t>(frame.width) * 3);
    const auto rgba_stride = static_cast<std::size_t>(frame.width) * 4;
    const auto* pixels = frame.rgba.data();
    for (std::uint32_t y = 0; y < frame.height; ++y) {
        for (std::uint32_t x = 0; x < frame.width; ++x)
            std::memcpy(rgb.data() + x * 3, pixels + x * 4, 3);
        file.write(rgb.data(), static_cast<std::streamsize>(rgb.size()));
        pixels += rgba_stride;
    }
    file.close();
    if (!file)
        throw std::runtime_error("cannot write output PPM");
}

bool same_geometry(const Scene& first, const Scene& next) {
    return first.width == next.width && first.height == next.height && first.textures == next.textures &&
           std::ranges::equal(first.meshes, next.meshes, [](const Mesh& a, const Mesh& b) {
               return a.positions == b.positions && a.indices == b.indices &&
                      a.texcoords == b.texcoords && a.texture == b.texture && a.alpha_cutoff == b.alpha_cutoff &&
                      a.skin == b.skin && a.joint_count == b.joint_count && a.grass == b.grass &&
                      a.foliage == b.foliage && a.water == b.water && a.alpha_blend == b.alpha_blend;
           });
}

void render_to(OffscreenRenderer& renderer, const Scene& scene, const std::filesystem::path& output) {
    const auto frame = renderer.render(scene.view_projection, scene.instances, scene.drum, scene.bone_palette,
                                       scene.grass, scene.sprites, scene.grass_edge);
    write_ppm(output, frame);
    const auto& report = frame.report;
    std::cout << "device=" << renderer.device_name() << '\n'
              << "extent=" << frame.width << 'x' << frame.height
              << " meshes=" << report.meshes
              << " instances=" << report.instances
              << " draws=" << report.draws
              << " triangles=" << report.triangles;
    if (report.sprite_draws) std::cout << " sprite_draws=" << report.sprite_draws;
    std::cout << '\n' << std::fixed << std::setprecision(3) << "cpu_submission_ms=" << report.cpu_submission_ms
              << " gpu_render_ms=";
    if (report.gpu_render_ms)
        std::cout << *report.gpu_render_ms;
    else
        std::cout << "unavailable";
    std::cout << " instance_upload_ms=" << report.instance_upload_ms;
    if (report.palette_upload_ms)
        std::cout << " palette_matrices=" << report.palette_matrices << " palette_upload_ms=" << *report.palette_upload_ms;
    if (report.culling_ms)
        std::cout << " culled_instances=" << report.culled_instances << " culling_ms=" << *report.culling_ms;
    std::cout << '\n';
}

#ifdef _WIN32
void render_stream_frame(const std::filesystem::path& catalog, const std::filesystem::path& stream_path,
                         const std::filesystem::path& output, std::string_view source_id, bool cull, bool shadows) {
    uint64_t id{};
    const auto end = source_id.data() + source_id.size();
    const auto parsed = std::from_chars(source_id.data(), end, id);
    if (parsed.ec != std::errc{} || parsed.ptr != end || !id)
        throw std::invalid_argument("expected a positive stream source frame ID");
    auto [assets, digest] = load_hashed_catalog(catalog);
    std::ifstream stream(stream_path, std::ios::binary);
    if (!stream) throw std::runtime_error("cannot open the typed scene stream");
    ViewerPlayback frames(stream, digest, assets);
    for (uint32_t i = 0; i < frames.count(); ++i) {
        const auto& frame = frames.current();
        if (frame.id > id) break;
        if (frame.id == id) {
            OffscreenRenderer renderer(assets.width, assets.height, assets.meshes, assets.textures,
                                        {.frustum_culling = cull, .shadows = shadows});
            const auto rendered = renderer.render(frame.camera, frame.instances, frame.deformation, frame.bone_palette,
                                                  frame.grass, frame.sprites, frame.grass_edge, frame.lighting, frame.world_id,
                                                  frame.surface_emission_motion, frame.entrance, frame.park_sky,
                                                  frame.park_clouds, frame.scene_tone, frame.moon);
            write_ppm(output, rendered);
            std::cout << "stream_frame=" << id << " device=" << renderer.device_name();
            if (shadows) std::cout << " shadow_draws=" << rendered.report.shadow_draws;
            std::cout << '\n';
            return;
        }
        frames.presented();
    }
    throw std::invalid_argument("selected frame is outside the typed scene stream");
}

void profile_stream(const std::filesystem::path& catalog, const std::filesystem::path& stream_path, bool cull, bool shadows) {
    auto [assets, digest] = load_hashed_catalog(catalog);
    std::ifstream stream(stream_path, std::ios::binary);
    if (!stream) throw std::runtime_error("cannot open the typed scene stream");
    ViewerPlayback frames(stream, digest, assets);
    OffscreenRenderer renderer(assets.width, assets.height, assets.meshes, assets.textures,
                               {.frustum_culling = cull, .read_pixels = false, .shadows = shadows});
    std::cerr << "device=" << renderer.device_name() << " frustum_culling=" << cull << '\n';
    std::cout << "frame_id,geometry_draws,culled_instances,triangles,sprite_draws,cpu_submission_ms,"
                 "instance_upload_ms,palette_upload_ms,culling_ms,gpu_render_ms";
    if (shadows) std::cout << ",shadow_draws,shadow_prepare_ms";
    std::cout << '\n' << std::fixed << std::setprecision(6);
    for (uint32_t i = 0; i < frames.count(); ++i) {
        const auto& frame = frames.current();
        const auto report = renderer.render(frame.camera, frame.instances, frame.deformation, frame.bone_palette,
                                            frame.grass, frame.sprites, frame.grass_edge, frame.lighting, frame.world_id,
                                            frame.surface_emission_motion, frame.entrance, frame.park_sky,
                                            frame.park_clouds, frame.scene_tone, frame.moon).report;
        std::cout << frame.id << ',' << report.draws << ',' << report.culled_instances << ',' << report.triangles << ','
                  << report.sprite_draws << ',' << report.cpu_submission_ms << ',' << report.instance_upload_ms;
        for (const auto& timing : {report.palette_upload_ms, report.culling_ms, report.gpu_render_ms}) {
            std::cout << ',';
            if (timing) std::cout << *timing;
        }
        if (shadows) std::cout << ',' << report.shadow_draws << ',' << report.shadow_prepare_ms;
        std::cout << '\n';
        frames.presented();
    }
    std::cout.flush();
    if (!std::cout) throw std::runtime_error("could not write the stream profile");
}
#endif

template<typename Char>
int run(int argc, Char** argv) {
    bool cull = false, shadows = false;
    int first_arg = 1;
    for (; first_arg < argc; ++first_arg) {
        const std::filesystem::path flag(argv[first_arg]);
        if (flag == "--frustum-cull" && !cull) cull = true;
        else if (flag == "--shadows" && !shadows) shadows = true;
        else break;
    }
    const int count = argc - first_arg;
    try {
#ifdef _WIN32
        if (count && std::filesystem::path(argv[first_arg]) == "--stream-frame") {
            if (count != 5)
                throw std::invalid_argument("--stream-frame requires an ID, catalog, stream and output image");
            render_stream_frame(argv[first_arg + 2], argv[first_arg + 3], argv[first_arg + 4],
                                std::filesystem::path(argv[first_arg + 1]).string(), cull, shadows);
            return 0;
        }
        if (count && std::filesystem::path(argv[first_arg]) == "--profile-stream") {
            if (count != 3)
                throw std::invalid_argument("--profile-stream requires a catalog and typed scene stream");
            profile_stream(argv[first_arg + 1], argv[first_arg + 2], cull, shadows);
            return 0;
        }
#endif
        if (count < 2 || count % 2 || shadows) {
            std::cerr << "usage: native_scene_renderer [--frustum-cull] <snapshot.nxs> <output.ppm> [<snapshot.nxs> <output.ppm> ...]\n";
#ifdef _WIN32
            std::cerr << "       native_scene_renderer [--frustum-cull] [--shadows] --stream-frame <id> <catalog.nxs> <frames.nxf> <output.ppm>\n";
            std::cerr << "       native_scene_renderer [--frustum-cull] [--shadows] --profile-stream <catalog.nxs> <frames.nxf>\n";
#endif
            return 2;
        }
        const Scene first = load_snapshot(argv[first_arg]);
        OffscreenRenderer renderer(first.width, first.height, first.meshes, first.textures, {.frustum_culling = cull});
        render_to(renderer, first, argv[first_arg + 1]);
        for (int i = first_arg + 2; i < argc; i += 2) {
            const Scene next = load_snapshot(argv[i]);
            if (!same_geometry(first, next))
                throw std::invalid_argument("all frames must have the same viewport, mesh geometry, and textures");
            render_to(renderer, next, argv[i + 1]);
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "native_scene_renderer: " << error.what() << '\n';
        return 1;
    }
}

}  // namespace
}  // namespace native_scene

#ifdef _WIN32
int wmain(int argc, wchar_t** argv) {
#else
int main(int argc, char** argv) {
#endif
    return native_scene::run(argc, argv);
}
