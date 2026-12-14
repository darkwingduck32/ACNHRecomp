#include "render.h"
#include "shoreline_foam_clip.h"
#include "viewer_texture_staging.h"
#include "sky_capture/park_probe_surface.h"
#include "sky_capture/park_probe_terrain_state.h"
#ifdef _WIN32
#include "viewer_status_card.h"
#endif

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <vector>

namespace {

using native_scene::Instance;
using native_scene::DrumParameters;
using native_scene::Mesh;
using native_scene::OffscreenRenderer;
using native_scene::RenderedFrame;
using native_scene::Texture;
using Rgba = std::array<std::uint8_t, 4>;

constexpr std::array<float, 16> identity{
    1, 0, 0, 0,
    0, 1, 0, 0,
    0, 0, 1, 0,
    0, 0, 0, 1,
};
constexpr Rgba black{0, 0, 0, 255};
constexpr Rgba red{255, 0, 0, 255};
constexpr Rgba green{0, 255, 0, 255};
constexpr Rgba blue{0, 0, 255, 255};
constexpr Rgba yellow{255, 255, 0, 255};

void require(bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

Instance place(std::uint32_t mesh, Rgba color, float x, float depth) {
    return {mesh, {color[0] / 255.0f, color[1] / 255.0f, color[2] / 255.0f, color[3] / 255.0f},
            {1, 0, 0, x, 0, 1, 0, 0, 0, 0, 1, depth}};
}

Rgba pixel(const RenderedFrame& frame, std::size_t x, std::size_t y) {
    const auto offset = (y * frame.width + x) * 4;
    return {frame.rgba.at(offset), frame.rgba.at(offset + 1),
            frame.rgba.at(offset + 2), frame.rgba.at(offset + 3)};
}

void test_menu_model_preview() {
    const Mesh triangle{.positions = {{-.35f, -.6f, 0}, {.35f, -.6f, 0}, {0, .6f, 0}}, .indices = {0, 1, 2}};
    const Texture background{1, 1, {255, 255, 0, 255}};
    OffscreenRenderer renderer(96, 96, std::span(&triangle, 1), std::span(&background, 1), {.shadows = true});
    const native_scene::Sprite backdrop{0, {0, 0, 1, 1}, {0, 0, 1, 1}, {1, 1, 1, 1}};
    const std::array world{place(0, green, .4f, .1f)};
    const std::array model{place(0, red, 0.f, .5f)};
    auto camera = identity;
    camera[3] = .4f;
    const native_scene::MenuPreviewDraw preview{camera, model, {}};
    const auto frame = renderer.render(identity, world, {}, {}, {}, std::span(&backdrop, 1),
        {}, {}, 0, {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, nullptr, {}, {}, nullptr, {},
        nullptr, {}, nullptr, {}, {}, &preview);
    require(frame.report.menu_preview_draws == 1 && pixel(frame, 67, 48) == red && pixel(frame, 24, 48) == yellow,
            "the independent preview camera or depth changed the HUD or clipped its model");
}

void test_streamed_texture_sharing() {
    const Mesh repeat{
        .positions = {{-.35f, -.45f, 0}, {.35f, -.45f, 0}, {0, .45f, 0}},
        .indices = {0, 1, 2},
        .texcoords = {{1.25f, .5f}, {1.25f, .5f}, {1.25f, .5f}},
        .texture = 0,
    };
    auto clamp = repeat;
    clamp.texture = 1;
    const Texture colors{2, 1, {255, 0, 0, 255, 0, 255, 0, 255}};
    auto clamped = colors;
    clamped.clamp = true;
    const std::array textures{colors};
    OffscreenRenderer renderer(128, 96, std::span(&repeat, 1), textures);
    const native_scene::StreamedTextureDigest digest{7};
    const std::array pair_digests{digest, digest};
    const auto first = renderer.register_asset({.meshes = {repeat, clamp}, .textures = {colors, clamped}},
                                               pair_digests);
    const auto first_use = renderer.streamed_asset_usage();
    require(first_use.reused_textures == 1, "textures in one streamed batch did not share their image");
    const auto second = renderer.register_asset({.meshes = {repeat, clamp}, .textures = {colors, clamped}},
                                                pair_digests);
    const auto second_use = renderer.streamed_asset_usage();
    require(second == first + 2 && second_use.reused_textures == 3 &&
            second_use.bytes - first_use.bytes + colors.rgba.size() == first_use.bytes,
            "shared streamed textures were charged again or changed mesh IDs");

    const Rgba white{255, 255, 255, 255};
    const std::array instances{place(first, white, -.5f, .2f), place(second + 1, white, .5f, .2f)};
    const auto frame = renderer.render(identity, instances);
    require(pixel(frame, 32, 48) == red && pixel(frame, 96, 48) == green,
            "shared streamed image lost its independent repeat and clamp samplers");
    auto srgb = colors;
    srgb.srgb = true;
    renderer.register_asset({.meshes = {repeat}, .textures = {srgb}}, std::span(&digest, 1));
    require(renderer.streamed_asset_usage().reused_textures == second_use.reused_textures,
            "streamed image reuse ignored its Vulkan format");

    const std::vector<uint8_t> red_block{0, 0xf8, 0, 0, 0, 0, 0, 0};
    const std::vector<uint8_t> blue_block{0x1f, 0, 0, 0, 0, 0, 0, 0};
    const Texture compressed{.width = 4, .height = 4, .rgba = red_block, .srgb = true,
        .lower_mips = {red_block, blue_block}, .bc1 = true};
    if (!renderer.supports_streamed_block_texture(compressed)) return;
    uint64_t staged_bytes = 0;
    size_t submissions = 0;
    bool staged = false;
    for (size_t attempt = 0; attempt < 12 && !staged; ++attempt) {
        const auto progress = renderer.stage_asset_textures(std::span(&compressed, 1), std::span(&digest, 1), 16);
        if (progress.submitted_bytes) {
            require(progress.submitted_bytes == (submissions == 0 ? 16 : 8),
                    "the streamed BC1 batch failed to pack adjacent mips within the allowance");
            ++submissions;
        }
        staged = progress.ready;
        staged_bytes += progress.submitted_bytes;
        renderer.render(identity, instances);
    }
    require(staged && staged_bytes == 24 && submissions == 2, "streamed BC1 staging lost a mip or used an extra batch");
    auto minified = repeat;
    minified.texcoords = {{0, 0}, {1024, 0}, {0, 1024}};
    const auto compressed_id = renderer.register_asset({.meshes = {repeat, minified}, .textures = {compressed}},
                                                       std::span(&digest, 1));
    require(renderer.streamed_asset_usage().reused_textures == second_use.reused_textures,
            "streamed image reuse confused BC1 with uncompressed sRGB");
    const std::array compressed_instances{place(compressed_id, white, -.5f, .2f),
                                          place(compressed_id + 1, white, .5f, .2f)};
    const auto compressed_frame = renderer.render(identity, compressed_instances);
    require(pixel(compressed_frame, 32, 48) == red && pixel(compressed_frame, 96, 48) == blue,
            "streamed BC1 sampling lost the base image or final authored mip");
}

void test_sliced_asset_texture() {
    const Mesh panel{
        .positions = {{-.8f, -.8f, 0}, {.8f, -.8f, 0}, {.8f, .8f, 0}, {-.8f, .8f, 0}},
        .indices = {0, 1, 2, 0, 2, 3},
        .texcoords = {{0, 0}, {1, 0}, {1, 1}, {0, 1}},
        .texture = 0,
    };
    const Texture bootstrap{1, 1, {255, 0, 0, 255}};
    Texture stripe{3, 11, {}};
    for (uint8_t row = 0; row < stripe.height; ++row)
        for (size_t x = 0; x < stripe.width; ++x)
            stripe.rgba.insert(stripe.rgba.end(), {static_cast<uint8_t>(12 * row), 255, static_cast<uint8_t>(20 * x), 255});
    stripe.lower_mips.emplace_back(20, 255);
    OffscreenRenderer renderer(128, 96, std::span(&panel, 1), std::span(&bootstrap, 1));
    const native_scene::Scene asset{.meshes = {panel}, .textures = {stripe}};
    const std::array<native_scene::StreamedTextureDigest, 1> digests{{{1, 8}}};
    const Rgba white{255, 255, 255, 255};
    const auto existing = std::array{place(0, white, 0, .2f)};
    const auto existing_pixels = renderer.render(identity, existing).rgba;

    auto progress = renderer.stage_asset_textures(asset.textures, digests, 11);
    require(!progress.ready && !progress.submitted_bytes, "an RGBA row exceeded its slice allowance");
    progress = renderer.stage_asset_textures(asset.textures, digests, 24);
    require(!progress.ready && progress.submitted_bytes == 24, "the first RGBA slice did not fill two rows");
    require(!renderer.register_staged_texture(stripe, digests.front()),
            "an overlay exposed an unfinished transfer");
    renderer.discard_staged_asset_textures();
    const auto ordinary = renderer.register_asset(asset);
    const auto expected = renderer.render(identity, std::array{place(ordinary, white, 0, .2f)}).rgba;
    const auto before = renderer.streamed_asset_usage();
    size_t submitted = 0;
    size_t submissions = 0;
    for (size_t attempt = 0; attempt < 30; ++attempt) {
        progress = renderer.stage_asset_textures(asset.textures, digests, 32);
        require(progress.submitted_bytes <= 32, "the staged transfer bypassed its frame allowance");
        if (progress.submitted_bytes) ++submissions;
        submitted += progress.submitted_bytes;
        if (progress.ready) break;
        require(renderer.render(identity, existing).rgba == existing_pixels,
                "the private slice changed an existing mesh or texture slot");
    }
    require(progress.ready && submitted == native_scene::texture_storage_bytes(stripe) && submissions == 6 &&
            renderer.streamed_asset_usage().bytes == before.bytes,
            "the canceled or unpublished slices altered the published cache");
    const auto overlay = renderer.register_staged_texture(stripe, digests.front());
    require(overlay.has_value() && renderer.streamed_asset_usage().bytes - before.bytes == submitted,
            "the staged overlay was not published or was charged twice");
    const auto alias = renderer.register_staged_texture(stripe, digests.front());
    require(alias && *alias != *overlay && renderer.streamed_asset_usage().bytes - before.bytes == submitted,
            "an overlay copy did not reuse its installed image");
    native_scene::Sprite sprite{*overlay, {0, 0, 1, 1}, {0, 0, 1, 1}, {1, 1, 1, 1}};
    const auto actual = renderer.render(identity, {}, {}, {}, {}, std::span(&sprite, 1));
    sprite.texture = renderer.register_texture(stripe);
    const auto synchronous = renderer.render(identity, {}, {}, {}, {}, std::span(&sprite, 1));
    require(actual.rgba == synchronous.rgba && actual.report.sprite_draws == 1,
            "staging changed the overlay's rendered texture");

    const auto before_mesh = renderer.streamed_asset_usage();
    const auto published = renderer.register_asset(asset, digests);
    require(published == ordinary + 1 &&
            renderer.streamed_asset_usage().bytes - before_mesh.bytes + submitted == before.bytes &&
            renderer.render(identity, std::array{place(published, white, 0, .2f)}).rgba == expected,
            "publishing the uploaded slices changed the mesh slot or texture");
    const auto cache_hit = renderer.stage_asset_textures(asset.textures, digests, 1);
    require(cache_hit.ready && !cache_hit.submitted_bytes, "the same installed image was streamed again");
}

void test_sliced_asset_geometry() {
    const Mesh panel{
        .positions = {{-.35f, -.5f, 0}, {.35f, -.5f, 0}, {0, .5f, 0}},
        .indices = {0, 1, 2},
        .texcoords = {{0, 0}, {1, 0}, {.5f, 1}},
        .texture = 0,
    };
    const Texture colors{1, 1, {255, 0, 0, 255}};
    OffscreenRenderer renderer(128, 96, std::span(&panel, 1), std::span(&colors, 1));
    auto large = panel;
    constexpr uint32_t vertex_offset = 200000;
    large.positions.insert(large.positions.begin(), vertex_offset, {-4.f, -4.f, 0.f});
    large.texcoords.insert(large.texcoords.begin(), vertex_offset, {0, 0});
    large.indices = {vertex_offset, vertex_offset + 1, vertex_offset + 2};
    auto second = panel;
    second.texture = 1;
    const native_scene::Scene asset{.meshes = {std::move(large), second}, .textures = {colors, Texture{1, 1, {0, 255, 0, 255}}}};
    const Rgba white{255, 255, 255, 255};
    const auto render_pair = [&](uint32_t first) {
        return renderer.render(identity, std::array{place(first, white, -.5f, .2f), place(first + 1, white, .5f, .2f)});
    };
    const auto direct_slot = renderer.register_asset(asset);
    const auto direct = render_pair(direct_slot);
    require(pixel(direct, 32, 48) == red && pixel(direct, 96, 48) == green,
            "large geometry fixture did not exercise the high-index vertex and next mesh");

    constexpr size_t allowance = 4 * 1024 * 1024;
    const auto published = renderer.streamed_asset_usage().bytes;
    const auto canceled = renderer.stage_asset_geometry(asset.meshes, 0, 4096);
    require(canceled.ticket && canceled.copied_bytes && !canceled.ready, "geometry did not start in a private buffer");
    renderer.discard_staged_asset_geometry(canceled.ticket);
    auto stage = renderer.stage_asset_geometry(asset.meshes, 0, allowance);
    require(stage.ticket != canceled.ticket && stage.copied_bytes <= allowance && !stage.ready,
            "oversized geometry did not respect the first frame allowance");
    const auto rejected = [&](const native_scene::Scene& candidate, uint64_t ticket) {
        try {
            renderer.register_asset(candidate, {}, ticket);
        } catch (const std::invalid_argument&) {
            return true;
        }
        return false;
    };
    require(rejected(asset, stage.ticket) && render_pair(direct_slot).rgba == direct.rgba,
            "incomplete geometry was published or disturbed resident draws");
    stage = renderer.stage_asset_geometry(asset.meshes, stage.ticket, allowance);
    require(stage.ready && stage.copied_bytes <= allowance && renderer.streamed_asset_usage().bytes == published,
            "completed private geometry was charged to the public asset before registration");
    const native_scene::Scene copy = asset;
    require(rejected(copy, stage.ticket), "an unrelated mesh took ownership of staged geometry");
    const auto staged_slot = renderer.register_asset(asset, {}, stage.ticket);
    require(staged_slot == direct_slot + asset.meshes.size() && render_pair(staged_slot).rgba == direct.rgba &&
            renderer.streamed_asset_usage().bytes == 2 * published,
            "staged geometry changed the index offsets, appearance or accounting at publication");
}

void test_shared_texture_staging() {
    using native_scene::LiveTextureLane;
    using native_scene::StreamedTextureDigest;
    const Mesh panel{.positions = {{-.35f, -.5f, 0}, {.35f, -.5f, 0}, {0, .5f, 0}}, .indices = {0, 1, 2},
                     .texcoords = {{0, 0}, {1, 0}, {.5f, 1}}, .texture = 0};
    const Texture lower{2, 2, {255, 0, 0, 255, 255, 0, 0, 255, 255, 0, 0, 255, 255, 0, 0, 255}};
    const Texture upper{2, 2, {0, 255, 0, 255, 0, 255, 0, 255, 0, 255, 0, 255, 0, 255, 0, 255}};
    const std::array<StreamedTextureDigest, 1> lower_key{{{9}}}, upper_key{{{10}}}, canceled_key{{{11}}}, shore_key{{{12}}};
    OffscreenRenderer renderer(128, 96, std::span(&panel, 1), std::span(&lower, 1));
    native_scene::LiveTextureStaging staging(renderer);
    const auto speculative = LiveTextureLane::speculative_objects;
    const auto flush = [&] { renderer.render(identity, {}); };
    require(staging.advance(speculative, std::span(&lower, 1), lower_key, 8).submitted_bytes == 8,
            "speculative image did not begin a partial upload");
    flush();
    require(staging.advance(LiveTextureLane::objects, std::span(&upper, 1), upper_key, 16).submitted_bytes == 16,
            "the visible image had to wait for the speculative image");
    flush();
    require(staging.advance(LiveTextureLane::objects, std::span(&upper, 1), upper_key, 8).ready,
            "the visible image did not finish first");
    const auto visible = renderer.register_asset({.meshes = {panel}, .textures = {upper}}, upper_key);
    staging.release(LiveTextureLane::objects);
    require(staging.advance(speculative, std::span(&lower, 1), lower_key, 8).submitted_bytes == 8,
            "the suspended image could not resume");
    flush();
    require(staging.advance(speculative, std::span(&lower, 1), lower_key, 0).ready &&
            staging.advance(LiveTextureLane::world, std::span(&lower, 1), lower_key, 0).ready,
            "resuming a suspended image recopied its first slice or prevented sharing");
    staging.release(speculative);
    require(staging.advance(LiveTextureLane::world, std::span(&lower, 1), lower_key, 0).ready,
            "releasing one lane discarded another lane's private image");
    const auto resumed = renderer.register_asset({.meshes = {panel}, .textures = {lower}}, lower_key);
    const Rgba white{255, 255, 255, 255};
    const auto frame = renderer.render(identity, std::array{place(visible, white, -.5f, .2f), place(resumed, white, .5f, .2f)});
    require(pixel(frame, 32, 48) == green && pixel(frame, 96, 48) == red,
            "interleaved slices changed texture contents at publication");

    require(staging.advance(speculative, std::span(&lower, 1), canceled_key, 8).submitted_bytes == 8,
            "the cancellable image did not start");
    flush();
    require(staging.advance(LiveTextureLane::shoreline, std::span(&upper, 1), shore_key, 8).submitted_bytes == 8,
            "the suspended candidate occupied the shoreline transfer");
    staging.pause_background();
    require(!staging.owns(speculative) && staging.owns(LiveTextureLane::world) && staging.owns(LiveTextureLane::shoreline),
            "entering a transition lost a retained lane or kept a suspended speculative image");
    flush();
    require(staging.advance(LiveTextureLane::shoreline, std::span(&upper, 1), shore_key, 8).submitted_bytes == 8,
            "canceling speculative work interrupted the shoreline transfer");
    flush();
    require(staging.advance(speculative, std::span(&lower, 1), canceled_key, 16).submitted_bytes == 16,
            "an abandoned image retained its partial upload");
    staging.release(speculative);
    staging.release(LiveTextureLane::world);
    staging.release(LiveTextureLane::shoreline);
}

void require_rejected_frame(OffscreenRenderer& renderer, const std::array<float, 16>& camera,
                            std::span<const Instance> instances) {
    try {
        renderer.render(camera, instances);
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error("invalid frame accepted");
}

void run() {
    constexpr std::uint32_t width = 128;
    constexpr std::uint32_t height = 96;
    const std::vector<std::array<float, 3>> positions{{-.35f, -.45f, 0}, {.35f, -.45f, 0}, {0, .45f, 0}};
    std::vector<Mesh> meshes{{positions, {0, 1, 2}}, {positions, {1, 2, 0}}};
    OffscreenRenderer renderer(width, height, meshes);
    meshes.clear();
    require(!renderer.device_name().empty(), "missing Vulkan device name");

    const std::array first_instances{
        place(0, red, -.5f, .2f),
        place(0, green, -.5f, .8f),
        place(1, blue, .5f, .4f),
        place(0, yellow, .5f, .4f),
    };
    const auto first = renderer.render(identity, first_instances);
    require(first.width == width && first.height == height &&
                first.rgba.size() == width * height * 4,
            "unexpected RGBA image dimensions");
    require(first.report.meshes == 2 && first.report.instances == 4 &&
                first.report.draws == 3 && first.report.triangles == 4,
            "unexpected first frame draw counts");
    require(pixel(first, 32, 48) == red, "near instance did not occlude far instance");
    require(pixel(first, 96, 48) == blue, "first equal-depth instance did not win");

    auto moved_camera = identity;
    moved_camera[3] = .25f;
    std::vector second_instances{
        place(0, green, -.25f, .2f),
        place(0, red, -.25f, .8f),
        place(0, yellow, .25f, .4f),
        place(1, blue, .25f, .4f),
    };
    second_instances.resize(260, place(1, red, 4, .2f));
    const auto second = renderer.render(moved_camera, second_instances);
    require(second.report.instances == 260 && second.report.draws == 2 &&
                second.report.triangles == 260,
            "unexpected grown frame draw counts");
    require(second.report.instance_capacity >= second_instances.size() &&
                second.report.instance_capacity > first.report.instance_capacity,
            "instance buffer did not grow");
    require(pixel(second, 32, 48) == black && pixel(second, 64, 48) == green,
            "frame did not apply updated camera and models");
    require(pixel(second, 96, 48) == yellow, "updated equal-depth order was lost");
    require(pixel(first, 32, 48) == red, "first image was overwritten by second readback");

    const auto cleared = renderer.render(identity, {});
    require(cleared.report.instances == 0 && cleared.report.draws == 0 && cleared.report.triangles == 0 &&
                cleared.report.instance_capacity == second.report.instance_capacity,
            "empty frame did not reuse its resources");
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x)
            require(pixel(cleared, x, y) == black, "empty frame did not clear a previous pixel");
    }

    const std::array invalid_instance{place(2, red, 0, .5f)};
    require_rejected_frame(renderer, identity, invalid_instance);
    auto invalid_camera = identity;
    invalid_camera[0] = std::numeric_limits<float>::quiet_NaN();
    require_rejected_frame(renderer, invalid_camera, first_instances);

    const auto repeated = renderer.render(identity, first_instances);
    require(repeated.report.instance_capacity == second.report.instance_capacity,
            "instance buffer shrank after a smaller frame");
    require(repeated.rgba == first.rgba, "original frame changed after reuse");
}

void test_textures() {
    constexpr std::uint32_t width = 128, height = 96;
    constexpr float left = 16.5f / width * 2 - 1;
    constexpr float right = 112.5f / width * 2 - 1;
    constexpr float top = 16.5f / height * 2 - 1;
    constexpr float bottom = 80.5f / height * 2 - 1;
    const Mesh textured{
        {{left, top, 0}, {right, top, 0}, {left, bottom, 0}, {right, bottom, 0}},
        {0, 1, 2, 1, 3, 2},
        {{0, 0}, {1, 0}, {0, 1}, {1, 1}},
        0,
    };
    const Mesh flat{{{-.12f, -.12f, 0}, {.12f, -.12f, 0}, {0, .12f, 0}}, {0, 1, 2}};
    const Mesh corner{
        {{0, 0, 0}, {-.95f, -.95f, 0}, {-.5f, -.95f, 0}, {-.95f, -.5f, 0}},
        {1, 2, 3},
        {{.25f, .25f}, {.75f, .25f}, {.75f, .25f}, {.75f, .25f}},
        0,
    };
    std::array meshes{flat, textured, corner};
    const Texture red_green{
        2, 2,
        {255, 0, 0, 255, 0, 255, 0, 255,
         0, 255, 0, 255, 255, 0, 0, 255},
    };
    std::array textures{red_green};

    auto require_invalid = [](const Mesh& mesh, const Texture& texture) {
        try {
            OffscreenRenderer renderer(width, height, std::span(&mesh, 1), std::span(&texture, 1));
        } catch (const std::invalid_argument&) {
            return;
        }
        throw std::runtime_error("invalid textured scene accepted");
    };
    auto bad_mesh = textured;
    bad_mesh.texture = 1;
    require_invalid(bad_mesh, red_green);
    bad_mesh = textured;
    bad_mesh.texcoords.pop_back();
    require_invalid(bad_mesh, red_green);
    bad_mesh = textured;
    bad_mesh.texcoords[0][1] = std::numeric_limits<float>::quiet_NaN();
    require_invalid(bad_mesh, red_green);
    auto bad_texture = red_green;
    bad_texture.rgba.pop_back();
    require_invalid(textured, bad_texture);
    bad_texture = red_green;
    bad_texture.width = 8193;
    require_invalid(textured, bad_texture);

    OffscreenRenderer renderer(width, height, meshes, textures);
    textures[0].rgba.clear();
    meshes[1].texcoords.clear();
    const auto paint = place(1, {255, 128, 255, 128}, 0, .4f);
    const auto foreground = place(0, blue, 0, .2f);
    const auto accent = place(2, {255, 255, 255, 255}, 0, .25f);
    const auto first = renderer.render(identity, std::array{paint, accent, foreground});
    constexpr Rgba tinted_red{255, 0, 0, 128};
    constexpr Rgba tinted_green{0, 128, 0, 128};
    require(first.report.draws == 3 && first.report.triangles == 4, "textured draw counts");
    require(pixel(first, 40, 32) == tinted_red && pixel(first, 88, 32) == tinted_green &&
                pixel(first, 40, 64) == tinted_green && pixel(first, 88, 64) == tinted_red,
            "texture UV, row ordering, or instance modulation is incorrect");
    require(pixel(first, 64, 48) == blue, "flat foreground did not occlude texture");
    require(pixel(first, 8, 8) == green && pixel(first, 27, 12) == black,
            "packed mesh did not use its own vertex, index, and UV streams");
    const auto second = renderer.render(identity, std::array{foreground, accent, paint});
    require(first.rgba == second.rgba, "mixed textured and flat output changed after fenced reuse");
}

void test_park_sky_atmosphere(bool deferred = false) {
    constexpr std::array<float, 16> camera{
        1, 0, 0, 0,
        0, 1, 0, 0,
        0, 0, -1.001f, -.1f,
        0, 0, -1.f, 0,
    };
    const Mesh marker{{{-.35f, -.35f, 0}, {.35f, -.35f, 0}, {0, .35f, 0}}, {0, 1, 2}};
    const std::array instances{place(0, red, 0, -2.f)};
    const Texture fallback{1, 1, {255, 255, 255, 255}};
    auto ground = marker;
    ground.grass = native_scene::GrassTextures{0, 1};
    const std::array bootstrap{marker, ground};
    const std::array textures{fallback, Texture{1, 1, {255, 255, 255, 255}, true, true}};
    OffscreenRenderer renderer(64, 64, bootstrap, textures,
                               {.reflection_probe = true, .park_surfaces = true, .defer_outdoor_probe = deferred});
    const native_scene::ParkSkyAtmosphere daytime{
        {{10.f, .0349616371f, .187979534f, 0.f}, {-.150993526f, -.985023797f, -.0832404718f, 0.f}},
        {81.3554993f, 75.7584076f, 62.0257645f, 0.f},
        {-.138583899f, 0.f, 0.f, 0.f},
        {10.5677748f, 9.51099777f, 6.60283232f, 10.5677748f},
        {-.400652587f, -.693378448f, -.598918855f, 0.f},
        {.349616379f, .655626655f, 1.f, .1f},
        {0, .15f, 103.957977f, 0},
        {0, 0, 0, 0},
    };
    const auto render = [&](const native_scene::ParkSkyAtmosphere& sky) {
        return renderer.render(camera, instances, {}, {}, {}, {}, {}, {}, 0, {}, {}, sky);
    };
    const auto clean = renderer.render(camera, instances);
    const std::optional<native_scene::ParkSkyAtmosphere> outdoor{daytime};
    const std::optional<native_scene::ParkProbeSkyState> probe{
        native_scene::ParkProbeSkyState{{0, 20, 0}, {721.8368f, -31.431412f, -123.826904f}, 1.f, 2.5f}};
    const native_scene::ParkProbeTerrainInputs inputs{
        outdoor, probe, std::nullopt, std::nullopt, std::nullopt, std::nullopt, std::nullopt};
    require(!renderer.prewarm_outdoor_scene(identity, inputs, {}, {}), "non-perspective view warmed outdoor resources");
    const auto warmed = renderer.prewarm_outdoor_scene(camera, inputs, {}, {});
    require(warmed.sky && warmed.probe_targets && !warmed.probe_terrain && !warmed.park_materials &&
            !renderer.prewarm_outdoor_scene(camera, inputs, {}, {}), "outdoor prewarm repeated or created unused resources");
    const auto sky = render(daytime);
    require(sky.report.sky_drawn && pixel(sky, 5, 5) != black && pixel(sky, 5, 5) != pixel(sky, 50, 30),
            "authored atmosphere did not shade a perspective background");
    require(pixel(clean, 32, 32) == red && pixel(sky, 32, 32) == red,
            "the sky changed opaque foreground coverage");
    require(render(daytime).rgba == sky.rgba, "the cached lookup changed an unchanged atmosphere");
    auto later = daytime;
    later.scatter.sun_direction = {-.7f, -.1f, -.7071068f, 0.f};
    require(render(later).rgba != sky.rgba, "the sky ignored an updated sun direction");
    require(renderer.render(camera, instances).rgba == clean.rgba,
            "unpublished sky state leaked into a later frame");

    native_scene::ParkCloudAsset cloud_asset{};
    native_scene::ParkCloudGeometry quad;
    quad.vertices = {
        {{-8, -8, -10}, {0, 0}, {0, 0}, 1}, {{8, -8, -10}, {1, 0}, {0, 0}, 1},
        {{8, 8, -10}, {1, 1}, {0, 0}, 1}, {{-8, 8, -10}, {0, 1}, {0, 0}, 1},
    };
    quad.indices = {0, 1, 2, 0, 2, 3, 2, 1, 0, 3, 2, 0};
    cloud_asset.geometry.fill(quad);
    cloud_asset.textures.fill({1, 1, {0, 0, 0, 0}});
    cloud_asset.textures[3] = {2, 1, {255, 0, 0, 0, 255, 0, 0, 255}};
    cloud_asset.fingerprints = {11, 22, 33, 44};
    renderer.register_park_clouds(cloud_asset);
    native_scene::ParkCloudState clouds{.fingerprints = cloud_asset.fingerprints};
    clouds.transform = {{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}}};
    clouds.uv[0] = {1, 0, 0, 1};
    clouds.material[3] = {.9f, .3f, .12f, 1};
    clouds.material[5] = {1, 0, 0, 0};
    clouds.edge_controls[2] = 1;
    const auto show_clouds = [&](std::optional<native_scene::SceneTone> tone = std::nullopt) {
        return renderer.render(camera, instances, {}, {}, {}, {}, {}, {}, 0, {}, {}, daytime, clouds, tone);
    };
    const auto covered = show_clouds();
    require(covered.report.clouds_drawn && covered.rgba != sky.rgba && pixel(covered, 32, 32) == red,
            "the cloud pass did not preserve opaque foreground");
    const auto resolved = show_clouds(native_scene::SceneTone{});
    if (resolved.report.sky_tone_applied) {
        require(resolved.rgba != covered.rgba && pixel(resolved, 32, 32) == red,
                "sky tone did not preserve the opaque foreground");
        require(show_clouds(native_scene::SceneTone{-.5f, .8f}).rgba != resolved.rgba,
                "sky tone ignored updated exposure and saturation");
    } else {
        require(resolved.rgba == covered.rgba, "unsupported sky tone changed the display fallback");
    }
    require(show_clouds().rgba == covered.rgba, "a missing tone inherited the previous frame's controls");
    clouds.transform[0][3] = 1000.f;
    require(show_clouds().rgba == covered.rgba, "the wider sky camera did not recenter the CloudVR model");
    clouds.uv[1][0] = .5f;
    require(show_clouds().rgba != covered.rgba, "the cloud ignored its animated UV origin");
    ++clouds.fingerprints[3];
    require(!show_clouds().report.clouds_drawn && show_clouds().rgba == sky.rgba,
            "the cloud ignored an unavailable source texture");

    const auto reflection = [&](uint64_t frame) {
        return renderer.render(camera, instances, {}, {}, {}, {}, {}, {}, frame, {}, {}, daytime, {}, {}, {}, probe);
    };
    for (uint32_t face = 0; face < native_scene::park_probe_face_count; ++face) {
        const auto rendered = reflection(face + 1);
        require(rendered.report.reflection_cube_face == face && !rendered.report.reflection_atlas_updated,
                "a prewarmed reflection skipped a face or published a partial cube");
    }
    require(reflection(7).report.reflection_atlas_updated, "a prewarmed reflection cube did not publish after six faces");

    const native_scene::Texture normal{.width = 4, .height = 4, .rgba = std::vector<uint8_t>(16), .bc5_signed = true};
    if (!renderer.supports_streamed_block_texture(normal)) return;
    auto moving = marker;
    moving.texture = 0;
    moving.texcoords = {{0, 0}, {1, 0}, {.5f, 1}};
    moving.surface_normals.assign(3, {0, 0, 1});
    moving.surface_tangents.assign(3, {1, 0, 0, 1});
    const native_scene::ProbeTerrainMaterial terrain_material{.04f, 0, 1};
    renderer.register_park_probe_terrain({
        .cliff = {moving, fallback, normal, fallback, terrain_material},
        .grass = {moving, normal, fallback, fallback, fallback, terrain_material,
                  {{{1, 0, 0, 0}, {1, 0, 0, 0}}}, 1, 0},
    });
    moving.skin.assign(3, native_scene::SkinInfluence{{1, 0, 0, 0}, {255, 0, 0, 0}});
    moving.joint_count = 2;
    moving.indices = {0, 1, 2, 2, 1, 0};
    moving.park_surface = native_scene::ParkSurfaceMaterial{.albedo = 0, .normal = 1, .mix = 2, .roughness_channel = 2,
        .dielectric_f0 = .04f, .ambient = 1.f, .probe_roughness_floor = .55f};
    const Texture albedo{.width = 1, .height = 1, .rgba = {200, 80, 30, 255}, .srgb = true};
    const Texture mix{1, 1, {0, 0, 192, 255}};
    const auto first = renderer.register_asset({.meshes = {moving}, .textures = {albedo, normal, mix}});
    constexpr Rgba white{255, 255, 255, 255};
    auto furniture = place(first, white, 0, -2.f);
    furniture.palette_offset = 0;
    const native_scene::OutdoorLighting light{{1, 1, 1, 1}, {1, 1, 1, 1}, {1, 1, 1, 1}, {0, 0, -1}, 3, 1};
    native_scene::ParkProbeSurfaceState surface{};
    surface.light_grid.cell_size = {1, 1, 1};
    surface.light_grid.cell_count = {1, 1, 1};
    const native_scene::ParkFacadeControls facade{.direct_compensation = 1, .feature_albedo = 1};
    const native_scene::GrassParameters grass{{1, 0, 0, 0}, {0, 0, 1, 0}, {1, 1, 0, 0}, {1, 1, 0, 0}, 0};
    const native_scene::HouseEntranceEnvironment entrance{.dark_fog_plane = {0, 0, -1, 0},
        .sun_direction = {0, 0, -1, 0}, .scatter_range = {1, 0, 0, 0}};
    const native_scene::ParkProbeTerrainInputs full_inputs{
        outdoor, probe, std::optional{surface}, std::optional{light}, std::optional{grass},
        std::optional{DrumParameters{}}, std::optional{entrance}};
    require(renderer.prewarm_outdoor_scene(camera, full_inputs, {}, facade).probe_atlas,
            "loading did not finish the first exterior terrain reflection");
    require(!renderer.prewarm_outdoor_scene(camera, full_inputs, {}, facade).probe_atlas,
            "a warm exterior started another synchronous reflection cycle");
    const auto pose = [&](float x, uint64_t id = 14) {
        const std::array palette{place(0, white, 0, 0).model, place(0, white, x, 0).model};
        return renderer.render(camera, std::span(&furniture, 1), DrumParameters{}, palette, grass, {}, {}, light,
                               id, {}, entrance, daytime, {}, {}, {}, probe, surface, facade);
    };
    if (deferred) {
        const auto advance = [&](uint64_t id) { return renderer.advance_outdoor_probe(full_inputs, {}, id); };
        const auto rendered = pose(-1.1f, 8).report;
        require(rendered.park_surface_draws == 1 && !rendered.reflection_cube_face && !rendered.reflection_atlas_updated &&
                !advance(7), "warm reflections ran inside a live frame or used an older presentation");
        const auto first_step = advance(8);
        require(first_step && first_step->reflection_cube_face == 0 && first_step->reflection_terrain_drawn && !advance(8),
                "the same presentation advanced more than one probe face");
        require(pose(-1.1f, 9).report.park_surface_draws == 1, "a budget pause dropped the previous atlas");
        for (uint64_t id = 10; id <= 14; ++id) {
            const auto visible = pose(-1.1f, id).report;
            const auto step = advance(id);
            require(visible.park_surface_draws == 1 && !visible.reflection_cube_face && step &&
                    step->reflection_cube_face == id - 9 && !step->reflection_atlas_updated,
                    "a deferred cycle lost a face after a budget pause or published a partial cube");
        }
        pose(-1.1f, 15);
        const auto published = advance(15);
        require(published && published->reflection_atlas_updated && !published->reflection_cube_face,
                "the complete deferred cube did not publish");
        pose(-1.1f, 16);
        renderer.render(camera, {});
        require(!advance(16) && pose(-1.1f, 30).report.park_surface_draws == 1,
                "a loading card retained a probe request or discarded the displayed atlas");
        const auto returned = advance(30);
        require(returned && returned->reflection_cube_face == 0, "a probe resumed a partial outdoor cycle through loading");
        return;
    }
    for (uint64_t id = 8; id < 14; ++id) {
        const auto first_view = pose(-1.1f, id).report;
        require(first_view.reflection_terrain_drawn && first_view.park_surface_draws == 1,
                "exterior materials fell back while the next reflection was incomplete");
    }
    const auto left = pose(-1.1f);
    const auto right = pose(1.1f);
    require(left.report.reflection_atlas_updated && left.report.park_surface_draws == 1 &&
            right.report.park_surface_draws == 1, "animated furniture fixture did not enable the shared Park material");
    require(pixel(left, 14, 32) != pixel(right, 14, 32) && pixel(left, 50, 32) != pixel(right, 50, 32),
            "opaque Park furniture did not follow the current bone palette");
    require(pose(-1.1f).rgba == left.rgba, "Park furniture retained the preceding frame's pose");
    require(renderer.render(camera, {}).report.park_surface_draws == 0,
            "outdoor materials leaked into the loading card");
    require(pose(-1.1f, 30).report.park_surface_draws == 1,
            "returning outside drew fallback materials after the loading card");
    for (uint64_t id = 50; id < 56; ++id) reflection(id);
    require(reflection(56).report.reflection_atlas_updated && pose(-1.1f, 57).report.park_surface_draws == 1,
            "an incomplete outdoor input replaced the last terrain atlas with a sky-only reflection");
}

void test_frustum_culling() {
    constexpr std::uint32_t width = 128, height = 96;
    const std::vector<std::array<float, 3>> positions{{-.35f, -.45f, 0}, {.35f, -.45f, 0}, {0, .45f, 0}};
    const std::array<Mesh, 2> meshes{{{positions, {0, 1, 2}}, {positions, {1, 2, 0}}}};
    auto rotated = place(1, blue, -1.12f, .15f);
    constexpr float diagonal = .70710678f;
    rotated.model[0] = diagonal;
    rotated.model[1] = -diagonal;
    rotated.model[4] = diagonal;
    rotated.model[5] = diagonal;
    const std::array instances{
        place(0, red, -.5f, .25f),
        place(0, green, 4, .2f),
        place(1, blue, .5f, .45f),
        place(0, yellow, .5f, .45f),
        place(0, red, 1.15f, .2f),
        place(0, green, -.5f, -.1f),
        place(0, green, -.5f, 1.4f),
        rotated,
    };
    OffscreenRenderer baseline(width, height, meshes);
    OffscreenRenderer culled(width, height, meshes, {}, {.frustum_culling = true});
    const auto expected = baseline.render(identity, instances);
    const auto actual = culled.render(identity, instances);
    require(actual.report.instances == 5 && actual.report.culled_instances == 3,
            "expected culling outside x and both depth planes");
    require(actual.rgba == expected.rgba, "culling altered clipped pixels or equal-depth order");

    auto shifted = identity;
    shifted[3] = -4.0f;
    auto moved_view = culled.render(shifted, instances);
    require(moved_view.report.instances == 1 && pixel(moved_view, 64, 48) == green,
            "camera shift did not invalidate cached visibility");
    auto recolored = instances;
    recolored[1].rgba = place(0, blue, 4, .2f).rgba;
    require(pixel(culled.render(shifted, recolored), 64, 48) == blue,
            "reusing visibility kept an old visible instance color");
    require(culled.render(identity, instances).rgba == expected.rgba,
            "camera return did not restore the original visibility decisions");
}

void test_texture_alpha_mask() {
    constexpr std::uint32_t width = 128, height = 96;
    const std::vector<std::array<float, 3>> positions{{-.8f, -.7f, 0}, {.8f, -.7f, 0},
                                                    {-.8f, .7f, 0}, {.8f, .7f, 0}};
    const std::array<Mesh, 2> meshes{{
        {positions, {0, 1, 2, 1, 3, 2}},
        {positions, {0, 1, 2, 1, 3, 2}, {{0, 0}, {1, 0}, {0, 1}, {1, 1}}, 0, .5f},
    }};
    const std::array textures{Texture{2, 1, {0, 255, 0, 127, 0, 255, 0, 128}}};
    OffscreenRenderer renderer(width, height, meshes, textures);
    const auto front_leaf = place(1, {255, 255, 255, 255}, 0, .2f);
    const auto background = place(0, blue, 0, .6f);
    const auto frame = renderer.render(identity, std::array{front_leaf, background});
    constexpr Rgba leaf{0, 255, 0, 128};
    require(pixel(frame, 38, 48) == blue && pixel(frame, 90, 48) == leaf,
            "masked texels hid later geometry or failed to occlude it");
    const auto equal = place(0, blue, 0, .2f);
    require(renderer.render(identity, std::array{equal, front_leaf}).rgba == frame.rgba,
            "mask pass did not accept equal depth");
    require(renderer.render(identity, std::array{front_leaf, background}).rgba == frame.rgba,
            "mask leaked between frames");

    auto distant_leaf = meshes[1];
    for (auto& uv : distant_leaf.texcoords) {
        uv[0] *= 128.f;
        uv[1] *= 128.f;
    }
    Texture cutout{2, 2, {0, 255, 0, 255, 0, 255, 0, 255, 0, 255, 0, 255, 0, 255, 0, 255}};
    const auto base_only = renderer.register_asset({.meshes = {distant_leaf}, .textures = {cutout}});
    cutout.lower_mips = {{0, 255, 0, 0}};
    const auto authored = renderer.register_asset({.meshes = {distant_leaf, meshes[1]}, .textures = {cutout}});
    const auto render_leaf = [&](uint32_t mesh) {
        return pixel(renderer.render(identity, std::array{place(mesh, {255, 255, 255, 255}, 0, .2f), background}),
                     64, 48);
    };
    require(render_leaf(base_only) == green && render_leaf(authored) == blue && render_leaf(authored + 1) == green,
            "a streamed cutout used the wrong opacity mip under minification or magnification");
}

void test_drum_bending() {
    constexpr std::uint32_t width = 128, height = 96;
    const std::vector<std::array<float, 3>> triangle{{-.16f, -.2f, 0}, {.16f, -.2f, 0}, {0, .2f, 0}};
    const native_scene::SkinInfluence skin{{0, 0, 0, 0}, {255, 0, 0, 0}};
    const std::array<Mesh, 3> meshes{{
        {triangle, {0, 1, 2}},
        {triangle, {0, 1, 2}, {{0, 0}, {1, 0}, {.5f, 1}}, 0},
        {triangle, {0, 1, 2}, {{0, 0}, {1, 0}, {.5f, 1}}, 0, {}, {skin, skin, skin}, 1},
    }};
    const std::array textures{Texture{1, 1, {0, 255, 0, 255}}};
    OffscreenRenderer renderer(width, height, meshes, textures, {.frustum_culling = true});
    auto camera = identity;
    camera[10] = .25f;
    auto left = place(0, red, -.4f, .4f);
    auto right = place(1, {255, 255, 255, 255}, .4f, .4f);
    left.model[7] = right.model[7] = 1.45f;
    const std::array instances{left, right};

    const auto flat = renderer.render(camera, instances);
    require(flat.report.culled_instances == 2 && flat.report.draws == 0, "affine fixture should be clipped");
    const DrumParameters curved{{}, {90, 106.26667f, 1, 90}};
    const auto bent = renderer.render(camera, instances, curved);
    require(bent.report.culled_instances == 0 && bent.report.draws == 2,
            "affine culling removed deformed geometry");
    require(pixel(bent, 38, 58) == red && pixel(bent, 89, 58) == green &&
                pixel(bent, 38, 70) == black,
            "Drum did not bend the flat and textured instances into the projected position");

    const std::array wave_instances{place(0, blue, 1.4f, .4f)};
    const DrumParameters wave_only{{0, -1.4f, 0, 0}, {}};
    const auto waved = renderer.render(camera, wave_instances, wave_only);
    require(waved.report.draws == 1 && pixel(waved, 108, 48) == blue,
            "horizontal wave did not displace the instance");
    const std::array expanded_instances{left, right, place(0, blue, 4.0f, .4f)};
    const auto expanded = renderer.render(camera, expanded_instances, curved);
    require(expanded.report.culling_ms && expanded.report.culled_instances == 1 &&
                expanded.report.draws == 2 && expanded.rgba == bent.rgba,
            "curved culling must keep visible deformed geometry and omit the out-of-view instance");
    require(renderer.render(camera, instances).rgba == flat.rgba &&
                renderer.render(camera, instances, DrumParameters{}).rgba == flat.rgba &&
                renderer.render(camera, instances, curved).rgba == bent.rgba,
            "changing Drum parameters leaked between fenced frames");

    auto animated = place(2, {255, 255, 255, 255}, -.4f, .4f);
    animated.palette_offset = 0;
    animated.model[7] = left.model[7];
    const std::array<native_scene::BoneMatrix, 1> palette{{{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0}}};
    const DrumParameters other_curve{{}, {90, 0, 1, 90}};
    require(renderer.render(camera, instances, other_curve).report.culled_instances == 2,
            "alternate Drum fixture should remain clipped");
    const auto bent_pose = renderer.render(camera, std::array{animated, right}, curved, palette);
    require(bent_pose.report.culled_instances == 0 && pixel(bent_pose, 38, 58) == green,
            "skinned culling missed a mesh bent into view by Drum");
    require(renderer.render(camera, instances, curved).rgba == bent.rgba,
            "a skinned replacement left stale culling bounds at its rigid instance slot");

    auto require_invalid = [&](const DrumParameters& invalid) {
        try {
            renderer.render(camera, instances, invalid);
        } catch (const std::invalid_argument&) {
            return;
        }
        throw std::runtime_error("invalid Drum parameters accepted");
    };
    require_invalid(DrumParameters{{}, {0, 0, 1, 1}});
    require_invalid(DrumParameters{{std::numeric_limits<float>::infinity(), 0, 0, 0}, {}});
}

void test_resident_skinning() {
    constexpr std::uint32_t width = 128, height = 96;
    constexpr Rgba white{255, 255, 255, 255};
    const native_scene::SkinInfluence influence{{0, 1, 255, 255}, {128, 127, 0, 0}};
    const std::array<Mesh, 1> meshes{{
        {{{2.3f, -.37f, 0}, {2.7f, -.37f, 0}, {2.5f, .37f, 0}}, {0, 1, 2},
         {{0, 0}, {1, 0}, {.5f, 1}}, 0, .5f, {influence, influence, influence}, 3},
    }};
    const std::array textures{Texture{1, 1, {0, 255, 0, 255}}};
    OffscreenRenderer renderer(width, height, meshes, textures, {.frustum_culling = true});
    auto instance = place(0, white, 0, .4f);
    instance.palette_offset = 0;
    const auto bone = [](float x) { return place(0, white, x, 0).model; };
    const std::array first{bone(-2.95f), bone(-2.25f), bone(8.0f)};
    const std::array second{bone(5.0f), bone(-2.35f), bone(-1.65f), bone(8.0f)};
    const auto render = [&](const auto& palette) { return renderer.render(identity, std::span(&instance, 1), {}, palette); };
    const auto left = render(first);
    require(left.report.culled_instances == 0 && left.report.palette_matrices == 3 &&
            left.report.palette_upload_ms && pixel(left, 58, 48) == green && pixel(left, 96, 48) == black,
            "joint weights did not bring a masked mesh into view");
    instance.palette_offset = 1;
    const auto right = render(second);
    require(right.report.palette_matrices == 4 && pixel(right, 96, 48) == green && pixel(right, 58, 48) == black,
            "resized palette did not use the current instance range");
    bool rejected = false;
    try {
        render(first);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "invalid skinned instance palette range was accepted");
    instance.palette_offset = 0;
    const std::array outside{bone(0.f), bone(.3f), bone(-2.5f)};
    const auto absent = render(outside);
    require(absent.report.culled_instances == 1 && absent.report.draws == 0,
            "an unused joint prevented culling an offscreen animated mesh");
    const std::array extreme{bone(1e10f), bone(1e10f), bone(0.f)};
    require(render(extreme).report.culled_instances == 0,
            "a numerically uncertain pose was culled on the CPU");
    require(render(first).rgba == left.rgba, "palette leaked between fenced frames");
}

void test_grass_material() {
    constexpr std::uint32_t width = 128, height = 96;
    Mesh ground{{{-.8f, -.7f, 0}, {.8f, -.7f, 0}, {0, .7f, 0}}, {0, 1, 2}};
    ground.grass = native_scene::GrassTextures{0, 1};
    const std::array textures{Texture{1, 1, {128, 0, 0, 128}},
                              Texture{1, 2, {64, 0, 0, 255, 192, 0, 0, 255}, true, true}};
    OffscreenRenderer renderer(width, height, std::span(&ground, 1), textures);
    const std::array instances{place(0, {255, 255, 255, 255}, 0, .4f)};
    native_scene::GrassParameters grass{{1, 0, 0, .5f}, {0, 0, 0, .5f}, {1, 1, 0, 0}, {.2f, .2f, 0, .8f}, 0};
    const auto first = renderer.render(identity, instances, {}, {}, grass);
    require(pixel(first, 64, 48) == Rgba{64, 0, 0, 255}, "grass gradation did not clamp to the first row");
    grass.season = 1;
    require(pixel(renderer.render(identity, instances, {}, {}, grass), 64, 48) == Rgba{192, 0, 0, 255},
            "grass gradation did not clamp to the last row");
    grass.season = .5f;
    const auto filtered = pixel(renderer.render(identity, instances, {}, {}, grass), 64, 48);
    require(filtered[0] >= 145 && filtered[0] <= 147 && filtered[1] == 0 && filtered[2] == 0,
            "grass gradation was not filtered in linear color");
    grass.season = 0;
    require(renderer.render(identity, instances, {}, {}, grass).rgba == first.rgba,
            "grass parameters leaked between fenced frames");
    auto streamed_geometry = ground;
    streamed_geometry.grass.reset();
    const std::array<uint32_t, 1> material{0};
    const auto slot = renderer.register_terrain(std::span(&streamed_geometry, 1), material);
    const std::array streamed{place(slot, {255, 255, 255, 255}, 0, .4f)};
    require(renderer.render(identity, streamed, {}, {}, grass).rgba == first.rgba,
            "streamed grass geometry changed the resident shader or texture slots");
}

void test_water_material() {
    constexpr std::array<float, 16> top_down{
        .1f, 0, 0, 0,
        0, 0, .1f, 0,
        0, 0, 0, .5f,
        0, 0, 0, 1,
    };
    Mesh tile{{{-8, 0, -8}, {8, 0, -8}, {-8, 0, 8}, {8, 0, 8}}, {0, 2, 1, 1, 2, 3}};
    tile.water = native_scene::WaterSurface::river;
    auto ocean = tile;
    ocean.water = native_scene::WaterSurface::ocean;
    ocean.texcoords = {{0, 0}, {1, 0}, {0, 1}, {1, 1}};
    Mesh waterfall{{{-8, -8, 0}, {8, -8, 0}, {-8, 8, 0}, {8, 8, 0}}, {0, 1, 2, 1, 3, 2}};
    waterfall.water = native_scene::WaterSurface::waterfall;
    const std::array meshes{tile, ocean, waterfall};
    OffscreenRenderer renderer(128, 96, meshes);
    auto instance = place(0, {54, 128, 204, 255}, 0, 0);
    const auto render = [&](uint64_t source_frame) {
        return renderer.render(top_down, std::span(&instance, 1), {}, {}, {}, {}, {}, {}, source_frame);
    };
    const auto river = render(17);
    require(pixel(river, 64, 48) != black && river.report.triangles == 2, "river surface was not rendered");
    require(render(35).rgba != river.rgba, "river material did not animate with the source frame");
    require(render(3617).rgba == river.rgba, "river phase did not wrap at the full period");
    instance.mesh = 1;
    require(render(17).rgba != river.rgba, "ocean used the river material parameters");
    instance.mesh = 2;
    auto face_view = top_down;
    face_view[5] = .1f;
    face_view[6] = 0;
    const auto render_fall = [&](uint64_t source_frame) {
        return renderer.render(face_view, std::span(&instance, 1), {}, {}, {}, {}, {}, {}, source_frame);
    };
    const auto fall = render_fall(17);
    require(pixel(fall, 64, 48) != black && fall.report.triangles == 2, "waterfall face was not rendered");
    require(render_fall(35).rgba != fall.rgba, "waterfall flow did not animate with the source frame");
    require(render_fall(3617).rgba == fall.rgba, "waterfall phase did not wrap at the full period");
    instance.mesh = 0;
    require(render(17).rgba == river.rgba, "water surface parameters leaked between frames");
}

void test_swimming_fish_water_mask(bool prepare_streamed_effects) {
    constexpr std::array<float, 16> top_down{
        1, 0, 0, 0,
        0, 0, 1, 0,
        0, -1, 0, .5f,
        0, 0, 0, 1,
    };
    Mesh water{{{-.8f, 0, -.8f}, {.25f, 0, -.8f}, {-.8f, 0, .8f}, {.25f, 0, .8f}}, {0, 2, 1, 1, 2, 3}};
    water.water = native_scene::WaterSurface::river;
    OffscreenRenderer renderer(128, 96, std::span(&water, 1), {},
                               {.prepare_streamed_effects = prepare_streamed_effects});
    native_scene::Scene asset;
    Mesh fish{{{-.16f, -.2f, -.15f}, {.16f, -.2f, -.15f}, {-.16f, -.2f, .15f}, {.16f, -.2f, .15f}},
              {0, 2, 1, 1, 2, 3}};
    fish.rigid_wave = fish.water_mask = true;
    fish.joint_count = 1;
    fish.skin.assign(fish.positions.size(), native_scene::SkinInfluence{{0, 0, 0, 0}, {255, 0, 0, 0}});
    asset.meshes.push_back(std::move(fish));
    const auto cold_generation = renderer.asset_material_generation();
    if (!prepare_streamed_effects) {
        require(!renderer.register_ready_asset(asset) && !renderer.streamed_asset_usage().bytes &&
                renderer.asset_material_generation() == cold_generation,
                "cold fish mask changed graphics state");
        renderer.prepare_asset_pipelines(asset);
    }
    const auto prepared_generation = renderer.asset_material_generation();
    require(!renderer.streamed_asset_usage().bytes && (prepare_streamed_effects || prepared_generation > cold_generation),
            "fish mask pipeline preparation changed the wrong resources");
    const auto slot = renderer.register_ready_asset(asset).value_or(UINT32_MAX);
    require(slot == 1 && renderer.asset_material_generation() == prepared_generation,
            "ready fish mask changed its registration slot or created a pipeline");
    auto swimmer = place(slot, red, 0, 0);
    swimmer.palette_offset = 0;
    const std::array instances{place(0, {54, 128, 204, 255}, 0, 0), swimmer};
    const auto reference = renderer.render(top_down, std::span(instances).first(1));
    std::array<native_scene::BoneMatrix, 1> pose{place(0, red, -.35f, 0).model};
    const auto left = renderer.render(top_down, instances, {}, pose);
    require(pixel(left, 42, 48)[1] < pixel(reference, 42, 48)[1] &&
            pixel(left, 62, 48) == pixel(reference, 62, 48), "fish mask missed its animated water placement");
    pose[0][3] = .28f;
    const auto right = renderer.render(top_down, instances, {}, pose);
    require(pixel(right, 42, 48) == pixel(reference, 42, 48) &&
            pixel(right, 78, 48)[1] < pixel(reference, 78, 48)[1] && pixel(right, 84, 48) == black,
            "fish mask did not move with its bone or affected pixels beyond the water surface");
    pose[0][7] = .4f;
    require(renderer.render(top_down, instances, {}, pose).rgba == reference.rgba,
            "fish in front of the water contributed to the submerged mask");
    require(renderer.render(top_down, std::span(instances).first(1)).rgba == reference.rgba,
            "a fish mask persisted after the actor left the frame");
}

void test_ocean_refraction_uses_opaque_scene_depth() {
    constexpr std::array<float, 16> top_down{
        1, 0, 0, 0,
        0, 0, 1, 0,
        0, -.05f, 0, .5f,
        0, 0, 0, 1,
    };
    Mesh ocean{{{-.8f, 0, -.8f}, {.8f, 0, -.8f}, {-.8f, 0, .8f}, {.8f, 0, .8f}}, {0, 2, 1, 1, 2, 3}};
    ocean.water = native_scene::WaterSurface::ocean;
    Mesh object{{{-.26f, 0, -.26f}, {.26f, 0, -.26f}, {-.26f, 0, .26f}, {.26f, 0, .26f}}, {0, 2, 1, 1, 2, 3}};
    const std::array meshes{ocean, object};
    OffscreenRenderer renderer(128, 96, meshes);
    auto submerged = place(1, red, 0, 0);
    submerged.model[7] = -4.f;
    std::array instances{place(0, {30, 83, 120, 255}, 0, 0), submerged};
    const auto bare = renderer.render(top_down, std::span(instances).first(1));
    const auto through = renderer.render(top_down, instances);
    require(pixel(through, 64, 48)[0] > pixel(bare, 64, 48)[0] &&
            pixel(through, 64, 48) != red, "ocean lost the submerged opaque object or its refraction tint");
    require(pixel(through, 28, 48) == pixel(bare, 28, 48),
            "ocean refraction affected uncovered water");
    OffscreenRenderer material_shadows(128, 96, meshes, {}, {.shadows = true, .material_shadows = true});
    require(material_shadows.render(top_down, instances).rgba == through.rgba,
            "the material shadow depth/stencil copy changed ocean refraction");
    instances[1].model[7] = 4.f;
    require(pixel(renderer.render(top_down, instances), 64, 48) == red,
            "ocean refraction covered an opaque foreground object");
    std::swap(instances[0], instances[1]);
    require(pixel(renderer.render(top_down, instances), 64, 48) == red,
            "ocean transparency depended on input draw ordering");
}

void test_inland_river_transmission() {
    using namespace native_scene;
    constexpr std::array<float, 16> top_down{
        1, 0, 0, 0,
        0, 0, 1, 0,
        0, -.005f, 0, .5f,
        0, 0, 0, 1,
    };
    const Mesh object{{{-.26f, 0, -.26f}, {.26f, 0, -.26f}, {-.26f, 0, .26f}, {.26f, 0, .26f}}, {0, 2, 1, 1, 2, 3}};
    Mesh river{{{-.8f, 0, -.8f}, {.8f, 0, -.8f}, {-.8f, 0, .8f}, {.8f, 0, .8f}}, {0, 2, 1, 1, 2, 3}};
    river.water = WaterSurface::river;
    const std::array meshes{river, object};
    const Texture white{1, 1, {255, 255, 255, 255}};
    OffscreenRenderer renderer(128, 96, meshes, std::span(&white, 1));
    const Texture flat{.width = 4, .height = 4, .rgba = std::vector<uint8_t>(16), .bc5_signed = true};
    if (!renderer.supports_streamed_block_texture(flat)) return;
    renderer.register_river_surface({{flat, flat}, {.4f, .6f, 1.f}, {.05f, .08f, .12f}, {0.f, .006f, .02f}, 10.f, 50.f, 1.f});
    const OceanWaveLayer layer{{0.f, 0.f}, {.1f, .1f}, {1.f, 0.f}, 1.f};
    const OceanWaves waves{layer, layer};
    std::array instances{place(0, {54, 128, 204, 255}, 0, 0), place(1, red, 0, 0)};
    const auto render = [&](std::span<const Instance> visible, const std::optional<OceanWaves>& state = std::nullopt) {
        return renderer.render(top_down, visible, {}, {}, {}, {}, {}, {}, 0,
                               {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {}, {},
                               nullptr, {}, {}, nullptr, {}, nullptr, state);
    };
    instances[1].model[7] = -4.f;
    const auto fallback = render(instances);
    const auto shallow = render(instances, waves);
    const auto shallow_rgb = pixel(shallow, 64, 48);
    require(shallow.report.river_wave_draws == 1 && shallow_rgb != red && shallow_rgb[0] > pixel(fallback, 64, 48)[0],
            "authored river did not transmit the shallow submerged object");
    require(pixel(shallow, 24, 48) == pixel(render(std::span(instances).first(1), waves), 24, 48),
            "river sampled the object beyond its projected coverage");
    instances[1].model[7] = -55.f;
    const auto deep = pixel(render(instances, waves), 64, 48);
    require(deep[0] < shallow_rgb[0] && deep[2] > deep[0], "river did not apply the original squared depth fog");
    instances[1].model[7] = 4.f;
    require(pixel(render(instances, waves), 64, 48) == red, "river refraction covered foreground geometry");
}

void test_river_mouth_translucency() {
    constexpr std::array<float, 16> top_down{
        1, 0, 0, 0,
        0, 0, 1, 0,
        0, -.05f, 0, .5f,
        0, 0, 0, 1,
    };
    const Mesh quad{{{-.8f, 0, -.8f}, {.8f, 0, -.8f}, {-.8f, 0, .8f}, {.8f, 0, .8f}}, {0, 2, 1, 1, 2, 3}};
    const Texture white{1, 1, {255, 255, 255, 255}};
    OffscreenRenderer renderer(128, 96, std::span(&quad, 1), std::span(&white, 1),
                               {.shadows = true, .material_shadows = true});
    auto ocean = quad;
    ocean.water = native_scene::WaterSurface::ocean;
    ocean.texcoords = {{0, 0}, {1, 0}, {0, 1}, {1, 1}};
    auto mouth = ocean;
    mouth.water = native_scene::WaterSurface::ocean_translucent;
    mouth.vertex_coverage = {0, 1, 0, 1};
    auto opaque_mouth = mouth;
    opaque_mouth.vertex_coverage.assign(4, 1.f);
    auto back_face = opaque_mouth;
    back_face.indices = {0, 1, 2, 1, 3, 2};
    auto marker = quad;
    marker.texture = 0;
    marker.texcoords.assign(4, {.5f, .5f});
    marker.alpha_blend = true;
    const auto first = renderer.register_asset({
        .meshes = {ocean, mouth, opaque_mouth, back_face, marker},
        .textures = {Texture{1, 1, {255, 255, 255, 255}}},
    });
    const auto sea = place(first, {30, 83, 120, 255}, 0, 0);
    const auto edge = place(first + 1, {152, 99, 33, 255}, 0, 0);
    auto full = edge;
    full.mesh = first + 2;
    // Coplanar samples must pass LEQUAL and composite over the depth-writing sea.
    const auto base = renderer.render(top_down, std::span(&sea, 1));
    const auto blended = renderer.render(top_down, std::array{sea, edge});
    const auto reference = renderer.render(top_down, std::array{sea, full});
    require(blended.rgba == renderer.render(top_down, std::array{edge, sea}).rgba,
            "the river mouth depended on input order with opaque ocean");
    for (const std::size_t x : {32, 94}) {
        const auto background = pixel(base, x, 48);
        const auto covered = pixel(reference, x, 48);
        const auto actual = pixel(blended, x, 48);
        const float coverage = ((2.f * (float(x) + .5f) / 128.f - 1.f) + .8f) / 1.6f;
        require(background != covered, "coplanar river-mouth water was rejected by the ocean depth test");
        for (std::size_t channel = 0; channel < 3; ++channel) {
            const float expected = std::lerp(float(background[channel]), float(covered[channel]), coverage);
            require(std::abs(float(actual[channel]) - expected) <= 2.f,
                    "river-mouth coverage was not interpolated and composited as straight alpha");
        }
    }
    auto culled = full;
    culled.mesh = first + 3;
    require(renderer.render(top_down, std::array{sea, culled}).rgba == base.rgba,
            "river-mouth water drew its back face");
    auto occluder = place(0, green, 0, 0);
    occluder.model[7] = 4.f;
    require(pixel(renderer.render(top_down, std::array{sea, full, occluder}), 64, 48) == green,
            "river-mouth water ignored nearer opaque depth");
    auto nearer_edge = edge;
    nearer_edge.model[7] = 4.f;
    auto later_marker = place(first + 4, red, 0, 0);
    later_marker.model[7] = 2.f;
    require(pixel(renderer.render(top_down, std::array{sea, nearer_edge, later_marker}), 64, 48) == red,
            "river-mouth water wrote depth and hid a later translucent draw");
}

void test_shoreline_foam_animation() {
    constexpr std::array<float, 16> top_down{
        1, 0, 0, 0,
        0, 0, 1, 0,
        0, -.05f, 0, .5f,
        0, 0, 0, 1,
    };
    const Mesh quad{{{-.8f, 0, -.8f}, {.8f, 0, -.8f}, {-.8f, 0, .8f}, {.8f, 0, .8f}}, {0, 2, 1, 1, 2, 3}};
    const Texture mask{1, 1, {255, 255, 255, 255}};
    OffscreenRenderer renderer(128, 96, std::span(&quad, 1), std::span(&mask, 1), {.soft_depth = true});

    auto clip = std::make_shared<native_scene::ShorelineFoamClip>();
    clip->frame_count = 20;
    clip->factor[1] = native_scene::ShorelineFoamCurve{{{0, {0, 4, 0, 0}}, {10, {4, 0, 0, 0}}}, 1, 0};
    auto foam = quad;
    foam.texture = 0;
    foam.texcoords.assign(4, {.5f, .5f});
    foam.vertex_coverage = {0, 1, 0, 1};
    foam.alpha_blend = true;
    foam.shoreline_foam_vertices.assign(4, {{.5f, .5f, 0}, {}});
    foam.shoreline_foam = Mesh::ShorelineFoam{.indirection = 1, .clip = clip};
    auto back_face = foam;
    back_face.indices = {0, 1, 2, 1, 3, 2};
    const auto mesh = renderer.register_asset({
        .meshes = {foam, back_face},
        .textures = {mask, Texture{1, 1, {0, 0, 0, 255}}},
    });
    const auto ground = place(0, blue, 0, 0);
    const auto coast = place(mesh, Rgba{255, 255, 255, 255}, 0, 0);
    const auto draw = [&](Instance effect, uint64_t frame) {
        return renderer.render(top_down, std::array{effect, ground}, {}, {}, {}, {}, {}, {}, frame);
    };
    const auto dark = draw(coast, 0);
    const auto lit = draw(coast, 10);
    require(pixel(dark, 94, 48) == blue && pixel(lit, 94, 48) != blue &&
            pixel(lit, 94, 48)[0] > pixel(lit, 32, 48)[0],
            "shoreline foam did not animate with interpolated authored vertex coverage");
    require(draw(coast, 20).rgba == dark.rgba, "shoreline foam animation did not wrap");
    auto back = coast;
    back.mesh = mesh + 1;
    require(draw(back, 10).rgba == dark.rgba, "shoreline foam drew the back face");

    auto petal = quad;
    petal.texture = 0;
    petal.texcoords.assign(4, {.5f, .5f});
    petal.alpha_blend = true;
    petal.soft_depth = native_scene::SoftDepthMaterial{
        .particle_surface = native_scene::ParticleSurfaceMaterial{native_scene::ParticleSurfaceMode::leaf_palette, 1, 2},
    };
    const Texture normal{.width = 4, .height = 4, .rgba = std::vector<uint8_t>(16), .bc5_signed = true};
    const Texture palette{.width = 1, .height = 1, .rgba = {240, 70, 45, 255}, .srgb = true};
    const auto petal_mesh = renderer.register_asset({.meshes = {petal}, .textures = {mask, normal, palette}});
    auto bloom = place(petal_mesh, {255, 255, 255, 255}, 0, 0);
    bloom.model[7] = 2.f;
    const native_scene::OutdoorLighting daylight{
        {1, 1, 1, 1}, {1, 1, 1, 1}, {1, 1, 1, 1}, {0, -1, 0}, 4.f, 7.f,
    };
    const auto draw_petal = [&](std::span<const Instance> instances) {
        const std::array parameters{native_scene::ParticleMaterialMotion{uint32_t(instances.size() - 1), {}}};
        return pixel(renderer.render(top_down, instances, {}, {}, {}, {}, {}, daylight, 10, {},
                                     {}, {}, {}, {}, {}, {}, {}, {}, parameters), 64, 48);
    };
    const auto alone = draw_petal(std::array{ground, bloom});
    require(alone[0] > alone[1] && alone[1] > alone[2] &&
                draw_petal(std::array{ground, coast, bloom}) == alone,
            "shoreline foam changed the outdoor lighting of a later paletted particle");
}

void test_directional_shadows() {
    constexpr std::array<float, 16> top_down{
        1, 0, 0, 0,
        0, 0, 1, 0,
        0, -1, 0, .8f,
        0, 0, 0, 1,
    };
    std::array<Mesh, 3> meshes{{
        {{{-.95f, 0, -.95f}, {.95f, 0, -.95f}, {-.95f, 0, .95f}, {.95f, 0, .95f}},
            {0, 1, 2, 1, 3, 2}},
        {{{-.65f, .5f, -.25f}, {-.15f, .5f, -.25f}, {-.65f, .5f, .25f}, {-.15f, .5f, .25f}},
            {0, 1, 2, 1, 3, 2}, {{0, 0}, {1, 0}, {0, 1}, {1, 1}}, 0, .5f},
    }};
    meshes[2] = meshes[1];
    meshes[1].directional_shadow_fallback = true;
    meshes[2].casts_directional_shadow = false;
    const std::array textures{Texture{2, 1, {255, 255, 255, 0, 255, 255, 255, 255}}};
    const std::array instances{place(0, {180, 180, 180, 255}, 0, 0), place(1, red, 0, 0)};
    const native_scene::OutdoorLighting light{
        {1, 1, 1, 1}, {1, 1, 1, 1}, {1, 1, 1, 1}, {.707107f, -.707107f, 0}, 3, 1,
    };
    OffscreenRenderer reference(128, 96, meshes, textures);
    OffscreenRenderer shadowed(128, 96, meshes, textures, {.shadows = true});
    const auto flat = reference.render(top_down, instances, {}, {}, {}, {}, {}, light);
    const auto frame = shadowed.render(top_down, instances, {}, {}, {}, {}, {}, light);
    require(frame.report.shadow_projection_refitted && frame.report.shadow_draws == 2 &&
                pixel(frame, 77, 48)[0] < pixel(flat, 77, 48)[0],
            "directional caster did not shade the ground in the direction of light travel");
    require(pixel(frame, 63, 48) == pixel(flat, 63, 48), "transparent texels cast an opaque shadow");
    if (const auto timing = shadowed.completed_gpu_timing())
        require(timing->shadow_casters_ms && *timing->shadow_casters_ms <= timing->frame_ms,
                "shadow caster GPU timing is outside the frame");

    auto panned_camera = top_down;
    panned_camera[3] = -.1f;
    require(!shadowed.render(panned_camera, instances, {}, {}, {}, {}, {}, light).report.shadow_projection_refitted,
            "camera movement changed the light-space region");
    auto moving = instances;
    moving[1].model[3] = -.06f;
    const auto moved = shadowed.render(top_down, moving, {}, {}, {}, {}, {}, light);
    require(!moved.report.shadow_projection_refitted && pixel(moved, 84, 48)[0] > pixel(frame, 84, 48)[0],
            "a small caster movement refitted the map or left a stale shadow");

    auto translated = instances;
    translated[0].model[3] = 4;
    translated[1].model[3] = 4;
    auto translated_camera = top_down;
    translated_camera[3] = -4;
    const auto shifted = shadowed.render(translated_camera, translated, {}, {}, {}, {}, {}, light);
    require(shifted.report.shadow_projection_refitted && pixel(shifted, 77, 48)[0] < pixel(flat, 77, 48)[0],
            "shadow map did not follow casters outside the previous region");
    require(!shadowed.render(translated_camera, translated, {}, {}, {}, {}, {}, light).report.shadow_projection_refitted,
            "new light-space region did not persist on a stationary scene");

    const auto indoors = shadowed.render(top_down, instances);
    require(indoors.report.shadow_draws == 0 && indoors.rgba == reference.render(top_down, instances).rgba,
            "shadow data leaked into a scene without outdoor lighting");
    if (const auto timing = shadowed.completed_gpu_timing())
        require(!timing->shadow_casters_ms, "indoor frame reused the outdoor caster timing");
    require(shadowed.render(top_down, instances, {}, {}, {}, {}, {}, light).report.shadow_projection_refitted,
            "outdoor shadow region survived a scene without outdoor lighting");

    auto reaching_caster = place(1, red, -1, 0);
    reaching_caster.model[7] = .6f;
    const std::array offscreen{instances[0], reaching_caster, place(1, red, 3, 0)};
    const auto uncropped = shadowed.render(top_down, offscreen, {}, {}, {}, {}, {}, light);
    OffscreenRenderer cropped(128, 96, meshes, textures, {.frustum_culling = true, .shadows = true});
    // Warm the receiver fit before moving the casters beyond the camera.
    cropped.render(top_down, instances, {}, {}, {}, {}, {}, light);
    const auto visible = cropped.render(top_down, offscreen, {}, {}, {}, {}, {}, light);
    require(visible.report.culled_instances == 2 && visible.report.culled_shadow_casters == 1,
            "shadow footprint did not distinguish the two offscreen casters");
    require(pixel(visible, 54, 48) == pixel(uncropped, 54, 48) &&
                pixel(visible, 54, 48)[0] < pixel(flat, 54, 48)[0],
            "caster culling removed a shadow entering the viewport");

    auto behind_receiver = place(1, red, 1.2f, 0);
    behind_receiver.model[7] = -1.5f;
    const std::array hidden{instances[0], reaching_caster, behind_receiver};
    const auto depth_culled = cropped.render(top_down, hidden, {}, {}, {}, {}, {}, light);
    require(depth_culled.report.culled_shadow_casters == 1 && depth_culled.report.shadow_draws == 2 &&
                depth_culled.rgba == visible.rgba,
            "a caster behind all receivers survived depth culling or changed the shadow image");

    const native_scene::DrumParameters far_drum{{}, {1, 18000, .01f, 0}};
    const auto bent = cropped.render(top_down, instances, far_drum, {}, {}, {}, {}, light);
    require(bent.report.shadow_draws == 2 && pixel(bent, 77, 48)[0] < pixel(flat, 77, 48)[0],
            "visible geometry beyond the monotonic Drum interval stopped casting shadows");

    auto receiver_only = instances;
    receiver_only[1].mesh = 2;
    const auto authored = shadowed.render(top_down, receiver_only, {}, {}, {}, {}, {}, light);
    require(authored.report.shadow_draws == 1 && authored.rgba == flat.rgba,
            "an authored non-caster changed visible geometry or cast a shadow");

    const native_scene::Scene asset{.meshes = {meshes[2]}, .textures = {textures.front()}};
    receiver_only[1].mesh = shadowed.register_asset(asset);
    const auto streamed = shadowed.render(top_down, receiver_only, {}, {}, {}, {}, {}, light);
    require(streamed.report.shadow_draws == 1 && streamed.rgba == flat.rgba,
            "streamed registration lost authored caster eligibility");

    auto terrain_geometry = meshes[2];
    const std::array<uint32_t, 1> terrain_material{1};
    receiver_only[1].mesh = shadowed.register_terrain(std::span(&terrain_geometry, 1), terrain_material);
    const auto terrain = shadowed.render(top_down, receiver_only, {}, {}, {}, {}, {}, light);
    require(terrain.report.shadow_draws == 1 && terrain.rgba == flat.rgba,
            "resident terrain material changed the streamed geometry's caster eligibility");

    auto proxy_mesh = meshes[2];
    proxy_mesh.directional_shadow_only = true;
    proxy_mesh.casts_directional_shadow = true;
    const native_scene::Scene proxies{.meshes = {proxy_mesh}, .textures = {textures.front()}};
    for (auto* renderer : {&shadowed, &cropped}) {
        auto display = instances;
        display[1].mesh = renderer->register_shadow_suppressed_view(1);
        const auto display_only = renderer->render(top_down, display, {}, {}, {}, {}, {}, light);
        require(display_only.report.shadow_draws == 1 && display_only.rgba == flat.rgba,
                "suppressing a provisional caster changed its visible draw");

        const auto proxy = renderer->register_asset(proxies);
        const std::array combined{display[0], display[1], place(proxy, red, 0, .45f)};
        const auto lit = renderer->render(top_down, combined, {}, {}, {}, {}, {}, light);
        require(lit.report.draws == display_only.report.draws && lit.report.shadow_draws == 2 &&
                lit.report.shadow_only_draws == 1 && lit.report.shadow_triangles == 4 &&
                pixel(lit, 77, 70)[0] < pixel(display_only, 77, 70)[0] &&
                pixel(lit, 46, 70) == pixel(display_only, 46, 70),
                "a shadow-only companion lost its shadow or entered the visible pass");
        require(renderer->render(top_down, combined).rgba == renderer->render(top_down, display).rgba,
                "shadow-only geometry showed through when there was no directional light");
    }
}

void test_park_wearable_shadow_opacity() {
    using namespace native_scene;
    constexpr std::array<float, 16> top_down{
        1, 0, 0, 0,
        0, 0, 1, 0,
        0, -1, 0, .8f,
        0, 0, 0, 1,
    };
    const Mesh receiver{{{-.95f, 0, -.95f}, {.95f, 0, -.95f}, {-.95f, 0, .95f}, {.95f, 0, .95f}},
                        {0, 1, 2, 1, 3, 2}};
    const Texture fallback{1, 1, {255, 255, 255, 255}};
    OffscreenRenderer renderer(128, 96, std::span(&receiver, 1), std::span(&fallback, 1),
                               {.shadows = true, .park_surfaces = true});
    const Texture albedo{.width = 4, .height = 4, .rgba = std::vector<uint8_t>(16, 0x40), .srgb = true, .bc7 = true};
    const Texture mix{.width = 4, .height = 4, .rgba = std::vector<uint8_t>(16, 0x40), .bc7 = true};
    const Texture normal{.width = 4, .height = 4, .rgba = std::vector<uint8_t>(16), .bc5_signed = true};
    if (!renderer.supports_streamed_block_texture(albedo) || !renderer.supports_streamed_block_texture(mix) ||
        !renderer.supports_streamed_block_texture(normal)) return;

    const Texture opacity{2, 1, {0, 0, 0, 255, 255, 255, 255, 255}};
    Mesh garment{{{-.65f, .5f, -.25f}, {-.15f, .5f, -.25f}, {-.65f, .5f, .25f}, {-.15f, .5f, .25f}},
                 {0, 1, 2, 1, 3, 2}, {{0, 0}, {1, 0}, {0, 1}, {1, 1}}, 0, .5f};
    garment.surface_normals.assign(4, {0, 1, 0});
    garment.surface_tangents.assign(4, {1, 0, 0, 1});
    garment.park_surface = ParkSurfaceMaterial{.albedo = 1, .normal = 2, .mix = 3, .roughness_channel = 3,
        .dielectric_f0 = .04f, .ambient = 1.f,
        .equipment = ParkEquipmentMaterial{ParkEquipmentProfile::masked_wearable}, .opacity = 4};
    auto receiver_only = garment;
    receiver_only.casts_directional_shadow = false;
    const auto first = renderer.register_asset({.meshes = {garment, receiver_only},
                                                .textures = {fallback, albedo, normal, mix, opacity}});
    const OutdoorLighting light{{1, 1, 1, 1}, {1, 1, 1, 1}, {1, 1, 1, 1}, {.707107f, -.707107f, 0}, 3, 1};
    const auto ground = place(0, {180, 180, 180, 255}, 0, 0);
    const auto baseline = renderer.render(top_down, std::array{ground, place(first + 1, red, 0, 0)},
                                          {}, {}, {}, {}, {}, light);
    const auto shadow = renderer.render(top_down, std::array{ground, place(first, red, 0, 0)},
                                        {}, {}, {}, {}, {}, light);
    require(shadow.report.shadow_draws == 2 && pixel(shadow, 63, 48) == pixel(baseline, 63, 48) &&
            pixel(shadow, 77, 48)[0] < pixel(baseline, 77, 48)[0],
            "Park wearable shadow did not use its independent opacity map's red channel");

    // The base is opaque but authored lower levels are transparent. The UV span
    // forces minification in both the color pass and the directional map.
    Texture mip_opacity{8, 8, std::vector<uint8_t>(8 * 8 * 4, 255)};
    for (const auto width : {4u, 2u, 1u})
        mip_opacity.lower_mips.emplace_back(width * width * 4, 0);
    garment.texcoords = {{0, 0}, {4096, 0}, {0, 4096}, {4096, 4096}};
    const auto cutout = renderer.register_asset({.meshes = {garment},
        .textures = {fallback, albedo, normal, mix, std::move(mip_opacity)}});
    const auto minified = renderer.render(top_down, std::array{ground, place(cutout, red, 0, 0)},
                                          {}, {}, {}, {}, {}, light);
    require(minified.report.shadow_draws == 2 && pixel(minified, 77, 48) == pixel(baseline, 77, 48),
            "Park wearable shadow ignored the authored opacity mip levels");
}

#ifdef _WIN32
void test_streamed_rigid_geometry() {
    const Mesh triangle{{{-.35f, -.4f, 0}, {.35f, -.4f, 0}, {0, .4f, 0}},
                        {0, 1, 2}, {{0, 0}, {1, 0}, {.5f, 1}}, 0};
    const Texture old_texture{1, 1, {255, 0, 0, 255}};
    const Texture new_texture{1, 1, {0, 255, 0, 255}};
    OffscreenRenderer renderer(128, 96, std::span(&triangle, 1), std::span(&old_texture, 1),
                               {.frustum_culling = true, .shadows = true});
    const auto original = place(0, {255, 255, 255, 255}, -.45f, .4f);
    const auto bootstrap = renderer.render(identity, std::span(&original, 1));
    native_scene::Scene asset;
    asset.meshes = {triangle};
    asset.textures = {new_texture};
    const auto first = renderer.register_asset(asset);
    require(first == 1, "streaming changed the bootstrap mesh ID");
    const auto streamed = place(first, {255, 255, 255, 255}, .45f, .4f);
    const auto combined = renderer.render(identity, std::array{original, streamed});
    require(pixel(combined, 35, 45) == red && pixel(combined, 93, 45) == green,
            "the two geometry batches or texture slots were not independent");
    require(renderer.render(identity, std::span(&original, 1)).rgba == bootstrap.rgba,
            "streaming altered previously resident assets");
    require(renderer.render(identity, std::array{streamed, original}).rgba == combined.rgba,
            "re-entering the scene changed the cached furniture");

    asset.meshes.front().joint_count = 1;
    asset.meshes.front().skin.assign(3, native_scene::SkinInfluence{{0, 0, 0, 0}, {255, 0, 0, 0}});
    asset.textures = {Texture{1, 1, {0, 0, 255, 255}}};
    auto animated = place(renderer.register_asset(asset), {255, 255, 255, 255}, 0, .3f);
    animated.palette_offset = 0;
    const std::array<native_scene::BoneMatrix, 1> first_pose{place(0, red, -.45f, 0).model};
    const std::array<native_scene::BoneMatrix, 1> moved_pose{place(0, red, .45f, 0).model};
    const auto left = renderer.render(identity, std::array{animated, original, streamed}, {}, first_pose);
    const auto right = renderer.render(identity, std::array{animated, original, streamed}, {}, moved_pose);
    require(pixel(left, 35, 45) == blue && pixel(left, 93, 45) == green &&
            pixel(right, 35, 45) == red && pixel(right, 93, 45) == blue,
            "streamed animation did not apply the current palette across geometry batches");

    asset.meshes = {triangle};
    asset.meshes.front().indices = {0, 1, 2, 0, 2, 1};
    asset.meshes.front().alpha_blend = true;
    asset.textures = {Texture{1, 1, {0, 0, 255, 128}}};
    const auto glass = renderer.register_asset(asset);
    const auto behind = place(glass, {255, 255, 255, 255}, -.45f, .6f);
    const auto ahead = place(glass, {255, 255, 255, 255}, -.45f, .2f);
    const auto occluded = renderer.render(identity, std::array{original, behind});
    const auto blended = renderer.render(identity, std::array{original, ahead});
    require(pixel(occluded, 35, 45) == red, "streamed glass was visible through opaque geometry");
    const auto mixed = pixel(blended, 35, 45);
    require(mixed[0] >= 126 && mixed[0] <= 129 && mixed[2] >= 127 && mixed[2] <= 129,
            "streamed glass did not blend against the opaque mesh");
}

void test_streamed_emissive_atlas() {
    const Mesh background{{{-.35f, -.4f, 0}, {.35f, -.4f, 0}, {0, .4f, 0}}, {0, 1, 2}};
    const Texture white{1, 1, {255, 255, 255, 255}};
    OffscreenRenderer renderer(128, 96, std::span(&background, 1), std::span(&white, 1), {.shadows = true});
    const auto blue_background = place(0, blue, 0, .4f);
    native_scene::Scene asset;
    auto display = background;
    display.indices = {0, 1, 2, 0, 2, 1};
    display.texcoords.assign(3, {0, 0});
    display.texture = 0;
    display.alpha_blend = true;
    display.emissive = native_scene::EmissiveMaterial{1, {1, 1, .25f, .5f}, {.25f, 0, 0}};
    asset.meshes = {display};
    asset.textures = {Texture{2, 1, {255, 0, 0, 255, 0, 0, 0, 255}, false, true},
                      Texture{2, 1, {255, 0, 0, 255, 0, 0, 0, 255}, false, true}};
    auto digits = place(renderer.register_asset(asset), red, 0, .2f);
    digits.rgba = {1, 1, .25f, .5f};
    const auto lit = pixel(renderer.render(identity, std::array{blue_background, digits}), 64, 48);
    require(lit[0] >= 136 && lit[0] <= 138 && lit[1] == 0 && lit[2] == 255,
            "emission did not add to the opaque scene color");
    digits.rgba[2] = .75f;
    const Rgba transparent_blue{0, 0, 255, 0};
    require(pixel(renderer.render(identity, std::array{blue_background, digits}), 64, 48) == transparent_blue,
            "the evaluated atlas offset did not select the next glyph");
    asset.meshes.front().emissive->animated_mask = true;
    digits.mesh = renderer.register_asset(asset);
    digits.rgba = {.75f, .25f, 0, 0};
    require(pixel(renderer.render(identity, std::array{blue_background, digits}), 64, 48) == transparent_blue,
            "the LED mask did not suppress emission");
    digits.rgba = {.25f, 0, .25f, 0};
    const auto pulse = pixel(renderer.render(identity, std::array{blue_background, digits}), 64, 48);
    require(pulse[0] == 0 && pulse[1] >= 136 && pulse[1] <= 138 && pulse[2] == 255,
            "the ring did not use its current mask offset and glow color");
}

void test_streamed_surface_emission() {
    const Mesh background{{{-.35f, -.4f, 0}, {.35f, -.4f, 0}, {0, .4f, 0}}, {0, 1, 2}};
    const Texture albedo{1, 1, {0, 0, 100, 255}};
    auto blended = background;
    blended.texcoords.assign(3, {0, 0});
    blended.texture = 0;
    blended.alpha_blend = true;
    auto ocean = background;
    ocean.water = native_scene::WaterSurface::ocean;
    const std::array bootstrap{background, blended, ocean};
    OffscreenRenderer renderer(128, 96, bootstrap, std::span(&albedo, 1), {.frustum_culling = true});
    const auto behind = place(0, green, 0, .4f);
    auto display = background;
    display.texcoords.assign(3, {0, 0});
    display.texture = 0;
    constexpr uint32_t display_shape = 7;
    display.surface_emission = native_scene::SurfaceEmission{1, {1, 1, .25f, .5f}, .5f, false, display_shape};
    native_scene::Scene asset;
    asset.meshes = {display};
    asset.textures = {albedo, Texture{2, 1, {128, 0, 0, 255, 0, 128, 0, 255}, true, true}};
    const auto mask_red = place(renderer.register_asset(asset), {255, 255, 255, 255}, 0, .2f);
    asset.meshes.front().surface_emission->uv_transform[2] = .75f;
    const auto mask_green = place(renderer.register_asset(asset), {255, 255, 255, 255}, 0, .2f);
    const auto red_surface = pixel(renderer.render(identity, std::array{mask_red, behind}), 64, 48);
    const auto green_surface = pixel(renderer.render(identity, std::array{behind, mask_green}), 64, 48);
    require(red_surface[0] >= 91 && red_surface[0] <= 94 && red_surface[1] == 0 &&
            red_surface[2] == 100 && red_surface[3] == 255 && green_surface[0] == 0 &&
            green_surface[1] == red_surface[0] && green_surface[2] == 100 && green_surface[3] == 255,
            "opaque surface emission lost linear RGB, its UV transform, depth or the cached material");

    auto culled = mask_red;
    culled.model[3] = 3.f;
    auto left = mask_red;
    left.model[3] = -.55f;
    auto right = mask_red;
    right.model[3] = .55f;
    const auto transparent = place(1, {255, 255, 255, 0}, 0, .1f);
    const std::array repeated{culled, left, transparent, mask_red, right};
    const std::array motion{
        native_scene::SurfaceEmissionMotion{0, display_shape, {1, 1, .75f, .5f}, .5f},
        native_scene::SurfaceEmissionMotion{3, display_shape, {1, 1, .75f, .5f}, .5f},
    };
    const auto animated = renderer.render(identity, repeated, {}, {}, {}, {}, {}, {}, 0, motion);
    require(animated.report.culled_instances == 1 && animated.report.draws == 4 &&
            pixel(animated, 29, 48) == red_surface && pixel(animated, 64, 48) == green_surface &&
            pixel(animated, 99, 48) == red_surface,
            "emission animation covered another draw or lost its instance after compaction");

    const auto water = place(2, {30, 83, 120, 255}, 0, .8f);
    const std::array coastal{water, mask_red, right};
    const std::array coastal_motion{
        native_scene::SurfaceEmissionMotion{1, display_shape, {1, 1, .25f, .5f}, 0.f},
        native_scene::SurfaceEmissionMotion{2, display_shape, {1, 1, .75f, .5f}, .5f},
    };
    const auto coastal_scene = renderer.render(identity, coastal, {}, {}, {}, {}, {}, {}, 0, coastal_motion);
    require(pixel(coastal_scene, 64, 48) == Rgba{0, 0, 100, 255} && pixel(coastal_scene, 99, 48) == green_surface,
            "ocean refraction moved the live emission to another opaque draw");

    auto wrong_shape = motion;
    ++wrong_shape[1].shape;
    bool rejected = false;
    try {
        renderer.render(identity, repeated, {}, {}, {}, {}, {}, {}, 0, wrong_shape);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "emission animation accepted an unrelated shape ordinal");
    const auto retried = renderer.render(identity, repeated);
    require(retried.report.draws == 2 && pixel(retried, 64, 48) == red_surface,
            "a later frame lost its authored emission defaults");

    auto& skinned = asset.meshes.front();
    skinned.joint_count = 1;
    skinned.skin.assign(3, native_scene::SkinInfluence{{0, 0, 0, 0}, {255, 0, 0, 0}});
    auto animation = place(renderer.register_asset(asset), {255, 255, 255, 255}, 0, .2f);
    animation.palette_offset = 0;
    const std::array<native_scene::BoneMatrix, 1> pose{place(0, red, .4f, .2f).model};
    const auto moved = renderer.render(identity, std::span(&animation, 1), {}, pose);
    require(pixel(moved, 90, 48) == green_surface && pixel(moved, 60, 48) == black,
            "skinned surface emission lost the current palette or emission material");

    const std::array skin_motion{native_scene::SurfaceEmissionMotion{0, display_shape, {1, 1, .25f, .5f}, .25f}};
    const auto animated_skin = renderer.render(identity, std::span(&animation, 1), {}, pose, {}, {}, {}, {}, 0, skin_motion);
    const auto dim_red = pixel(animated_skin, 90, 48);
    require(dim_red[0] > 0 && dim_red[0] < red_surface[0] && dim_red[1] == 0 && dim_red[2] == 100 &&
            pixel(animated_skin, 60, 48) == black,
            "skinned surface emission lost the instance's animated UV transform, intensity or pose");
    auto second_skin = animation;
    second_skin.palette_offset = 1;
    const std::array skin_instances{animation, second_skin};
    const std::array bones{place(0, red, 4.f, .2f).model, pose.front()};
    const std::array skin_overrides{
        native_scene::SurfaceEmissionMotion{0, display_shape, {1, 1, .75f, .5f}, 1.f},
        native_scene::SurfaceEmissionMotion{1, display_shape, {1, 1, .25f, .5f}, .25f},
    };
    const auto compacted = renderer.render(identity, skin_instances, {}, bones, {}, {}, {}, {}, 0, skin_overrides);
    require(compacted.report.culled_instances == 1 && compacted.report.draws == 1 &&
            compacted.rgba == animated_skin.rgba,
            "culling a skinned emitter changed another instance's animation");
}

void test_furnishing_water_refraction() {
    const Mesh triangle{{{-.35f, -.4f, 0}, {.35f, -.4f, 0}, {0, .4f, 0}}, {0, 1, 2}};
    const Texture fallback{1, 1, {255, 255, 255, 255}};
    OffscreenRenderer renderer(128, 96, std::span(&triangle, 1), std::span(&fallback, 1), {.soft_depth = true});
    const Texture neutral{.width = 4, .height = 4, .rgba = std::vector<uint8_t>(16), .bc5_signed = true};
    if (!renderer.supports_streamed_block_texture(neutral)) return;
    auto water = triangle;
    water.indices = {0, 2, 1};
    water.texture = 0;
    water.texcoords = {{0, 0}, {1, 0}, {0.5f, 1}};
    water.surface_normals.assign(3, {0, 0, -1});
    water.surface_tangents.assign(3, {1, 0, 0, 1});
    water.furnishing_water = native_scene::FurnishingWaterMaterial{
        .second_normal = 1, .transmission = {.25f, .25f, .25f}, .fog_end = 1.f};
    const auto pool = renderer.register_asset({.meshes = {water}, .textures = {neutral, neutral}});
    const auto surface = place(pool, {255, 255, 255, 255}, 0.f, .2f);
    for (const auto background : {red, green}) {
        const auto refracted = pixel(renderer.render(identity, std::array{surface, place(0, background, 0, .6f)}), 64, 48);
        const auto channel = background == red ? 0u : 1u;
        const auto other = 1u - channel;
        require(refracted[channel] > refracted[other] + 40 && refracted[channel] < 240,
                "furnishing water lost the opaque scene color or its current view");
    }
    const auto nearer = pixel(renderer.render(identity, std::array{surface, place(0, blue, 0, .1f)}), 64, 48);
    require(nearer == blue, "furnishing water overwrote closer geometry");

    auto ring = triangle;
    ring.texture = 0;
    ring.texcoords = water.texcoords;
    ring.alpha_blend = true;
    ring.soft_depth = native_scene::SoftDepthMaterial{.unlit_pigment = true, .furnishing_impact = native_scene::FurnishingImpact::ring};
    Texture ring_mask{130, 130, std::vector<uint8_t>(130 * 130 * 4, 255)};
    for (size_t y = 0; y < 130; ++y)
        for (size_t x = 65; x < 130; ++x) ring_mask.rgba[4 * (130 * y + x)] = 0;
    const auto impact = renderer.register_asset({.meshes = {ring}, .textures = {ring_mask}});
    auto light = place(impact, red, 0, .4f);
    light.rgba = {.1f, .1f, 0.f, .75f};
    const auto dark = place(0, black, 0, .6f);
    auto floor = triangle;
    floor.texture = 0;
    floor.texcoords = water.texcoords;
    Texture stripe{32, 1, std::vector<uint8_t>(32 * 4, 255), false, true};
    for (size_t x = 0; x < 32; ++x) {
        stripe.rgba[4 * x] = x % 4 < 2 ? 255 : 0;
        stripe.rgba[4 * x + 1] = x % 4 < 2 ? 0 : 255;
        stripe.rgba[4 * x + 2] = 0;
    }
    const auto patterned = renderer.register_asset({.meshes = {floor}, .textures = {stripe}});
    const auto background = place(patterned, {255, 255, 255, 255}, 0, .6f);
    const auto dry = renderer.render(identity, std::array{light, dark});
    const auto pool_only = renderer.render(identity, std::array{surface, background});
    const auto filtered = renderer.render(identity, std::array{light, surface, background});
    unsigned rippled = 0;
    for (uint32_t y = 38; y <= 56; ++y) for (uint32_t x = 54; x <= 74; ++x) {
        require(pixel(dry, x, y) == black, "furnishing height leaked into scene color");
        rippled += pixel(filtered, x, y) != pixel(pool_only, x, y);
    }
    require(rippled >= 5, "furnishing water did not use the gradients of the live impact height");

    auto droplet = triangle;
    droplet.indices = water.indices;
    droplet.texture = 0;
    droplet.texcoords = water.texcoords;
    droplet.alpha_blend = true;
    droplet.soft_depth = native_scene::SoftDepthMaterial{.water_droplet = true};
    const auto splash = renderer.register_asset({.meshes = {droplet}, .textures = {fallback}});
    const auto in_front = place(splash, {255, 255, 255, 128}, 0.f, .15f);
    const auto below = place(splash, {255, 255, 255, 128}, 0.f, .25f);
    const auto water_color = pixel(pool_only, 64, 48);
    require(pixel(renderer.render(identity, std::array{surface, background, in_front}), 64, 48) != water_color &&
            pixel(renderer.render(identity, std::array{surface, background, below}), 64, 48) == water_color,
            "swimming droplet did not blend in scene color with ordinary water depth");
}

void test_normal_mapped_surface_emission() {
    const Mesh triangle{{{-.35f, -.4f, 0}, {.35f, -.4f, 0}, {0, .4f, 0}}, {0, 1, 2}};
    const Texture albedo{1, 1, {0, 0, 100, 255}};
    OffscreenRenderer renderer(128, 96, std::span(&triangle, 1), std::span(&albedo, 1));
    // The first BC5 block leaves the vertex normal intact. The second points along -T.
    Texture normal{8, 4, std::vector<uint8_t>(32), false, true, false, true};
    normal.rgba[16] = normal.rgba[17] = 0x81;
    if (!renderer.supports_streamed_block_texture(normal)) return;

    constexpr uint32_t shape = 7;
    auto face = triangle;
    face.indices = {0, 2, 1};
    face.texture = 0;
    face.texcoords.assign(3, {.125f, .5f});
    face.surface_normals.assign(3, {0, 0, -1});
    face.surface_tangents.assign(3, {1, 0, 0, 1});
    face.surface_emission = native_scene::SurfaceEmission{
        1, {1, 1, 0, 0}, .5f, false, shape, native_scene::SurfaceEmissionEdge{2, 2.f, 1.f},
    };
    auto tangent = face;
    tangent.texcoords.assign(3, {.625f, .5f});
    auto skinned = face;
    skinned.joint_count = 1;
    skinned.skin.assign(3, native_scene::SkinInfluence{{0, 0, 0, 0}, {255, 0, 0, 0}});
    const Texture colored{4, 1, {0, 0, 100, 255, 0, 0, 140, 255, 0, 0, 100, 255, 0, 0, 100, 255}, false, true};
    const Texture glow{4, 1, {128, 0, 0, 255, 0, 128, 0, 255, 128, 0, 0, 255, 0, 128, 0, 255}, true, true};
    auto back = face;
    back.indices = triangle.indices;
    native_scene::Scene asset;
    asset.meshes = {face, tangent, skinned, back};
    asset.textures = {colored, glow, normal};
    const auto base = renderer.register_asset(asset);
    constexpr Rgba white{255, 255, 255, 255};
    constexpr Rgba unlit{0, 0, 100, 255};
    const auto face_on = place(base, white, 0, .2f);
    const auto tilted_normal = place(base + 1, white, 0, .2f);
    const auto back_face = place(base + 3, white, 0, .2f);
    const auto behind = place(0, green, 0, .4f);
    const auto in_front = place(0, green, 0, .1f);

    const std::array<float, 16> perspective{
        1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, -.1f, 0, 0, 1, 0,
    };
    const auto head_on = pixel(renderer.render(perspective, std::array{face_on, behind}), 64, 48);
    const auto sideways = pixel(renderer.render(identity, std::array{behind, tilted_normal}), 64, 48);
    require(head_on[0] >= 91 && head_on[0] <= 94 && head_on[1] == 0 && head_on[2] == 100 &&
            sideways == unlit,
            "the opaque emission did not use its perspective eye or signed normal map");
    require(pixel(renderer.render(identity, std::array{tilted_normal, behind, in_front}), 64, 48) == green,
            "edge-mapped opaque emission did not retain depth testing and writes");
    require(pixel(renderer.render(identity, std::array{back_face, behind}), 64, 48) == green,
            "the front-only surface emission pass showed the back face");

    const std::array<float, 16> oblique{
        .5f, 0, -.8660254f, 0, 0, 1, 0, 0, .21650635f, 0, .125f, .5f, 0, 0, 0, 1,
    };
    const auto oblique_face = pixel(renderer.render(oblique, std::span(&face_on, 1)), 53, 48);
    const auto oblique_tangent = pixel(renderer.render(oblique, std::span(&tilted_normal, 1)), 53, 48);
    require(oblique_face[0] > 0 && oblique_face[0] < head_on[0] && oblique_tangent[0] > oblique_face[0],
            "edge emission did not track the direction to the camera and the signed tangent");

    auto posed = place(base + 2, white, 0, .2f);
    posed.palette_offset = 0;
    const std::array<native_scene::BoneMatrix, 1> pose{place(0, red, .4f, 0).model};
    std::array motion{native_scene::SurfaceEmissionMotion{0, shape, {1, 1, .25f, 0}, .5f}};
    const auto animated = renderer.render(identity, std::span(&posed, 1), {}, pose, {}, {}, {}, {}, 0, motion);
    const auto shifted = pixel(animated, 90, 48);
    require(shifted[0] == 0 && shifted[1] == head_on[0] && shifted[2] == 140 && pixel(animated, 60, 48) == black,
            "the skinned emission and albedo lost their shared animated UV or pose");
    motion[0].uv_transform[2] = .5f;
    const auto grazing = renderer.render(identity, std::span(&posed, 1), {}, pose, {}, {}, {}, {}, 0, motion);
    require(pixel(grazing, 90, 48) == unlit, "the signed normal map lost the shared animated UV");
}

void test_resident_face_material() {
    const Mesh triangle{{{-.35f, -.4f, 0}, {.35f, -.4f, 0}, {0, .4f, 0}}, {0, 1, 2}};
    const Texture fallback{1, 1, {0, 255, 0, 255}};
    OffscreenRenderer renderer(128, 96, std::span(&triangle, 1), std::span(&fallback, 1));
    // Equal albedo and Mix for both normals. BC5 encodes +N in the first block and -T in the second.
    Texture normal{8, 4, std::vector<uint8_t>(32), false, true, false, true};
    normal.rgba[16] = normal.rgba[17] = 0x81;
    if (!renderer.supports_streamed_block_texture(normal)) return;

    auto eye = triangle;
    eye.indices = {0, 2, 1};
    eye.texture = 0;
    eye.texcoords.assign(3, {.125f, .5f});
    eye.surface_normals.assign(3, {0, 0, -1});
    eye.surface_tangents.assign(3, {1, 0, 0, 1});
    eye.resident_face = native_scene::ResidentFaceMaterial{1, 2, 3, {.1f, .2f, .3f}, {.6f, 0, 0}, {0, .4f, 0}, true};
    auto tangent = eye;
    tangent.texcoords.assign(3, {.625f, .5f});
    auto mouth = eye;
    mouth.resident_face->eye = false;
    auto back = eye;
    back.indices = triangle.indices;
    auto skinned = eye;
    skinned.joint_count = 1;
    skinned.skin.assign(3, native_scene::SkinInfluence{{0, 0, 0, 0}, {255, 0, 0, 0}});
    native_scene::Scene asset;
    asset.meshes = {eye, tangent, mouth, back, skinned};
    asset.textures = {fallback, Texture{1, 1, {0, 0, 100, 128}, true}, Texture{1, 1, {128, 0, 0, 255}}, normal};
    const auto first = renderer.register_asset(asset);
    constexpr Rgba white{255, 255, 255, 255};
    const auto eye_on = place(first, white, 0, .2f);
    const auto eye_side = place(first + 1, white, 0, .2f);
    const auto mouth_on = place(first + 2, white, 0, .2f);
    const auto back_on = place(first + 3, white, 0, .2f);
    const auto same_depth = place(0, green, 0, .2f);
    const auto frontal = pixel(renderer.render(identity, std::array{same_depth, eye_on}), 64, 48);
    const auto grazing = pixel(renderer.render(identity, std::span(&eye_side, 1)), 64, 48);
    const auto lips = pixel(renderer.render(identity, std::span(&mouth_on, 1)), 64, 48);
    require(frontal[0] >= 62 && frontal[0] <= 65 && frontal[1] >= 147 && frontal[1] <= 151 && frontal[3] == 255 &&
            grazing[0] >= 158 && grazing[0] <= 162 && grazing[1] == frontal[1] &&
            lips[0] == frontal[0] && lips[1] >= 88 && lips[1] <= 91,
            "resident eye or mouth lost its stock color equation, signed rim, or equal-depth visibility");
    require(pixel(renderer.render(identity, std::array{same_depth, back_on}), 64, 48) == green &&
            pixel(renderer.render(identity, std::array{eye_on, place(0, green, 0, .4f)}), 64, 48) == frontal,
            "resident face material lost front-face visibility or depth writes");

    const native_scene::OutdoorLighting light{{1, 1, 1, 1}, {}, {}, {0, 0, 1}, 10, 0};
    const auto lit_front = pixel(renderer.render(identity, std::span(&eye_on, 1), {}, {}, {}, {}, {}, light), 64, 48);
    const auto lit_side = pixel(renderer.render(identity, std::span(&eye_side, 1), {}, {}, {}, {}, {}, light), 64, 48);
    require(lit_front[1] > frontal[1] && lit_side[1] < frontal[1], "resident typed diffuse ignored mapped normals");

    const DrumParameters drum{{}, {90, 106.466667f, 1, 90}};
    const auto curved = pixel(renderer.render(identity, std::span(&eye_on, 1), drum), 64, 24);
    auto posed = place(first + 4, white, 0, .5f);
    posed.palette_offset = 0;
    const std::array<native_scene::BoneMatrix, 1> pose{{{1, 0, 0, .4f, 0, .5f, -.8660254f, 0, 0, .8660254f, .5f, 0}}};
    const auto posed_frame = renderer.render(identity, std::span(&posed, 1), {}, pose);
    const auto rotated = pixel(posed_frame, 90, 48);
    require(curved[0] > frontal[0] && curved[0] < grazing[0] && curved[1] == frontal[1] && rotated == curved &&
            pixel(posed_frame, 64, 48) == black, "resident face lost its Drum or skinned tangent basis");
}

void test_material_shadow_receivers() {
    constexpr std::array<float, 16> camera{
        1, 0, 0, 0,
        0, 0, 1, 0,
        0, -1, 0, .8f,
        0, 0, 0, 1,
    };
    std::array<Mesh, 3> meshes{{
        {{{-.95f, 0, -.95f}, {.95f, 0, -.95f}, {-.95f, 0, .95f}, {.95f, 0, .95f}}, {0, 1, 2, 1, 3, 2}},
        {{{-.4f, .5f, -.25f}, {-.15f, .5f, -.25f}, {-.4f, .5f, .25f}, {-.15f, .5f, .25f}}, {0, 1, 2, 1, 3, 2}},
        {{{-.08f, .02f, .03f}, {.45f, .02f, .03f}, {-.08f, .02f, .24f}, {.45f, .02f, .24f}}, {0, 1, 2, 1, 3, 2}},
    }};
    meshes[0].grass = native_scene::GrassTextures{0, 1};
    meshes[2].casts_directional_shadow = false;
    const std::array textures{Texture{1, 1, {128, 0, 0, 128}}, Texture{1, 1, {160, 160, 160, 255}, true, true}};
    const native_scene::GrassParameters grass{{0, 0, 0, .5f}, {0, 0, 0, .5f}, {1, 1, 0, 0}, {.2f, .2f, 0, .8f}, 0};
    const native_scene::OutdoorLighting light{{1, 1, 1, 1}, {1, 1, 1, 1}, {1, 1, 1, 1}, {.707107f, -.707107f, 0}, .75f, .45f};
    const Rgba gray{160, 160, 160, 255};
    const std::array instances{place(0, gray, 0, 0), place(1, red, 0, 0), place(2, gray, 0, 0)};
    const std::array reversed{instances[2], instances[0], instances[1]};
    native_scene::ParkProbeSurfaceState source{};
    source.light_grid.cell_size = {1, 1, 1};
    source.light_grid.cell_count = {1, 1, 1};
    OffscreenRenderer unshadowed(128, 96, meshes, textures);
    OffscreenRenderer legacy(128, 96, meshes, textures, {.shadows = true});
    OffscreenRenderer direct(128, 96, meshes, textures, {.shadows = true, .material_shadows = true});
    const auto render = [&](OffscreenRenderer& renderer, const auto& objects,
                            const std::optional<native_scene::ParkProbeSurfaceState>& surface) {
        return renderer.render(camera, objects, {}, {}, grass, {}, {}, light, 0, {}, {}, {}, {}, {}, {}, {}, surface);
    };
    require(direct.render(camera, instances, {}, {}, grass).rgba ==
                legacy.render(camera, instances, {}, {}, grass).rgba,
            "an initial frame without a shadow map changed grass lighting");
    const auto flat = render(unshadowed, instances, {});
    const auto post = render(legacy, instances, {});
    require(render(direct, instances, {}).rgba == post.rgba, "missing authored weight did not retain the legacy shadow");
    const auto zero = render(direct, instances, source);
    require(zero.report.material_shadow_terrain_draws == 1 &&
                pixel(zero, 77, 45) == pixel(flat, 77, 45) && pixel(post, 77, 45)[0] < pixel(flat, 77, 45)[0],
            "a material receiver with authored zero weight was shaded by the fallback pass");
    require(pixel(zero, 77, 53) == pixel(post, 77, 53) && pixel(post, 77, 53)[0] < pixel(flat, 77, 53)[0] &&
                pixel(render(direct, reversed, source), 77, 53) == pixel(post, 77, 53),
            "the nearest fallback receiver did not retain its legacy shadow in both draw orders");
    source.directional_shadow_weight = 1;
    const auto shaded = render(direct, instances, source);
    require(pixel(shaded, 77, 45)[0] < pixel(zero, 77, 45)[0] && pixel(shaded, 77, 45)[0] > 0 &&
                pixel(shaded, 30, 45) == pixel(zero, 30, 45) && pixel(shaded, 77, 53) == pixel(post, 77, 53),
            "native terrain shadow did not isolate directional light at the caster silhouette");
}

void test_streamed_shadow_caster_material() {
    using namespace native_scene;
    constexpr std::array<float, 16> top_down{
        1, 0, 0, 0, 0, 0, 1, 0, 0, -1, 0, .8f, 0, 0, 0, 1,
    };
    const Mesh ground{{{-.95f, 0, -.95f}, {.95f, 0, -.95f}, {-.95f, 0, .95f}, {.95f, 0, .95f}},
                      {0, 1, 2, 1, 3, 2}};
    const Texture white{1, 1, {255, 255, 255, 255}};
    OffscreenRenderer renderer(128, 96, std::span(&ground, 1), std::span(&white, 1), {.shadows = true});
    const Texture normal{.width = 4, .height = 4, .rgba = std::vector<uint8_t>(16), .bc5_signed = true};
    if (!renderer.supports_streamed_block_texture(normal)) return;

    Mesh face{{{-.65f, .5f, -.25f}, {-.15f, .5f, -.25f}, {-.65f, .5f, .25f}, {-.15f, .5f, .25f}},
              {0, 2, 1, 1, 2, 3}, {{0, 0}, {1, 0}, {0, 1}, {1, 1}}, 0};
    face.joint_count = 1;
    face.skin.assign(4, SkinInfluence{{0, 0, 0, 0}, {255, 0, 0, 0}});
    face.surface_normals.assign(4, {0, 1, 0});
    face.surface_tangents.assign(4, {1, 0, 0, 1});
    face.resident_face = ResidentFaceMaterial{1, 2, 3, {.4f, .3f, .2f}};
    const Scene asset{.meshes = {face}, .textures = {white, Texture{1, 1, {255, 255, 255, 255}, true}, white, normal}};
    const auto caster = renderer.register_asset(asset);
    auto instances = std::array{place(0, {180, 180, 180, 255}, 0, 0), place(caster, red, 0, 0)};
    instances[1].palette_offset = 0;
    const OutdoorLighting light{{1, 1, 1, 1}, {1, 1, 1, 1}, {1, 1, 1, 1}, {.707107f, -.707107f, 0}, 3, 1};

    const auto bare = renderer.render(top_down, std::span(instances).first(1), {}, {}, {}, {}, {}, light);
    const std::array<BoneMatrix, 1> rest{place(0, red, 0, 0).model};
    const std::array<BoneMatrix, 1> pose{place(0, red, 0, .65f).model};
    const auto initial = renderer.render(top_down, instances, {}, rest, {}, {}, {}, light);
    const auto moved = renderer.render(top_down, instances, {}, pose, {}, {}, {}, light);
    require(initial.report.shadow_draws == 2 && moved.report.shadow_draws == 2 &&
            pixel(initial, 77, 48)[0] < pixel(bare, 77, 48)[0] && pixel(moved, 77, 48) == pixel(bare, 77, 48) &&
            pixel(initial, 77, 80) == pixel(bare, 77, 80) && pixel(moved, 77, 80)[0] < pixel(bare, 77, 80)[0],
            "a streamed mapped material did not cast a shadow at its evaluated bone pose");
}

void test_streamed_animated_cutout() {
    using namespace native_scene;
    constexpr std::array<float, 16> top_down{
        1, 0, 0, 0, 0, 0, 1, 0, 0, -1, 0, .8f, 0, 0, 0, 1,
    };
    const Mesh ground{{{-.95f, 0, -.95f}, {.95f, 0, -.95f}, {-.95f, 0, .95f}, {.95f, 0, .95f}},
                      {0, 1, 2, 1, 3, 2}};
    const Texture white{1, 1, {255, 255, 255, 255}};
    OffscreenRenderer renderer(128, 96, std::span(&ground, 1), std::span(&white, 1), {.shadows = true});
    Mesh face{{{-.65f, .5f, -.25f}, {-.15f, .5f, -.25f}, {-.65f, .5f, .25f}, {-.15f, .5f, .25f}},
              {0, 2, 1, 1, 2, 3}, {{0, 0}, {1, 0}, {0, 1}, {1, 1}}, 0};
    face.alpha_cutoff = .5f;
    face.furnishing_uv = FurnishingUvMotion::axis_aligned;
    face.furnishing_opacity = 1;
    face.joint_count = 1;
    face.skin.assign(4, SkinInfluence{{0, 0, 0, 0}, {255, 0, 0, 0}});
    const Texture pigment{1, 1, {255, 0, 0, 255}};
    const Texture striped{2, 1, {0, 0, 0, 255, 255, 255, 255, 255}};
    const auto caster = renderer.register_asset(Scene{.meshes = {face}, .textures = {pigment, striped}});
    auto instances = std::array{place(0, {180, 180, 180, 255}, 0, 0), place(caster, red, 0, 0)};
    instances[1].palette_offset = 0;
    instances[1].rgba = {1, 1, 0, 0};
    const OutdoorLighting light{{1, 1, 1, 1}, {1, 1, 1, 1}, {1, 1, 1, 1}, {.707107f, -.707107f, 0}, 3, 1};
    const std::array<BoneMatrix, 1> rest{place(0, red, 0, 0).model};
    const auto bare = renderer.render(top_down, std::span(instances).first(1), {}, {}, {}, {}, {}, light);
    const auto initial = renderer.render(top_down, instances, {}, rest, {}, {}, {}, light);
    instances[1].rgba[2] = .5f;
    const auto shifted = renderer.render(top_down, instances, {}, rest, {}, {}, {}, light);
    require(pixel(initial, 30, 48) == pixel(bare, 30, 48) &&
            pixel(shifted, 46, 48) == pixel(bare, 46, 48) &&
            pixel(initial, 46, 48) == pixel(shifted, 30, 48) &&
            pixel(initial, 46, 48)[0] > pixel(initial, 46, 48)[1],
            "animated cutout color ignored its evaluated opacity transform");
    require(initial.report.shadow_draws == 2 && shifted.report.shadow_draws == 2 &&
            pixel(initial, 62, 48) == pixel(bare, 62, 48) && pixel(shifted, 78, 48) == pixel(bare, 78, 48) &&
            pixel(initial, 78, 48)[0] < pixel(bare, 78, 48)[0] &&
            pixel(shifted, 62, 48)[0] < pixel(bare, 62, 48)[0],
            "animated cutout shadow ignored its evaluated opacity transform");
}

void test_streamed_soft_depth() {
    const Mesh triangle{{{-.8f, -.8f, 0}, {.8f, -.8f, 0}, {0, .8f, 0}}, {0, 2, 1}};
    const Texture white{1, 1, {255, 255, 255, 255}};
    OffscreenRenderer renderer(128, 96, std::span(&triangle, 1), std::span(&white, 1), {.soft_depth = true});
    auto faded = triangle;
    faded.texture = 0;
    faded.texcoords.assign(3, {.5f, .5f});
    faded.alpha_blend = true;
    faded.soft_depth = native_scene::SoftDepthMaterial{.8f, .05f};
    auto optical = faded;
    optical.texture = 1;
    optical.soft_depth->optical_density = true;
    auto star = optical;
    star.texture = 2;
    star.soft_depth = native_scene::SoftDepthMaterial{.fade_range = .2f, .optical_density = true,
                                                      .oops_star_depth_bias = .25f};
    native_scene::Scene asset;
    asset.meshes = {faded, optical, star};
    asset.textures = {white, Texture{1, 1, {128, 128, 128, 255}, true}, Texture{2, 1, {255, 0, 0, 255, 255, 0, 0, 255}}};
    const auto first = renderer.register_asset(asset);

    const auto center = [&](const auto& camera, const auto& instances) {
        return pixel(renderer.render(camera, instances), 64, 48);
    };
    const auto half = [](Rgba color) {
        return color[0] >= 127 && color[0] <= 128 && color[1] == 0 && color[2] >= 127 && color[2] <= 128;
    };
    const auto shell = place(first, red, 0, .2f);
    const auto background = place(0, blue, 0, .6f);
    require(half(center(identity, std::array{background, shell})) &&
            center(identity, std::array{background, place(first, red, 0, .58f)}) == blue &&
            center(identity, std::array{shell}) == red,
            "streamed soft depth lost its orthographic fade, alpha reference, or uncovered opacity");

    // W is world Z. NDC depth is 1 - 1/Z, so a buffer-depth difference cannot stand in for view distance.
    constexpr std::array<float, 16> perspective{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, -1, 0, 0, 1, 0};
    require(half(center(perspective, std::array{place(0, blue, 0, 2.4f), place(first, red, 0, 2.f)})),
            "streamed soft depth did not reconstruct the perspective view distance");
    const auto density = center(identity, std::array{place(first + 1, {255, 255, 255, 255}, 0, .2f)});
    require(density[0] >= 134 && density[0] <= 137 && density[0] == density[1] && density[1] == density[2],
            "soft particle color did not use its authored optical-density transfer");

    const auto crosses_depth = [&](const auto& camera, float opaque, float particle) {
        const auto pixel = center(camera, std::array{place(0, blue, 0, opaque), place(first + 2, blue, 0, particle)});
        return pixel[0] >= 17 && pixel[0] <= 21 && pixel[1] == 0 && pixel[2] >= 234 && pixel[2] <= 238;
    };
    require(crosses_depth(identity, .6f, .8f) && crosses_depth(perspective, 2.4f, 2.6f),
            "authored particle depth did not reach both the hardware test and soft intersection");

    faded.joint_count = 1;
    faded.skin.assign(3, native_scene::SkinInfluence{{0, 0, 0, 0}, {255, 0, 0, 0}});
    const native_scene::Scene skinned{.meshes = {faded}, .textures = {white}};
    const auto before = renderer.streamed_asset_usage().bytes;
    require(!renderer.register_ready_asset(skinned) && renderer.streamed_asset_usage().bytes == before,
            "a warm rigid soft-depth pass concealed a cold skinned pass");
    renderer.prepare_asset_pipelines(skinned);
    require(renderer.streamed_asset_usage().bytes == before, "soft-depth pipeline preparation uploaded asset data");
    const auto slot = renderer.register_ready_asset(skinned).value_or(UINT32_MAX);
    require(slot == first + asset.meshes.size(), "prepared soft depth lost its normal registration slot");
    auto skinned_shell = place(slot, red, 0, .2f);
    skinned_shell.palette_offset = 0;
    const std::array<native_scene::BoneMatrix, 1> pose{place(0, red, 0, 0).model};
    require(half(pixel(renderer.render(identity, std::array{background, skinned_shell}, {}, pose), 64, 48)),
            "prepared skinned soft depth did not preserve intersection shading");
}

void test_indoor_surfaces() {
    using namespace native_scene;
    const Mesh triangle{{{-.35f, -.55f, 0}, {.35f, -.55f, 0}, {0, .55f, 0}}, {0, 2, 1}};
    const Texture normal{.width = 4, .height = 4, .rgba = std::vector<uint8_t>(16), .bc5_signed = true};
    const Texture fallback{1, 1, {20, 60, 30, 255}};
    OffscreenRenderer renderer(128, 96, std::span(&triangle, 1), std::span(&fallback, 1), {.park_surfaces = true});
    if (!renderer.supports_streamed_block_texture(normal)) return;

    auto floor = triangle;
    floor.texture = 0;
    floor.texcoords.assign(3, {.5f, .5f});
    floor.surface_normals.assign(3, {0, 0, -1});
    floor.surface_tangents.assign(3, {1, 0, 0, 1});
    floor.park_surface = ParkSurfaceMaterial{.albedo = 1, .normal = 2, .mix = 3,
        .roughness_channel = 2, .dielectric_f0 = .04f, .indoor_roughness_scale = .9f};
    auto wall = floor;
    wall.park_surface->indoor_probe_required = true;
    const Texture albedo{.width = 1, .height = 1, .rgba = {128, 128, 128, 255}, .srgb = true};
    const Texture mix{1, 1, {0, 255, 128, 255}};
    const auto first = renderer.register_asset({.meshes = {floor, wall}, .textures = {fallback, albedo, normal, mix}});
    const Rgba white{255, 255, 255, 255};
    const std::array instances{place(first, white, -.48f, .3f), place(first + 1, white, .48f, .3f)};

    IndoorLighting room{{{1, 1, 1, 1}, {1, 1, 1, 1}, {1, 1, 1, 1}, {0, 0, 1}, 3.f, .5f}};
    IndoorSurfaceEnvironment environment{};
    environment.probe_eye_gain[3] = 1.f;
    environment.probe_saturation = 1.f;
    const auto shade = [&](const IndoorLighting& light, const std::optional<RoomProbeFrame>& probe = std::nullopt,
                           uint64_t source = 0) {
        return renderer.render(identity, instances, {}, {}, {}, {}, {}, {}, source, {}, {}, {}, {}, {}, {}, {}, {}, {}, {},
                               probe, light, environment);
    };
    const auto baseline = renderer.render(identity, instances);
    const auto lit = shade(room);
    room.lights.direction[2] = -1.f;
    const auto ambient = shade(room);

    Texture mask{.width = 2048, .height = 2048, .bc4 = true};
    mask.rgba.resize(texture_payload_bytes(mask));
    for (uint32_t size = 1024; size; size >>= 1)
        mask.lower_mips.emplace_back(texture_payload_bytes(mask, size, size));
    if (renderer.supports_streamed_block_texture(mask)) {
        renderer.register_room_projection_texture(mask);
        const RoomShadeProjection projection{room_shade_identity, 1.f};
        auto projected_environment = environment;
        projected_environment.shadow_weight = 1.f;
        projected_environment.shadow_falloff = {0.f, 0.f, 2.f, 1.f};
        room.lights.direction[2] = 1.f;
        const float direct_intensity = room.lights.direct_intensity;
        room.lights.direct_intensity = 0.f;
        const auto indirect_only = shade(room);
        room.lights.direct_intensity = direct_intensity;
        const auto projected = [&](const auto& evaluated) {
            return renderer.render(identity, instances, {}, {}, {}, {}, {}, {}, 0, {}, {}, {}, {}, {}, {}, {}, {}, {}, {},
                                   {}, room, evaluated, nullptr, {}, projection);
        };
        const auto masked = projected(projected_environment);
        require(masked.report.indoor_projected_shade_draws == 1 && pixel(masked, 34, 48) == pixel(indirect_only, 34, 48),
                "a black indoor projector changed ambient radiance or failed to attenuate direct light");
        projected_environment.shadow_falloff[2] = 0.f;
        projected_environment.shadow_falloff[3] = .01f;
        require(projected(projected_environment).rgba == lit.rgba && shade(room).rgba == lit.rgba,
                "the room projector ignored its radial bounds or leaked into the next frame");
        room.lights.direction[2] = -1.f;
    }

    const RoomProbeProxySource proxy{
        {{-8, -8, -8}, {8, -8, -8}, {8, 8, -8}, {-8, 8, -8},
         {-8, -8, 8}, {8, -8, 8}, {8, 8, 8}, {-8, 8, 8}},
        {0, 1, 2, 0, 2, 3, 4, 6, 5, 4, 7, 6, 0, 4, 5, 0, 5, 1,
         3, 2, 6, 3, 6, 7, 0, 3, 7, 0, 7, 4, 1, 5, 6, 1, 6, 2},
        {.5f, .5f, .5f, 1.f},
    };
    renderer.register_room_probe_proxy(RoomProbeProxyId::fish2_env_only, proxy);
    renderer.register_room_probe_proxy(RoomProbeProxyId::fish2_wall, proxy);
    const auto world = place(0, white, 0.f, 0.f).model;
    RoomProbeFrame probe{1, {}, {{RoomProbeProxyId::fish2_env_only, world}, {RoomProbeProxyId::fish2_wall, world}},
        {.diffuse = {{{0.f, 0.f, -1.f}, 1.125f, {4.f, 0.f, 0.f}}}}};
    require(shade(room, probe, 1).report.indoor_surface_draws == 1, "an incomplete room probe shaded a wall");
    probe.illuminance.diffuse.front().color = {0.f, 4.f, 0.f};
    for (uint64_t frame = 2; frame <= 6; ++frame)
        require(shade(room, probe, frame).report.indoor_surface_draws == 1, "an incomplete room probe shaded a wall");
    const auto indirect = shade(room, probe, 7);
    const auto shaded_wall = pixel(indirect, 94, 48);
    require(indirect.report.room_probe_atlas_ready && indirect.report.indoor_surface_draws == 2 &&
                shaded_wall[0] > pixel(baseline, 94, 48)[0] + 35 && shaded_wall[0] > shaded_wall[1] + 10,
            "the completed room probe did not use the captured diffuse light bank");
    shade(room, probe, 8);
    auto previous_light = probe;
    previous_light.illuminance.diffuse.front().color = {4.f, 0.f, 0.f};
    shade(room, previous_light, 9);
    RenderedFrame refreshed;
    for (uint64_t frame = 10; frame <= 14; ++frame) refreshed = shade(room, probe, frame);
    const auto refreshed_wall = pixel(refreshed, 94, 48);
    require(refreshed_wall[1] > refreshed_wall[0] + 10, "a new room probe generation did not refresh its light bank");
    const auto reset = renderer.render(identity, instances);
    require(lit.report.indoor_surface_draws == 1 && lit.report.park_surface_draws == 0 &&
                pixel(lit, 34, 48)[0] > pixel(ambient, 34, 48)[0] + 35 &&
                pixel(lit, 94, 48) == pixel(baseline, 94, 48),
            "the indoor light must shade the floor while the wall waits for its room probe");
    require(!reset.report.indoor_surface_draws && reset.rgba == baseline.rgba,
            "an outdoor or unlit frame reused the last indoor material inputs");
}

void test_furnishing_gradient() {
    using namespace native_scene;
    const Mesh triangle{{{-.8f, -.8f, 0}, {.8f, -.8f, 0}, {0, .8f, 0}}, {0, 2, 1}};
    const Texture white{1, 1, {255, 255, 255, 255}};
    OffscreenRenderer renderer(128, 96, std::span(&triangle, 1), std::span(&white, 1));
    auto graded = triangle;
    graded.texture = 0;
    graded.texcoords.assign(3, {.625f, .5f});
    graded.surface_normals.assign(3, {0, 0, -1});
    graded.surface_tangents.assign(3, {1, 0, 0, 1});
    graded.furnishing_gradient = FurnishingGradientMaterial{.normal = 2, .mix = 1, .indirect_scale = {1.f, 0.f},
                                                             .row = .5f};
    const Texture grade{.width = 2, .height = 1, .rgba = {255, 0, 0, 255, 0, 255, 0, 255},
                        .srgb = true, .clamp = true};
    const Texture mix{4, 1, {0, 0, 0, 255, 0, 0, 0, 255, 240, 0, 0, 255, 240, 0, 0, 255}};
    const Texture normal{.width = 4, .height = 4, .rgba = std::vector<uint8_t>(16), .bc5_signed = true};
    Scene source;
    source.meshes = {graded};
    source.textures = {grade, mix, normal};
    const auto first = renderer.register_asset(source);
    const auto background = place(0, blue, 0, .6f);
    const auto shade = [&](const auto& camera, float depth) {
        return pixel(renderer.render(camera, std::array{background, place(first, {255, 255, 255, 255}, 0, depth)}),
                     64, 48);
    };
    auto angled = identity;
    angled[2] = -.5f;
    require(shade(identity, .2f) == green && shade(angled, .2f) == red,
            "furnishing gradient lost the view-dependent indirect sample");
    require(shade(angled, .8f) == blue, "opaque furnishing gradation ignored scene depth");
}

void test_furniture_view_glass() {
    const Mesh triangle{{{-.8f, -.8f, 0}, {.8f, -.8f, 0}, {0, .8f, 0}}, {0, 2, 1}};
    const Texture white{1, 1, {255, 255, 255, 255}};
    OffscreenRenderer renderer(128, 96, std::span(&triangle, 1), std::span(&white, 1), {.soft_depth = true});
    auto pane = triangle;
    pane.alpha_blend = true;
    pane.texture = 0;
    pane.texcoords.assign(3, {.5f, .5f});
    pane.surface_normals.assign(3, {0, 0, -1});
    pane.surface_tangents.assign(3, {1, 0, 0, 1});
    pane.soft_depth = native_scene::SoftDepthMaterial{
        .view_glass = native_scene::ViewGlassMaterial{1, 2.f, .5f, 1.f}};
    auto ridged = pane;
    ridged.soft_depth->view_glass->normal = 2;
    Texture flat{.width = 4, .height = 4, .rgba = std::vector<uint8_t>(16), .bc5_signed = true};
    auto sideways = flat;
    sideways.rgba[0] = 127;
    sideways.rgba[1] = 127;
    native_scene::Scene asset;
    asset.meshes = {pane, ridged};
    asset.textures = {Texture{1, 1, {255, 255, 255, 64}}, flat, sideways};
    const auto first = renderer.register_asset(asset);
    const auto background = place(0, blue, 0, .6f);
    const auto shade = [&](uint32_t mesh, float depth) {
        return pixel(renderer.render(identity, std::array{background, place(mesh, red, 0, depth)}), 64, 48);
    };
    const auto front = shade(first, .2f);
    const auto grazing = shade(first + 1, .2f);
    require(front[0] == 64 && front[2] == 191 &&
                grazing[0] >= 191 && grazing[0] <= 192 && grazing[2] >= 63 && grazing[2] <= 64,
            "view-dependent glass did not combine the authored mask and signed normal");
    require(shade(first + 1, .8f) == blue, "view-dependent glass ignored opaque scene depth");
}

void test_mapped_particle_material() {
    using native_scene::ParticleMaterialMotion;
    using native_scene::ParticleMaterialParameters;
    using native_scene::ParticleSurfaceMaterial;
    using native_scene::ParticleSurfaceMode;
    using native_scene::SoftDepthMaterial;

    const Mesh triangle{{{-.35f, -.45f, 0}, {.35f, -.45f, 0}, {0, .45f, 0}}, {0, 2, 1}};
    const Texture white{1, 1, {255, 255, 255, 255}};
    OffscreenRenderer renderer(128, 96, std::span(&triangle, 1), std::span(&white, 1),
                               {.frustum_culling = true, .soft_depth = true, .prepare_streamed_effects = true});
    auto flower = triangle;
    flower.texcoords.assign(3, {.25f, .25f});
    flower.texture = 0;
    flower.alpha_blend = true;
    flower.soft_depth = SoftDepthMaterial{
        .fade_range = 1.f, .alpha_reference = 0.f, .optical_density = true,
        .particle_surface = ParticleSurfaceMaterial{ParticleSurfaceMode::layer_mix, 1, 2},
    };
    auto ripple = flower;
    ripple.texture = 3;
    ripple.soft_depth->particle_surface = ParticleSurfaceMaterial{ParticleSurfaceMode::warped_mask, 4};
    const auto prepared_generation = renderer.asset_material_generation();
    const auto first = renderer.register_ready_asset({
        .meshes = {flower, ripple},
        .textures = {
            {2, 1, {112, 0, 0, 0, 0, 255, 0, 0}, true, true},
            {2, 1, {0, 255, 0, 0, 0, 0, 112, 0}, true, true},
            {2, 1, {153, 153, 153, 0, 153, 153, 153, 128}, false, true},
            {1, 1, {255, 0, 0, 255}, false, true},
            {2, 2, {0, 0, 0, 255, 192, 192, 192, 0, 0, 0, 0, 255, 0, 0, 0, 255}, false, true},
        },
    });
    require(first && renderer.asset_material_generation() == prepared_generation,
            "mapped particle registration created a graphics pipeline after startup preparation");

    constexpr Rgba white_tint{255, 255, 255, 255};
    constexpr Rgba backdrop{30, 40, 50, 255};
    const std::array instances{
        place(*first, white_tint, 3.f, .5f),
        place(*first, white_tint, -.5f, .2f),
        place(0, backdrop, 0, .8f),
        place(*first + 1, {0, 112, 0, 255}, .5f, .7f),
        place(*first, white_tint, -.5f, .6f),
        place(*first + 1, white_tint, 0, .1f),
    };
    ParticleMaterialParameters near_flower;
    near_flower.secondary_uv[2] = .5f;
    near_flower.mask_uv[2] = .5f;
    near_flower.texture_mix[0] = .6f - 1.f / 6.f;
    auto far_flower = near_flower;
    far_flower.texture_mix[0] = .6f;
    ParticleMaterialParameters warped_ripple;
    warped_ripple.secondary_uv[3] = .5f;
    warped_ripple.texture_mix = {0, 0, .5f, .5f};
    const std::array motion{
        ParticleMaterialMotion{0, {}},
        ParticleMaterialMotion{1, near_flower},
        ParticleMaterialMotion{3, warped_ripple},
        ParticleMaterialMotion{4, far_flower},
    };
    const auto draw = [&](std::span<const ParticleMaterialMotion> shading) {
        return renderer.render(identity, instances, {}, {}, {}, {}, {}, {}, 0, {},
                               {}, {}, {}, {}, {}, {}, {}, {}, shading);
    };
    const auto frame = draw(motion);
    const auto layered = pixel(frame, 32, 48);
    const auto warped = pixel(frame, 96, 48);
    require(frame.report.culled_instances == 1 && frame.report.draws == 4 && pixel(frame, 64, 48) == backdrop,
            "mapped motion did not survive culling or a mapped draw borrowed an unrelated record");
    // Source mask G is exposed as alpha. Each flower contributes at 128/255 coverage.
    // The red far layer sits behind the half-red, half-blue near layer in linear pigment space.
    require(layered[0] >= 69 && layered[0] <= 72 && layered[1] == 0 && layered[2] >= 40 && layered[2] <= 42 &&
                layered[3] == 128,
            "mapped flower lost its independent texture UVs, two-channel mask or sorted alpha");
    // Noise moves (+U, -V) into the one texel with red 192 and alpha zero.
    require(warped[0] == 0 && warped[1] >= 149 && warped[1] <= 152 && warped[2] == 0 && warped[3] == 192,
            "mapped ripple lost its two-axis noise displacement or mask red channel");

    auto unwarped = motion;
    unwarped[2].shading.texture_mix = {};
    const auto control = draw(unwarped);
    require(pixel(control, 32, 48) == layered && pixel(control, 96, 48) == black,
            "ripple motion update reused stale parameters or altered a different mapped instance");
}

void test_streamed_house_entrance() {
    const Mesh triangle{{{-.8f, -.8f, 0}, {.8f, -.8f, 0}, {0, .8f, 0}}, {0, 2, 1}};
    const Texture white{1, 1, {255, 255, 255, 255}};
    OffscreenRenderer renderer(128, 96, std::span(&triangle, 1), std::span(&white, 1), {.soft_depth = true});
    auto panel = triangle;
    panel.texture = 0;
    panel.texcoords.assign(3, {1.f, 0.f});
    panel.alpha_blend = true;
    native_scene::HouseEntranceMaterial colors{};
    colors.colors[0][3] = 1.f;
    colors.colors[2] = {1, 0, 0, 1};
    colors.colors[4] = {0, 1, 0, 1};
    colors.emission = colors.force_alpha = colors.prepass_alpha = 1.f;
    panel.soft_depth = native_scene::SoftDepthMaterial{.8f, 0.f, false, colors};
    native_scene::Scene asset;
    asset.meshes = {panel, panel};
    asset.textures = {white};
    const auto first = renderer.register_asset(asset);
    constexpr std::array<float, 16> camera{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, -1, 0, 0, 1, 0};
    const auto samples = std::array{place(0, blue, 0, 2.4f), place(first, red, 0, 2.f)};
    native_scene::HouseEntranceEnvironment env{};
    env.dark_fog_plane = {0, 0, -1, 0};
    env.sun_direction = {0, 0, 1, 0};
    env.scatter_range = {1, 100, 0, 0};
    const auto center = [&](auto state) {
        return pixel(renderer.render(camera, samples, {}, {}, {}, {}, {}, {}, 0, {}, state), 64, 48);
    };
    const auto day = center(std::optional{env});
    env.fog_controls[1] = 1;
    const auto night = center(std::optional{env});
    require(day[0] >= 126 && day[0] <= 129 && day[1] == 0 && day[2] >= 126 && day[2] <= 129 &&
            night[0] == 0 && night[1] == day[0] && night[2] == day[2],
            "the entrance lost its authored ramp selector or sampled opaque depth");
    require(center(std::optional<native_scene::HouseEntranceEnvironment>{}) == blue,
            "the entrance drew without verified environment inputs");
    const auto two_houses = std::array{
        place(0, blue, -1.2f, 2.4f), place(0, blue, 1.2f, 2.4f),
        place(first, red, -1, 2.f), place(first + 1, red, 1, 2.f),
    };
    const auto both = renderer.render(camera, two_houses, {}, {}, {}, {}, {}, {}, 0, {}, env);
    require(pixel(both, 32, 48) == night && pixel(both, 96, 48) == night,
            "two houses sharing the authored entrance material suppressed the depth-fade pass");
}

void test_streamed_house_window() {
    const Mesh triangle{{{-.8f, -.8f, 0}, {.8f, -.8f, 0}, {0, .8f, 0}}, {0, 2, 1}};
    const Texture green{1, 1, {0, 255, 0, 255}};
    OffscreenRenderer renderer(128, 96, std::span(&triangle, 1), std::span(&green, 1), {.soft_depth = true});
    auto pane = triangle;
    pane.texture = 0;
    pane.texcoords.assign(3, {0.f, 0.f});
    native_scene::HouseWindowMaterial material{};
    material.emission_colors[1] = {1.f, 0.f, 0.f, 1.f};
    material.emission_colors[3] = {0.f, 1.f, 0.f, 1.f};
    material.controls[0] = 1.f;
    pane.house_window = material;
    pane.house_window_shape = 7;
    native_scene::Scene asset;
    asset.meshes = {pane};
    asset.textures = {green};
    const auto glass = renderer.register_asset(asset);
    constexpr std::array<float, 16> camera{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, -1, 0, 0, 1, 0};
    native_scene::HouseEntranceEnvironment env{};
    env.dark_fog_plane = {0, 0, -1, 0};
    env.sun_direction = {0, 0, 1, 0};
    env.scatter_range = {1, 100, 0, 0};
    const auto center = [&](float night, float background) {
        env.fog_controls[1] = night;
        const auto instances = std::array{place(glass, blue, 0, 2.f), place(0, blue, 0, background)};
        return pixel(renderer.render(camera, instances, {}, {}, {}, {}, {}, {}, 0, {}, env), 64, 48);
    };
    require(center(0, 2.4f) == red && center(1, 2.4f) == std::array<uint8_t, 4>{0, 255, 0, 255} &&
            center(1, 1.8f) == blue,
            "house window must use the green mix channel, live palette and opaque depth");
    env.has_window_emission = 1;
    require(center(0, 2.4f) == std::array<uint8_t, 4>{0, 0, 0, 255},
            "the evaluated house window emission can turn off the authored glow");

    env.window_emission = .25f;
    const std::array two{place(glass, blue, -1.f, 2.f), place(glass, blue, 1.f, 2.f)};
    const std::array motion{native_scene::SurfaceEmissionMotion{0, 7, {1, 1, 0, 0}, 0.f},
                            native_scene::SurfaceEmissionMotion{1, 7, {1, 1, 0, 0}, 6.f}};
    const auto split = renderer.render(camera, two, {}, {}, {}, {}, {}, {}, 0, motion, env);
    const auto fallback = renderer.render(camera, two, {}, {}, {}, {}, {}, {}, 0, std::span(motion).first(1), env);
    const auto dim = pixel(fallback, 96, 48);
    require(pixel(split, 32, 48) == std::array<uint8_t, 4>{0, 0, 0, 255} &&
            pixel(split, 96, 48) == red && pixel(fallback, 32, 48) == pixel(split, 32, 48) &&
            dim[0] > 100 && dim[0] < 160 && dim[1] == 0 && dim[2] == 0,
            "window motion must bind independently and leave legacy fallback on panes without a row");
}

void test_streamed_foliage() {
    constexpr std::array<float, 16> top_down{
        1, 0, 0, 0, 0, 0, 1, 0, 0, -1, 0, .8f, 0, 0, 0, 1,
    };
    const Mesh ground{{{-.9f, 0, -.9f}, {.9f, 0, -.9f}, {-.9f, 0, .9f}, {.9f, 0, .9f}},
                      {0, 1, 2, 1, 3, 2}};
    Mesh leaf{{{-.65f, .5f, -.25f}, {-.15f, .5f, -.25f}, {-.65f, .5f, .25f}, {-.15f, .5f, .25f}},
              {0, 1, 2, 1, 3, 2}, {{0, 0}, {1, 0}, {0, 1}, {1, 1}}};
    leaf.alpha_cutoff = .5f;
    leaf.foliage = native_scene::FoliageTextures{0, 1, 2};
    const std::vector<Texture> textures{
        {1, 1, {192, 192, 192, 255}},
        {1, 2, {85, 190, 51, 255, 208, 81, 31, 255}, true, true, true},
        {2, 1, {0, 0, 0, 255, 255, 255, 255, 255}},
    };
    const std::array meshes{ground, leaf};
    const Texture resident{1, 1, {0, 0, 255, 255}};
    OffscreenRenderer baked(128, 96, meshes, textures, {.shadows = true});
    OffscreenRenderer streamed(128, 96, std::span(&ground, 1), std::span(&resident, 1), {.shadows = true});
    native_scene::Scene asset;
    asset.meshes = {leaf};
    asset.textures = textures;
    require(streamed.register_asset(asset) == 1, "invalid streamed foliage mesh index");
    auto instances = std::array{place(0, {180, 180, 180, 255}, 0, 0), place(1, {255, 255, 255, 255}, 0, 0)};
    instances[1].foliage_v = .125f;
    const native_scene::OutdoorLighting light{
        {1, 1, 1, 1}, {1, 1, 1, 1}, {1, 1, 1, 1}, {.707107f, -.707107f, 0}, 3, 1,
    };
    const auto expected = baked.render(top_down, instances, {}, {}, {}, {}, {}, light);
    const auto uploaded = streamed.render(top_down, instances, {}, {}, {}, {}, {}, light);
    require(uploaded.rgba == expected.rgba && uploaded.report.shadow_draws == 2,
            "streamed foliage changed the gradient, opacity test or cast shadow");
    instances[1].foliage_v = .875f;
    const auto changed = streamed.render(top_down, instances, {}, {}, {}, {}, {}, light);
    require(changed.rgba != uploaded.rgba && changed.rgba == baked.render(top_down, instances, {}, {}, {}, {}, {}, light).rgba,
            "streamed foliage ignored the current atlas row");

    auto skinned_leaf = leaf;
    skinned_leaf.joint_count = 1;
    skinned_leaf.skin.assign(leaf.positions.size(), native_scene::SkinInfluence{{0, 0, 0, 0}, {255, 0, 0, 0}});
    const auto skinned_mesh = streamed.register_asset({.meshes = {skinned_leaf}, .textures = textures});
    auto posed_instances = instances;
    posed_instances[1].mesh = skinned_mesh;
    posed_instances[1].palette_offset = 0;
    const auto posed_leaf = place(1, {255, 255, 255, 255}, .5f, 0).model;
    const auto posed = streamed.render(top_down, posed_instances, {}, std::span(&posed_leaf, 1), {}, {}, {}, light);
    auto translated_instances = instances;
    translated_instances[1].model = posed_leaf;
    const auto translated = baked.render(top_down, translated_instances, {}, {}, {}, {}, {}, light);
    require(posed.rgba == translated.rgba && posed.report.shadow_draws == 2 && posed.rgba != changed.rgba,
            "streamed skinned foliage ignored its weighted pose or masked shadow");

    auto distant_leaf = leaf;
    distant_leaf.texcoords = {{0, 0}, {4096, 0}, {0, 4096}, {4096, 4096}};
    Texture mip_opacity{8, 8, std::vector<uint8_t>(8 * 8 * 4, 255)};
    for (const auto width : {4u, 2u, 1u})
        mip_opacity.lower_mips.emplace_back(width * width * 4, 0);
    mip_opacity.anisotropic_4x = true;
    asset.textures[2] = std::move(mip_opacity);
    asset.meshes = {distant_leaf};
    instances[1].mesh = streamed.register_asset(asset);
    const auto base_shadow = streamed.render(top_down, instances, {}, {}, {}, {}, {}, light);
    asset.meshes[0].foliage->authored_shadow_mips = true;
    instances[1].mesh = streamed.register_asset(asset);
    const auto mip_shadow = streamed.render(top_down, instances, {}, {}, {}, {}, {}, light);
    require(mip_shadow.report.shadow_draws == 2 && pixel(mip_shadow, 77, 48)[0] > pixel(base_shadow, 77, 48)[0] &&
            pixel(mip_shadow, 36, 48) == pixel(base_shadow, 36, 48),
            "authored foliage opacity mips did not change only the shadow cutout");

    leaf.front_faces_only = true;
    leaf.alpha_cutoff.reset();
    leaf.foliage->opacity.reset();
    OffscreenRenderer sided(128, 96, std::span(&ground, 1), std::span(&resident, 1));
    asset.meshes = {leaf};
    const auto first_face = sided.register_asset(asset);
    for (size_t i = 0; i < leaf.indices.size(); i += 3) std::swap(leaf.indices[i], leaf.indices[i + 1]);
    asset.meshes = {leaf};
    const auto second_face = sided.register_asset(asset);
    const auto bare = sided.render(top_down, std::span(instances).first(1), {}, {}, {}, {}, {}, light);
    instances[1].mesh = first_face;
    const auto first = sided.render(top_down, instances, {}, {}, {}, {}, {}, light);
    instances[1].mesh = second_face;
    const auto second = sided.render(top_down, instances, {}, {}, {}, {}, {}, light);
    require((first.rgba == bare.rgba) != (second.rgba == bare.rgba),
            "streamed opaque palette material ignored authored front-face visibility");
}

void test_viewer_status_cards() {
    constexpr std::uint32_t width = 640, height = 360;
    constexpr uint32_t atlas_slot = 129;
    std::vector<Texture> textures(atlas_slot, Texture{1, 1, {0, 0, 0, 255}});
    textures.push_back(native_scene::make_viewer_status_atlas(true));
    OffscreenRenderer renderer(width, height, {}, textures);
    const auto render_card = [&](native_scene::scene_status::Phase phase) {
        const auto sprite = native_scene::viewer_status_sprite(atlas_slot, phase);
        auto card = renderer.render({}, {}, {}, {}, {}, std::span(&sprite, 1));
        const bool title = phase == native_scene::scene_status::Phase::title;
        if (title) {
            const auto plain = renderer.render({}, {});
            require(pixel(card, 0, 0) == pixel(plain, 0, 0) && pixel(card, width / 2, 264) != pixel(plain, width / 2, 264),
                    "title prompt did not leave the backdrop visible");
        } else {
            require(pixel(card, 0, 0) == Rgba{24, 36, 32, 255}, "status card did not cover the render target");
        }
        require(card.report.sprite_draws == 1, "status card was not submitted");
        std::size_t bright = 0;
        for (std::size_t y = title ? 258 : height / 3; y < (title ? 330 : height * 2 / 3); ++y)
            for (std::size_t x = width / 4; x < width * 3 / 4; ++x)
                bright += pixel(card, x, y)[0] > 180;
        require(bright > 100, "status card is missing its centered text");
        return card.rgba;
    };
    std::vector<std::vector<uint8_t>> rendered;
    for (const auto phase : native_scene::status_cards) {
        auto pixels = render_card(phase);
        require(std::ranges::find(rendered, pixels) == rendered.end(), "status cards displayed the same text");
        rendered.push_back(std::move(pixels));
    }
}
#endif

}  // namespace

int main() {
    try {
        run();
        test_textures();
        test_streamed_texture_sharing();
        test_sliced_asset_texture();
        test_sliced_asset_geometry();
        test_shared_texture_staging();
        test_park_sky_atmosphere();
        test_park_sky_atmosphere(true);
        test_frustum_culling();
        test_texture_alpha_mask();
        test_drum_bending();
        test_resident_skinning();
        test_menu_model_preview();
        test_grass_material();
        test_water_material();
        test_inland_river_transmission();
        test_swimming_fish_water_mask(false);
        test_swimming_fish_water_mask(true);
        test_ocean_refraction_uses_opaque_scene_depth();
        test_river_mouth_translucency();
        test_shoreline_foam_animation();
        test_directional_shadows();
        test_park_wearable_shadow_opacity();
#ifdef _WIN32
        test_streamed_rigid_geometry();
        test_streamed_emissive_atlas();
        test_streamed_surface_emission();
        test_furnishing_water_refraction();
        test_normal_mapped_surface_emission();
        test_resident_face_material();
        test_material_shadow_receivers();
        test_streamed_shadow_caster_material();
        test_streamed_animated_cutout();
        test_streamed_soft_depth();
        test_indoor_surfaces();
        test_furnishing_gradient();
        test_furniture_view_glass();
        test_mapped_particle_material();
        test_streamed_house_entrance();
        test_streamed_house_window();
        test_streamed_foliage();
        test_viewer_status_cards();
#endif
        std::cout << "Native Vulkan backend rendered flat, textured, curved, and skinned frames with fenced reuse\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
