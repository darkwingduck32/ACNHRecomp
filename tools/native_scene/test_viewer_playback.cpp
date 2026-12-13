#include "viewer_playback.h"

#include <deque>
#include <iostream>
#include <limits>
#include <sstream>

namespace {
using namespace native_scene;

constexpr std::string_view digest = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";

void require(bool condition, const char* reason) {
    if (!condition) throw std::runtime_error(reason);
}

template<class Check> void require_invalid(Check&& check, const char* reason) {
    try {
        check();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(reason);
}

Scene catalog() {
    Scene assets{};
    assets.width = 1280;
    assets.height = 720;
    assets.meshes.resize(3);
    assets.meshes[0].grass.emplace();
    assets.meshes[1].joint_count = 1;
    assets.meshes[2].foliage.emplace();
    assets.textures.resize(1);
    return assets;
}

TypedSceneFrame rich_frame() {
    TypedSceneFrame frame{};
    frame.id = 1380;
    frame.width = 1280;
    frame.height = 720;
    frame.camera[12] = 42;
    const NativeSceneLiveInstance instance{0, {1, .5f, .25f, 1}, {1, 0, 0, 2, 0, 1, 0, 3, 0, 0, 1, 4}};
    frame.instances.assign(3, instance);
    frame.instances[1].mesh = 1;
    frame.instances[2].mesh = 2;
    frame.deformation = NativeSceneLiveDrum{{}, {1, 0, .5f, 200}};
    frame.palette_offsets = {UINT32_MAX, 0, UINT32_MAX};
    frame.bone_palette = {{{1, 0, 0, 7, 0, 1, 0, 8, 0, 0, 1, 9}}};
    frame.grass = NativeSceneLiveGrass{{1, 0, 0, 0}, {0, 0, 1, 0}, {2, 2, 0, 0}, {1, 1, .5f, .5f}, .75f};
    frame.sprites = {{{0}, {0, 0, 1, 1}, {0, 0, 1, 1}, {1, 1, 1, .5f}}};
    frame.foliage_v = {-2, -2, 1.2f};
    auto& sky = frame.park_sky.emplace();
    sky.scatter = {{10, .0298527f, .102947f, 0}, {0, -1, 0, 0}};
    sky.light_direction = {0, -1, 0, 0};
    sky.exposure = {0, 1, .5f, 0};
    frame.park_probe_sky = ParkProbeSkyState{{0, 20, 0}, {721.8368f, -31.431412f, -123.826904f}, 1.f, 2.5f};
    return frame;
}

std::stringstream frame_stream_data(const TypedSceneFrame& first) {
    std::stringstream wire;
    FrameStreamWriter writer(wire, {first.width, first.height, first.id, 2}, digest);
    writer.append(first);
    TypedSceneFrame clear{};
    clear.id = first.id + 1;
    clear.width = first.width;
    clear.height = first.height;
    clear.camera[5] = 11;
    writer.append(clear);
    writer.finish();
    return wire;
}

void check_playback() {
    const auto frame = rich_frame();
    auto wire = frame_stream_data(frame);
    const auto assets = catalog();
    ViewerPlayback playback(wire, digest, assets);
    require(playback.count() == 2, "unexpected stream count");
    const auto& first = playback.current();
    require(first.camera[12] == 42 && first.instances.size() == 3 && first.instances[0].model[3] == 2 &&
            first.instances[1].palette_offset == 0 && first.instances[2].foliage_v == 1.2f &&
            first.deformation && first.deformation->drum[3] == 200 && first.bone_palette[0][3] == 7 &&
            first.grass && first.grass->season == .75f && first.sprites[0].rgba[3] == .5f,
            "renderer input omitted some of the typed frame");
    require(first.park_probe_sky == frame.park_probe_sky, "viewer input omitted outdoor probe sky controls");
    const auto position = wire.tellg();
    require(playback.current().camera[12] == 42 && playback.current().park_probe_sky == frame.park_probe_sky &&
            wire.tellg() == position,
            "retry advanced before a successful present");
    require(playback.presented() == 1380, "first present published an incorrect ID");
    const auto& clear = playback.current();
    require(clear.camera[5] == 11 && clear.instances.empty() && !clear.deformation &&
            clear.bone_palette.empty() && !clear.grass && clear.sprites.empty() && !clear.park_probe_sky,
            "empty successor retained input from the previous frame");
    require(playback.presented() == 1381, "second present published an incorrect ID");

    auto wrong_extent = assets;
    ++wrong_extent.width;
    auto mismatch = frame_stream_data(rich_frame());
    require_invalid([&] { ViewerPlayback other(mismatch, digest, wrong_extent); }, "catalog extent mismatch passed");
    const auto check_bad_frame = [&](const TypedSceneFrame& bad, const char* reason) {
        auto stream = frame_stream_data(bad);
        ViewerPlayback read(stream, digest, assets);
        require_invalid([&] { read.current(); }, reason);
    };
    auto bad = rich_frame();
    bad.camera[0] = std::numeric_limits<float>::infinity();
    check_bad_frame(bad, "nonfinite camera passed");
    bad = rich_frame();
    bad.palette_offsets[1] = 1;
    check_bad_frame(bad, "out of range skin palette offset passed");
    bad = rich_frame();
    bad.grass.reset();
    check_bad_frame(bad, "missing grass inputs passed");
    bad = rich_frame();
    bad.foliage_v.clear();
    check_bad_frame(bad, "missing foliage ordinate passed");
    bad = rich_frame();
    bad.sprites[0].texture = 1;
    check_bad_frame(bad, "missing sprite texture passed");
}

void check_surface_emission_remapping() {
    const SurfaceEmissionMotion bulb{3, 3, {1, 1, .625f, 0}, 13.9f};
    const SurfaceEmissionMotion lamp{4, 0, {1, 1, 0, 0}, 0};
    std::vector records{bulb, lamp};
    replace_instance_motion(records, 0, 4);
    require(records[0].instance == 6 && records[1].instance == 7,
            "shoreline insertion changed which instances own the lights");
    replace_instance_motion(records, 7, 0);
    require(records.size() == 1 && records[0].instance == 6, "removed instance kept its emission parameters");
    InstanceMotionCursor<SurfaceEmissionMotion> cursor(records);
    require(cursor.take(5).empty(), "animation attached to an unrelated object");
    const auto input = cursor.take(6);
    std::vector<SurfaceEmissionMotion> expanded;
    const MeshUse cabinet{}, glow{0, false, false, 3};
    place_surface_emission_motion(expanded, input, cabinet, 10);
    place_surface_emission_motion(expanded, input, glow, 11);
    require(expanded == std::vector<SurfaceEmissionMotion>{{11, 3, bulb.uv_transform, bulb.intensity}},
            "one scene update changed the whole stall instead of its light mesh");

    std::vector<ParticleMaterialMotion> particles{{2, {}}, {4, {.texture_mix = {.25f, 0, 1, 0}}}};
    replace_instance_motion(particles, 1, 4);
    require(particles[0].instance == 5 && particles[1].instance == 7,
            "shoreline expansion moved a particle material to the wrong instance");
    InstanceMotionCursor<ParticleMaterialMotion> particle_cursor(particles);
    auto compacted = particle_cursor.compact(particles, 7, 3);
    particles.resize(compacted);
    require(particles == std::vector<ParticleMaterialMotion>{{3, {.texture_mix = {.25f, 0, 1, 0}}}},
            "terrain compaction lost the surviving particle material");
}

void check_first_view_geometry() {
    TypedSceneFrame frame{};
    frame.camera = {1,0,0,0, 0,1,0,0, 0,0,.5f,-1.5f, 0,0,1,-3};
    NativeSceneLiveInstance instance{};
    instance.model[11] = 1.f;
    require(!near_view(frame, instance), "undistorted point behind the camera was admitted");
    frame.deformation = NativeSceneLiveDrum{{}, {14400.f,0.f,1.f,288000.f}};
    require(near_view(frame, instance), "outdoor Drum bend was omitted from first-view admission");
    frame.deformation.reset();
    instance.model[11] = 5.f;
    require(near_view(frame, instance), "an indoor origin in front of the camera was skipped");
}

void check_actor_expression_demand() {
    struct Request { uint32_t index; };
    std::deque<Request> scene{{270}};
    std::deque<Request> other{{308}, {309}, {375}, {408}};
    LiveAssetViewDemand cold;
    cold.require_variant(408, true, 309, LiveAssetReadiness::pending);
    cold.add(308, true);
    cold.add(375, false);
    require(cold.required_count() == 2, "a cold actor must wait for the body and one compatible head");
    const auto body = cold.take(scene, other);
    require(body && body->index == 308, "cold actor lost its body priority");
    const auto head = cold.take(scene, other);
    require(head && head->index == 309, "neutral head must precede unrelated and exact-expression uploads");
    LiveAssetViewDemand blinking;
    blinking.require_variant(408, true, 309, LiveAssetReadiness::ready);
    const auto exact = blinking.take(scene, other);
    require(!blinking.required_count() && exact && exact->index == 408,
            "a ready neutral head must remain drawable while the blink loads");
    LiveAssetViewDemand fallback_failed;
    fallback_failed.require_variant(408, true, 309, LiveAssetReadiness::unavailable);
    require(fallback_failed.required_count() == 1 && fallback_failed.priority(408) == 2,
            "a failed neutral must leave the exact variant required");
    LiveAssetViewDemand failed;
    failed.require_variant(408, false, 309, LiveAssetReadiness::unavailable);
    require(!failed.required_count() && !failed.priority(408), "terminal head failures must release startup");
}

void check_live_asset_view_demand() {
    struct Request { uint32_t index; bool warm{}; };
    std::deque<Request> scene{{270}, {269}, {348}};
    std::deque<Request> other{{15}, {298}, {321}, {335}};
    LiveAssetViewDemand initial;
    initial.add(348, true);
    initial.add(298, false);
    initial.add(321, false);
    require(initial.required_count() == 1 && initial.priority(270) == 0 && initial.priority(298) == 1,
            "referenced exterior assets must not extend the startup wait");
    const auto resident = initial.take(scene, other);
    require(resident && resident->index == 348, "startup residency lost priority over preloads");
    const auto paving = initial.take(scene, other);
    require(paving && paving->index == 298, "active exterior was starved by the preloaded scene queue");

    LiveAssetViewDemand next;
    next.add(335, false);
    const auto flag = next.take(scene, other);
    require(flag && flag->index == 335 && !next.take(scene, other), "pending priority did not follow the latest live frame");
    require(scene.size() == 2 && scene.front().index == 270 && other.size() == 2 && other.front().index == 15,
            "visible asset promotion changed the preload order");

    std::deque<Request> completed{{298, true}, {270}, {298}, {348}};
    auto upload = initial.next_ready(completed);
    require(upload->index == 348, "asset upload dropped the first-view priority");
    completed.erase(upload);
    upload = initial.next_ready(completed);
    require(upload->index == 298 && !upload->warm, "a speculative result delayed a ready exterior asset");
    require(next.next_ready(completed)->index == 270, "unreferenced ready assets lost their usual upload order");
}
}

int main() {
    try {
        check_playback();
        check_surface_emission_remapping();
        check_live_asset_view_demand();
        check_first_view_geometry();
        check_actor_expression_demand();
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
