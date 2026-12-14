#include "viewer_playback.h"
#include "viewer_manifest_queue.h"
#include "texture_upload_rows.h"

#include <deque>
#include <iostream>
#include <limits>
#include <sstream>
#include <utility>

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

    TypedSceneFrame hud{.id = frame.id + 1, .width = frame.width, .height = frame.height, .camera = {}};
    hud.sprites = frame.sprites;
    hud.sprites.front().rgba[3] = .75f;
    hud.hud_only = true;
    std::stringstream overlay_wire;
    FrameStreamWriter overlay_writer(overlay_wire, {frame.width, frame.height, frame.id, 3}, digest);
    auto backdrop = frame;
    const PlantWindPlacement plant{{1, 0, 0, 23, 0, 1, 0, 1, 0, 0, 1, -14}, .4f};
    backdrop.plant_wind = PlantWindFrame{{.3f, 53.f, .7f, {.01f, -.02f}}, {plant}};
    overlay_writer.append(backdrop);
    overlay_writer.append(hud);
    auto resumed = frame;
    resumed.id += 2;
    resumed.camera[12] = 28;
    overlay_writer.append(resumed);
    overlay_writer.finish();
    ViewerPlayback overlay_playback(overlay_wire, digest, assets);
    require(overlay_playback.current().world_id == frame.id && overlay_playback.presented() == frame.id,
            "full frame did not establish backdrop state");
    const auto& retained = overlay_playback.current();
    require(retained.id == hud.id && retained.world_id == frame.id && retained.camera[12] == 42 &&
            retained.instances.size() == 3 && retained.park_probe_sky == frame.park_probe_sky &&
            retained.plant_wind && retained.plant_wind->environment.time == 53.f &&
            retained.sprites.front().rgba[3] == .75f,
            "HUD-only frame did not preserve the native world while replacing its sprites");
    require(overlay_playback.presented() == hud.id && overlay_playback.current().world_id == resumed.id &&
            overlay_playback.current().camera[12] == 28 && !overlay_playback.current().plant_wind,
            "world updates did not resume after the HUD frame");
    std::stringstream invalid_hud;
    FrameStreamWriter invalid_writer(invalid_hud, {frame.width, frame.height, hud.id, 1}, digest);
    require_invalid([&] {
        hud.camera[0] = 1.f;
        invalid_writer.append(hud);
    }, "HUD-only frame accepted a replacement camera");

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

void check_opaque_viewport_cover() {
    NativeSceneLiveSprite sprite{0, {0, 0, 1, 1}, {0, 0, 1, 1}, {1, 1, 1, 1}};
    require(covers_viewport_with_opaque_texture(sprite), "fullscreen opaque sprite did not cover the world");
    sprite.rgba[3] = 254.f / 255.f;
    require(!covers_viewport_with_opaque_texture(sprite), "fading sprite hid the world");
    sprite.rgba[3] = 1.f;
    sprite.rect[0] = .001f;
    require(!covers_viewport_with_opaque_texture(sprite), "partly covered viewport hid the world");
    sprite.rect[0] = 0;
    sprite.uv[0] = -.001f;
    require(!covers_viewport_with_opaque_texture(sprite), "sprite sampling outside the opaque swatch hid the world");
}

void check_first_view_geometry() {
    TypedSceneFrame frame{};
    frame.camera = {1,0,0,0, 0,1,0,0, 0,0,.5f,-1.5f, 0,0,1,-3};
    NativeSceneLiveInstance instance{};
    instance.model[11] = 1.f;
    require(!LiveUploadView(frame).contains(instance, std::nullopt), "undistorted point behind the camera was admitted");
    frame.deformation = NativeSceneLiveDrum{{}, {14400.f,0.f,1.f,288000.f}};
    require(LiveUploadView(frame).contains(instance, std::nullopt), "outdoor Drum bend was omitted from first-view admission");
    frame.deformation.reset();
    instance.model[11] = 5.f;
    require(LiveUploadView(frame).contains(instance, std::nullopt), "an indoor origin in front of the camera was skipped");
}

void check_streamed_rigid_bounds() {
    TypedSceneFrame frame{};
    frame.camera = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    NativeSceneLiveInstance instance{0, {1, 1, 1, 1}, {1, 0, 0, -3, 0, 1, 0, 0, 0, 0, 1, 0}};
    std::array<Mesh, 2> parts;
    parts[0].positions = {{2.5f, -.25f, .25f}, {3.5f, .25f, .75f}};
    parts[1].positions = {{-2.f, 0, .5f}, {10.f, 0, .5f}};
    parts[1].directional_shadow_only = true;
    const auto bounds = rigid_upload_bounds(parts);
    require(bounds && bounds->lo == parts[0].positions.front() && bounds->hi == parts[0].positions.back(),
            "shadow-only geometry inflated the upload bounds");
    require(!LiveUploadView(frame).contains(instance, std::nullopt) &&
            LiveUploadView(frame).contains(instance, bounds),
            "visible off-center geometry was missed once its original bounds were known");
    instance.model[3] = 0;
    require(LiveUploadView(frame).contains(instance, std::nullopt) &&
            !LiveUploadView(frame).contains(instance, bounds),
            "an onscreen origin hid the fact that the mesh was offscreen");

    frame.deformation = NativeSceneLiveDrum{{0, -6, 0, 0}, {}};
    require(LiveUploadView(frame).contains(instance, bounds),
            "Wave displacement was omitted from gameplay upload bounds");
    frame.deformation = NativeSceneLiveDrum{{}, {0, 0, 1, 10}};
    instance.model[3] = -20;
    require(!LiveUploadView(frame).contains(instance, bounds),
            "unbounded deformation bypassed the origin predictor");
    parts[0].joint_count = 1;
    require(!rigid_upload_bounds(parts), "posed geometry was classified from rest positions");
    parts[0].joint_count = 0;
    parts[0].soft_depth.emplace().wisp_flame.emplace();
    require(!rigid_upload_bounds(parts), "camera-facing geometry was classified from rest positions");
}

void check_first_view_room_transitions() {
    const auto view = [](char model) {
        LiveRoomIdentity room;
        room.model.front() = model;
        return LiveSceneView{true, room};
    };
    const auto lobby = view('L'), gallery = view('G');
    const auto home = view('H'), different_floor_size = view('R');
    const LiveSceneView outdoor{}, incomplete_room{.indoors = true};
    LiveFirstViewGate gate;
    require(gate.needs_readiness(lobby), "startup did not prepare the initial room");
    const auto initial = gate.evaluate(100, lobby, 2);
    require(initial.hold && initial.started_wait, "startup revealed the room before its first-view assets");
    require(gate.evaluate(101, lobby, 0).finished_wait, "startup did not release the loaded room");
    require(!gate.needs_readiness(incomplete_room) && !gate.evaluate(102, incomplete_room, 3).hold &&
            !gate.needs_readiness(lobby), "an unchanged room lost its identity on a missing root frame");

    // A short doorway can publish the next room before the viewer samples an intermediate loading status.
    require(gate.needs_readiness(gallery), "an indoor-to-indoor doorway did not prepare the new shell");
    const auto first = gate.evaluate(103, gallery, 2);
    const auto still_pending = gate.evaluate(104, gallery, 1);
    require(first.hold && first.started_wait && still_pending.hold && !still_pending.started_wait,
            "a busy doorway did not hold continuously until both assets became ready");
    const auto released = gate.evaluate(105, gallery, 0);
    require(!released.hold && released.finished_wait && !gate.needs_readiness(gallery),
            "the gallery did not reveal after its first-view assets loaded");
    require(!gate.evaluate(106, gallery, 1).hold, "a background gallery asset prolonged the first view");

    require(gate.needs_readiness(outdoor) && gate.evaluate(107, outdoor, 1).hold &&
            !gate.evaluate(108, outdoor, 0).hold, "leaving the gallery did not gate the exterior first view");
    require(!gate.evaluate(109, home, 0).hold && !gate.evaluate(110, home, 1).hold &&
            gate.needs_readiness(different_floor_size),
            "a floor model change must arm the gate while in-place asset changes stay live");
    require(gate.note_loading(112), "a new loading source did not retire the prior demand");
    require(gate.source_is_superseded(111) && !gate.source_is_superseded(112),
            "an older scene could start speculative doorway work");
    const auto stale = gate.evaluate(111, home, 0);
    require(gate.needs_readiness(home) && stale.hold && stale.superseded,
            "an older room packet cleared a newer loading transition");
    require(gate.evaluate(112, home, 1).hold && !gate.note_loading(112),
            "a repeated loading status retired current demand");
    require(gate.note_loading(114) && !gate.note_loading(113) && gate.evaluate(112, home, 0).superseded,
            "a newer loading transition did not retire an already held room");
    require(!gate.evaluate(115, home, 0).hold, "a repeated room key failed to reveal after loading");
    require(!gate.note_loading(114) && !gate.note_loading(115), "an old loading status was accepted after reveal");
    require(!gate.needs_readiness(home), "an already seen loading status re-armed the gate");

    LiveFirstViewGate island_gate;
    require(!island_gate.evaluate(120, outdoor, 0).hold &&
            !island_gate.evaluate(121, outdoor, 1).hold,
            "an ordinary live asset change re-armed the island loading gate");
    island_gate.require_preparation();
    const auto shoreline_wait = island_gate.evaluate(122, outdoor, 1);
    require(shoreline_wait.hold && shoreline_wait.started_wait &&
            !island_gate.source_is_superseded(122), "a new shoreline could not hold the same outdoor view");
    require(island_gate.evaluate(123, outdoor, 0).finished_wait &&
            !island_gate.needs_readiness(outdoor), "the prepared shore did not release the outdoor view");
}

void check_upload_lookahead() {
    LiveUploadLookahead lookahead;
    const LiveUploadLookahead::Camera identity{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    auto moving = identity;
    moving[3] = -.1f;
    require(!lookahead.observe(100, identity, true), "the first outdoor frame forecast a direction");
    const auto ahead = lookahead.observe(101, moving, true);
    require(ahead && std::abs((*ahead)[3] + 1.1f) < .0001f &&
            lookahead.observe(101, moving, true) == ahead, "a moving or retried view lost its forecast");
    TypedSceneFrame frame{};
    frame.camera = moving;
    NativeSceneLiveInstance leading{}, trailing{};
    leading.model[3] = 2.f;
    leading.model[11] = .5f;
    trailing.model[3] = -2.f;
    trailing.model[11] = .5f;
    const LiveUploadView current(frame);
    const LiveUploadView shifted(frame, *ahead);
    require(!current.contains(leading, std::nullopt) && shifted.contains(leading, std::nullopt) &&
            !shifted.contains(trailing, std::nullopt) && frame.camera == moving,
            "lookahead did not favor the direction of travel or changed the drawn camera");

    require(!lookahead.observe(102, moving, true), "a stationary camera retained its old forecast");
    require(!lookahead.observe(103, moving, false) && !lookahead.observe(104, identity, true),
            "lookahead leaked across an indoor or loading interval");
    auto cut = identity;
    cut[3] = -75;
    require(!lookahead.observe(105, cut, true), "a camera cut produced a speculative frustum");
    require(!lookahead.observe(110, moving, true), "lookahead crossed a gap in source frames");
    auto turning = moving;
    turning[2] = .15f;
    require(!lookahead.observe(111, turning, true), "camera rotation was treated as travel");

    LiveAssetViewDemand demand;
    demand.add(0, false);
    demand.add(1, true);
    demand.add(2, false);
    demand.prefer(2);
    require(demand.required_count() == 1 && demand.priority(1) > demand.priority(2) &&
            demand.priority(2) > demand.priority(0),
            "approaching furniture became a readiness requirement or lost its priority");
}

void check_manifest_approach_queue() {
    // Several placements become known before reveal, in archive listing order.
    const std::array<std::string_view, 8> archives{"A", "B", "C", "D", "E", "B", "F", "G"};
    const auto archive = [&](uint32_t id) { return archives.at(id); };
    LiveManifestQueue queue;
    const std::vector<uint32_t> requested{0, 1, 2, 3, 4, 5, 6, 7};
    queue.update(requested, {3});
    require(queue.has_work(false) && queue.take(archive, false) == std::vector<uint32_t>{3},
            "doorway geometry was batched behind far sections");
    require(!queue.has_work(false) && queue.take(archive, false).empty() && queue.has_work(true),
            "offscreen sections ran during transition or disappeared from the queue");
    queue.update({}, {4}, {6});
    queue.update({}, {});
    require(!queue.has_work(false) && !queue.approaching(6) && queue.has_work(true),
            "retiring a view did not clear its demand or preserve queued archives");
    require(queue.take(archive) == std::vector<uint32_t>({0, 1, 2, 5}),
            "transition prefetch failed to bound archive work or split a selected archive");
    // Foliage from the next part of a pan is already queued. Promote it without a duplicate request.
    queue.update({}, {7});
    require(queue.take(archive) == std::vector<uint32_t>{7}, "a queued model failed to follow the new view");
    std::deque<uint32_t> ready{1, 3, 2, 7, 5};
    queue.prioritize_ready(ready, [](auto id) { return id; });
    require(ready == std::deque<uint32_t>({7, 1, 3, 2, 5}), "offscreen uploads hid a ready visible section");
    queue.update({}, {4});
    require(queue.take(archive) == std::vector<uint32_t>{4}, "active exterior work did not replace old demand");
    require(queue.take(archive) == std::vector<uint32_t>{6} && queue.empty(),
            "view changes orphaned or duplicated background archive requests");

    queue.update(requested, {2}, {5, 7});
    require(queue.take(archive, false) == std::vector<uint32_t>{2} &&
            queue.take(archive, false).empty(), "approaching work was dispatched as a loading requirement");
    require(queue.take(archive) == std::vector<uint32_t>({1, 5, 7}),
            "the next outdoor view lost priority or split an original archive");
    queue.update({}, {}, {6});
    require(queue.take(archive) == std::vector<uint32_t>{6}, "reversing direction did not replace the forecast");
    queue.update({}, {}, {});
    require(!queue.approaching(6) && queue.take(archive) == std::vector<uint32_t>({0, 3, 4}),
            "ordinary background work did not resume once the forecast cleared");
}

void check_background_upload_budget() {
    LiveBackgroundUploads uploads;
    constexpr uint64_t ms = 1'000'000;
    const uint64_t first_frame = 100 * ms;
    require(!uploads.allowance(first_frame), "background upload ran before a scene was shown");
    uploads.presented(first_frame);
    const auto full = uploads.allowance(first_frame + 9 * ms);
    const auto tail = uploads.allowance(first_frame + 22 * ms);
    require(full > tail && tail && !uploads.allowance(first_frame + 25 * ms),
            "background allowance did not shrink as the frame ran out of time");
    uploads.uploaded(first_frame + 9 * ms, first_frame + 24 * ms);
    require(!uploads.allowance(first_frame + 12 * ms), "another background upload used the same frame");
    const auto next_frame = first_frame + 33 * ms;
    uploads.presented(next_frame);
    require(uploads.allowance(next_frame + 6 * ms) && !uploads.allowance(next_frame + 15 * ms),
            "a measured slow upload failed to reserve time on the next frame");
    uploads.pause();
    require(!uploads.allowance(next_frame + 6 * ms), "background allowance survived a new transition");
}

void check_background_lane_priority() {
    LiveBackgroundUploads uploads;
    constexpr uint64_t ms = 1'000'000;
    using Scope = LiveUploadScope;
    using Work = LiveBackgroundWork;
    using Pick = std::pair<size_t, Scope>;
    std::vector<Pick> accepted;
    uint64_t now = 100 * ms;
    const auto clock = [&] { return now; };
    const auto run_frame = [&](std::optional<size_t> visible) {
        uploads.presented(now);
        uploads.poll(3, now, clock, [&](size_t lane, Scope scope, size_t budget) {
            require(budget > 0, "speculation ran without an upload permit");
            if (scope == Scope::visible && visible != lane) return Work::idle;
            accepted.emplace_back(lane, scope);
            return Work::transfer;
        });
        now += 34 * ms;
    };
    run_frame(2);
    run_frame(1);
    run_frame(std::nullopt);
    run_frame(std::nullopt);
    const std::vector<Pick> expected{{2, Scope::visible}, {1, Scope::visible},
                                     {2, Scope::background}, {0, Scope::background}};
    require(accepted == expected, "visible assets lost to speculative uploads or background rotation stopped");
    uploads.presented(now);
    const uint64_t start = now;
    size_t attempted = 0;
    uploads.poll(3, start, clock, [&](size_t, Scope scope, size_t) {
        ++attempted;
        require(scope == Scope::visible, "speculation ran after visible checks used the budget");
        now += 25 * ms;
        return Work::idle;
    });
    require(attempted == 1, "queue polling failed to recheck time after a declined candidate");
}

void check_background_reflection_budget() {
    LiveBackgroundUploads uploads;
    using Work = LiveBackgroundWork;
    constexpr uint64_t ms = 1'000'000;
    uint64_t now = 100 * ms;
    const auto clock = [&] { return now; };
    uploads.presented(now);
    now += 4 * ms;
    uploads.poll(1, now, clock, [&](size_t, LiveUploadScope scope, size_t) {
        if (scope == LiveUploadScope::visible) return Work::idle;
        require(uploads.can_update_reflection(now), "a warm reflection was rejected while the frame had slack");
        now += 15 * ms;
        return Work::reflection;
    });
    require(!uploads.allowance(now) && !uploads.can_update_reflection(now),
            "another background job could run after submitting a probe step");
    uploads.presented(134 * ms);
    now = 146 * ms;
    require(uploads.allowance(now) && !uploads.can_update_reflection(now),
            "a slow probe reduced the upload allowance or failed to reserve its own time");
    uploads.pause();
    require(!uploads.can_update_reflection(now), "a probe continued after a scene transition");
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
    require(fallback_failed.required_count() == 1 && fallback_failed.required(408),
            "a failed neutral must leave the exact variant required");
    LiveAssetViewDemand failed;
    failed.require_variant(408, false, 309, LiveAssetReadiness::unavailable);
    require(!failed.required_count() && !failed.priority(408), "terminal head failures must release startup");
}

void check_texture_upload_rows() {
    Texture rgba{3, 5, std::vector<uint8_t>(60)};
    rgba.lower_mips.emplace_back(8);
    require(!plan_texture_upload_rows(rgba, 0, 0, 11), "RGBA upload accepted less than a texel row");
    const auto first = plan_texture_upload_rows(rgba, 0, 0, 29);
    require(first && first->source_offset == 0 && first->byte_count == 24 &&
            first->texel_y == 0 && first->texel_width == 3 && first->texel_height == 2 &&
            first->next_row == 2 && !first->mip_complete, "RGBA rows did not follow the byte budget");
    const auto tail = plan_texture_upload_rows(rgba, 0, 2, 128);
    require(tail && tail->source_offset == 24 && tail->byte_count == 36 &&
            tail->texel_y == 2 && tail->texel_width == 3 && tail->texel_height == 3 &&
            tail->next_row == 5 && tail->mip_complete, "RGBA tail did not stop at the mip edge");
    const auto rgba_mip = plan_texture_upload_rows(rgba, 1, 1, 4);
    require(rgba_mip && rgba_mip->source_offset == 4 && rgba_mip->byte_count == 4 &&
            rgba_mip->texel_y == 1 && rgba_mip->texel_width == 1 && rgba_mip->texel_height == 1 &&
            rgba_mip->next_row == 2 && rgba_mip->mip_complete, "RGBA mip did not use its own narrower row stride");

    constexpr std::pair<bool Texture::*, size_t> compressed[]{
        {&Texture::bc1, 8}, {&Texture::bc7, 16}, {&Texture::bc5_signed, 16}, {&Texture::bc4, 8},
    };
    for (const auto& [encoding, block_bytes] : compressed) {
        const auto row_bytes = 2 * block_bytes;
        Texture texture{7, 10, std::vector<uint8_t>(3 * row_bytes)};
        texture.*encoding = true;
        texture.lower_mips = {std::vector<uint8_t>(2 * block_bytes), std::vector<uint8_t>(block_bytes),
                              std::vector<uint8_t>(block_bytes)};
        require(!plan_texture_upload_rows(texture, 0, 0, row_bytes - 1),
                "compressed upload accepted less than a block row");
        const auto middle = plan_texture_upload_rows(texture, 0, 0, 2 * row_bytes - 1);
        require(middle && middle->source_offset == 0 && middle->byte_count == row_bytes &&
                middle->texel_y == 0 && middle->texel_width == 7 && middle->texel_height == 4 &&
                middle->next_row == 1 && !middle->mip_complete, "compressed upload split an interior block row");
        const auto edge = plan_texture_upload_rows(texture, 0, 1, 4 * row_bytes);
        require(edge && edge->source_offset == row_bytes && edge->byte_count == 2 * row_bytes &&
                edge->texel_y == 4 && edge->texel_width == 7 && edge->texel_height == 6 &&
                edge->next_row == 3 && edge->mip_complete, "compressed edge did not consume its full final block");
        const auto mip_edge = plan_texture_upload_rows(texture, 1, 1, block_bytes);
        require(mip_edge && mip_edge->source_offset == block_bytes && mip_edge->byte_count == block_bytes &&
                mip_edge->texel_y == 4 && mip_edge->texel_width == 3 && mip_edge->texel_height == 1 &&
                mip_edge->next_row == 2 && mip_edge->mip_complete, "compressed mip lost its separate last block row");
        for (uint32_t mip = 2; mip <= 3; ++mip) {
            const auto tiny = plan_texture_upload_rows(texture, mip, 0, block_bytes);
            require(tiny && tiny->source_offset == 0 && tiny->byte_count == block_bytes &&
                    tiny->texel_y == 0 && tiny->texel_width == 1 && tiny->texel_height == (mip == 2 ? 2u : 1u) &&
                    tiny->next_row == 1 && tiny->mip_complete,
                    "sub-block mip did not consume one full block from its own payload");
        }
        require(!plan_texture_upload_rows(texture, 4, 0, row_bytes) &&
                !plan_texture_upload_rows(texture, 0, 3, row_bytes), "compressed upload accepted an exhausted cursor");
    }
    rgba.lower_mips.front().pop_back();
    require(!plan_texture_upload_rows(rgba, 1, 0, 4) && !plan_texture_upload_rows(rgba, 32, 0, 4),
            "upload accepted a truncated mip payload or out-of-range shift");
}

void check_texture_upload_batch() {
    Texture rgba{7, 9, std::vector<uint8_t>(252)};
    rgba.lower_mips = {std::vector<uint8_t>(48), std::vector<uint8_t>(8), std::vector<uint8_t>(4)};
    require(!plan_texture_upload_batch(rgba, 0, 0, 0) && !plan_texture_upload_batch(rgba, 0, 0, 27) &&
            !plan_texture_upload_batch(rgba, 0, 9, 512) && !plan_texture_upload_batch(rgba, 4, 0, 512),
            "batch accepted an empty budget, partial row, or exhausted cursor");
    const auto partial = plan_texture_upload_batch(rgba, 0, 2, 59);
    require(partial && partial->copy_count == 1 && partial->byte_count == 56 &&
            partial->next_mip == 0 && partial->next_row == 4 && !partial->complete &&
            partial->copies[0].rows.source_offset == 56 && partial->copies[0].rows.texel_y == 2,
            "partial base batch did not retain its level and advance by whole rows");
    const auto boundary = plan_texture_upload_batch(rgba, 0, 8, 39);
    require(boundary && boundary->copy_count == 1 && boundary->byte_count == 28 &&
            boundary->next_mip == 1 && boundary->next_row == 0 && !boundary->complete,
            "finishing the base mip advanced past an unaffordable row");
    const auto crossing = plan_texture_upload_batch(rgba, 0, 7, 81);
    require(crossing && crossing->copy_count == 2 && crossing->byte_count == 80 &&
            crossing->next_mip == 1 && crossing->next_row == 2 && !crossing->complete,
            "batch did not cross from the base into a partial next mip");
    const auto& base = crossing->copies[0];
    const auto& lower = crossing->copies[1];
    require(base.mip == 0 && base.buffer_offset == 0 && base.rows.source_offset == 196 &&
            base.rows.texel_y == 7 && base.rows.texel_width == 7 && base.rows.texel_height == 2 &&
            lower.mip == 1 && lower.buffer_offset == 56 && lower.rows.source_offset == 0 &&
            lower.rows.texel_y == 0 && lower.rows.texel_width == 3 && lower.rows.texel_height == 2,
            "RGBA mip crossings mixed up buffer and level offsets");
    const auto tails = plan_texture_upload_batch(rgba, crossing->next_mip, crossing->next_row, 36);
    require(tails && tails->copy_count == 3 && tails->byte_count == 36 &&
            tails->next_mip == 4 && tails->next_row == 0 && tails->complete &&
            tails->copies[0].rows.source_offset == 24 && tails->copies[1].buffer_offset == 24 &&
            tails->copies[2].buffer_offset == 32, "RGBA tail batch did not complete its remaining mips");

    constexpr std::pair<bool Texture::*, size_t> compressed[]{
        {&Texture::bc1, 8}, {&Texture::bc7, 16}, {&Texture::bc5_signed, 16}, {&Texture::bc4, 8},
    };
    for (const auto& [encoding, block] : compressed) {
        Texture texture{7, 10, std::vector<uint8_t>(6 * block)};
        texture.*encoding = true;
        texture.lower_mips = {std::vector<uint8_t>(2 * block), std::vector<uint8_t>(block),
                              std::vector<uint8_t>(block)};
        require(!plan_texture_upload_batch(texture, 0, 0, 2 * block - 1) &&
                !plan_texture_upload_batch(texture, 2, 0, block - 1),
                "compressed batch accepted less than one encoded block row");
        const auto edge = plan_texture_upload_batch(texture, 0, 2, 3 * block);
        require(edge && edge->copy_count == 2 && edge->byte_count == 3 * block &&
                edge->next_mip == 1 && edge->next_row == 1 && !edge->complete,
                "compressed batch did not cross the odd base-mip edge");
        const auto& edge_base = edge->copies[0];
        const auto& edge_lower = edge->copies[1];
        require(edge_base.mip == 0 && edge_base.rows.source_offset == 4 * block &&
                edge_base.rows.texel_y == 8 && edge_base.rows.texel_width == 7 && edge_base.rows.texel_height == 2 &&
                edge_lower.mip == 1 && edge_lower.buffer_offset == 2 * block &&
                edge_lower.rows.texel_width == 3 && edge_lower.rows.texel_height == 4,
                "compressed mip crossing did not preserve the edge texels and block alignment");
        const auto tiny = plan_texture_upload_batch(texture, edge->next_mip, edge->next_row, 3 * block);
        require(tiny && tiny->copy_count == 3 && tiny->byte_count == 3 * block &&
                tiny->next_mip == 4 && tiny->next_row == 0 && tiny->complete,
                "compressed mip tail did not complete in one batch");
        for (uint32_t copy = 0; copy < tiny->copy_count; ++copy) {
            const auto& region = tiny->copies[copy];
            require(region.mip == copy + 1 && region.buffer_offset == copy * block &&
                    region.rows.byte_count == block && region.rows.source_offset == (copy ? 0 : block) &&
                    region.rows.mip_complete, "compressed mip offsets were not aligned to separate encoded blocks");
        }
    }

    auto malformed = rgba;
    malformed.lower_mips.back().pop_back();
    require(!plan_texture_upload_batch(malformed, 0, 0, 28),
            "batch advanced a valid base row despite a malformed later mip");
    malformed = rgba;
    malformed.rgba.push_back(0);
    require(!plan_texture_upload_batch(malformed, 1, 0, 12), "batch skipped an invalid base payload");
    malformed = rgba;
    malformed.lower_mips.emplace_back(4);
    require(!plan_texture_upload_batch(malformed, 0, 0, 512), "batch accepted mip levels below the one-texel tail");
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
        check_opaque_viewport_cover();
        check_surface_emission_remapping();
        check_live_asset_view_demand();
        check_first_view_geometry();
        check_streamed_rigid_bounds();
        check_first_view_room_transitions();
        check_upload_lookahead();
        check_manifest_approach_queue();
        check_background_upload_budget();
        check_background_lane_priority();
        check_background_reflection_budget();
        check_texture_upload_rows();
        check_texture_upload_batch();
        check_actor_expression_demand();
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
