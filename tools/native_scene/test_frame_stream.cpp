#include "frame_stream.h"
#include "model_capture/home_room_probe_source.h"
#include "sky_capture/native_sky_source.h"
#include "sky_capture/room_probe_scene_cycle.h"

#include <cstddef>
#include <cstring>
#include <iostream>
#include <limits>
#include <sstream>
#include <stdexcept>

namespace {
using namespace native_scene;
constexpr std::string_view digest = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";

void check_sky_source() {
    constexpr uint64_t scene = 0x1000;
    std::array<float, 15> fields{10, .0105603021f, 0, 0, -.492986143f};
    fields[12] = -.0240002219f;
    fields[13] = -.26224798f;
    fields[14] = .96470201f;
    const auto read = [&](void* out, uint64_t address, size_t size) {
        if (address != scene + 0x2e8 || size != sizeof(fields)) return false;
        std::memcpy(out, fields.data(), size);
        return true;
    };
    const auto captured = native_sky_source::read(scene, read);
    if (!captured || captured->scatter.atmosphere != std::array{fields[0], fields[1], fields[2], fields[3]} ||
        captured->scatter.sun_direction != std::array{fields[12], fields[13], fields[14], 0.f} ||
        captured->lookup_tilt != fields[4] || native_sky_source::read(scene + 1, read))
        throw std::runtime_error("live outdoor state did not decode to the stock sky inputs");
    fields[14] = 0;
    if (native_sky_source::read(scene, read))
        throw std::runtime_error("an incomplete outdoor sun direction was accepted");
}

template<class Test> void require_rejection(Test&& test) {
    try {
        test();
    } catch (const std::exception&) {
        return;
    }
    throw std::runtime_error("invalid typed frame stream was accepted");
}

void check_menu_model_preview_stream() {
    std::stringstream stream(std::ios::binary | std::ios::in | std::ios::out);
    FrameStreamWriter writer(stream, {1280, 720, 1, 2}, digest);
    TypedSceneFrame frame{.id = 1, .width = 1280, .height = 720};
    frame.hud_only = true;
    frame.sprites.push_back({1, {0, 0, 1, 1}, {0, 0, 1, 1}, {1, 1, 1, 1}});
    auto& preview = frame.menu_preview.emplace();
    preview.camera[0] = 2.f;
    preview.instances.push_back({7, {1, 1, 1, 1}, {}});
    preview.palette_offsets.push_back(0);
    preview.bone_palette.push_back({{1, 0, 0, 1.5f, 0, 1, 0, 0, 0, 0, 1, 0}});
    writer.append(frame);
    frame.id = 2;
    frame.menu_preview->palette_offsets[0] = 1;
    require_rejection([&] { writer.append(frame); });
    frame.menu_preview.reset();
    writer.append(frame);
    writer.finish();

    FrameStreamReader reader(stream, digest);
    TypedSceneFrame output{};
    if (!reader.next(output) || !output.hud_only || !output.instances.empty() ||
        !output.menu_preview || output.menu_preview->camera[0] != 2.f ||
        output.menu_preview->instances.front().mesh != 7 ||
        output.menu_preview->bone_palette.front().model[3] != 1.5f ||
        !reader.next(output) || output.menu_preview || !output.hud_only)
        throw std::runtime_error("menu model preview did not round-trip independently from its world frame");
}

void check_particle_material_stream() {
    std::stringstream stream(std::ios::binary | std::ios::in | std::ios::out);
    FrameStreamWriter writer(stream, {1280, 720, 1, 2}, digest);
    TypedSceneFrame frame{.id = 1, .width = 1280, .height = 720};
    frame.instances.resize(2);
    const ParticleMaterialMotion motion{1, {
        .primary_uv = {2.f, -1.f, .125f, .5f},
        .opacity = {.75f, .25f, .5f, 1.f},
        .texture_mix = {.2f, .7f, .1f, .23f},
    }};
    frame.particle_material_motion = {motion, motion};
    require_rejection([&] { writer.append(frame); });
    frame.particle_material_motion = {motion};
    frame.particle_material_motion.front().instance = 2;
    require_rejection([&] { writer.append(frame); });
    frame.particle_material_motion.front() = motion;
    frame.particle_material_motion.front().shading.secondary_uv[0] = std::numeric_limits<float>::infinity();
    require_rejection([&] { writer.append(frame); });
    frame.particle_material_motion.front() = motion;
    writer.append(frame);
    ++frame.id;
    frame.particle_material_motion.clear();
    writer.append(frame);
    writer.finish();
    FrameStreamReader reader(stream, digest);
    TypedSceneFrame decoded{};
    if (!reader.next(decoded) || decoded.particle_material_motion != std::vector{motion} ||
        !reader.next(decoded) || !decoded.particle_material_motion.empty() || reader.next(decoded))
        throw std::runtime_error("particle material wire records did not round-trip and clear");
}

void check_plant_wind_stream() {
    std::stringstream stream(std::ios::binary | std::ios::in | std::ios::out);
    FrameStreamWriter writer(stream, {1280, 720, 1, 2}, digest);
    TypedSceneFrame frame{.id = 1, .width = 1280, .height = 720};
    const PlantWindPlacement plant{{1, 0, 0, 23, 0, 1, 0, 1, 0, 0, 1, -14}, .4f};
    frame.plant_wind = PlantWindFrame{{.3f, 53.f, .7f, {.01f, -.02f}}, {plant}};
    require_rejection([&] { writer.append(frame); });
    frame.instances.resize(1);
    frame.plant_wind->placements.push_back(plant);
    require_rejection([&] { writer.append(frame); });
    frame.plant_wind->placements.pop_back();
    writer.append(frame);
    ++frame.id;
    frame.plant_wind.reset();
    writer.append(frame);
    writer.finish();

    FrameStreamReader reader(stream, digest);
    TypedSceneFrame decoded{};
    if (!reader.next(decoded) || !decoded.plant_wind || decoded.instances.size() != 1 ||
        decoded.plant_wind->environment.time != 53.f || decoded.plant_wind->weight_for(plant.affine) != plant.weight ||
        !reader.next(decoded) || decoded.plant_wind || reader.next(decoded))
        throw std::runtime_error("field plant wind did not round-trip and clear between frames");
}

void check_field_grass_stream() {
    std::stringstream stream(std::ios::binary | std::ios::in | std::ios::out);
    FrameStreamWriter writer(stream, {1280, 720, 1, 2}, digest);
    TypedSceneFrame frame{.id = 1, .width = 1280, .height = 720};
    const FieldGrassWind wind{{{.8f, 1.5f, .21f, 0.f}, {.4f, .7f, .3f, 0.f}, {53.f, .7f, .1f, 0.f}},
                              {425.f, 500.f}};
    frame.field_grass_wind = wind;
    require_rejection([&] { writer.append(frame); });
    frame.instances.resize(1);
    frame.field_grass_wind->height_limits[0] = std::numeric_limits<float>::infinity();
    require_rejection([&] { writer.append(frame); });
    frame.field_grass_wind = wind;
    writer.append(frame);
    ++frame.id;
    frame.field_grass_wind.reset();
    writer.append(frame);
    writer.finish();

    FrameStreamReader reader(stream, digest);
    TypedSceneFrame decoded{};
    if (!reader.next(decoded) || !decoded.field_grass_wind || decoded.instances.size() != 1 ||
        decoded.field_grass_wind->wind != wind.wind || decoded.field_grass_wind->height_limits != wind.height_limits ||
        !reader.next(decoded) || decoded.field_grass_wind || reader.next(decoded))
        throw std::runtime_error("field grass wind did not round-trip and clear between frames");
}

void check_greenhouse_probe_cycle(RoomProbeScene scene, std::array<float, 4> receiver) {
    for (auto& face : scene.faces) {
        face.environment.lighting.probe_controls[2] = 1.f;
        face.environment.horizon_probe_only = 1.f;
    }
    RoomProbeSceneCycle cycle;
    for (uint32_t face = 0; face <= room_probe_face_count; ++face) {
        const auto work = cycle.next(&scene, true, scene.revision + face);
        if (!work || work->face != face || work->prior_slot)
            throw std::runtime_error("a new greenhouse atlas did not start with a clean cube");
        cycle.recorded(*work);
    }
    const auto active = cycle.active_greenhouse_atlas(scene, receiver);
    if (!active) throw std::runtime_error("a completed greenhouse atlas was unavailable");
    ++scene.revision;
    const auto refresh = cycle.next(&scene, true, scene.revision + room_probe_face_count);
    if (!refresh || refresh->prior_slot != active || cycle.active_greenhouse_atlas(scene, receiver) != active)
        throw std::runtime_error("a same-eye refresh lost its completed atlas");
    cycle.recorded(*refresh);

    ++scene.revision;
    scene.eye[1] = ++receiver[1];
    if (cycle.next(&scene, false, scene.revision + room_probe_face_count) || cycle.building() ||
        cycle.active_slot(scene.room_identity))
        throw std::runtime_error("a moved greenhouse probe eye retained its old cube");
    const auto moved = cycle.next(&scene, true, scene.revision + room_probe_face_count);
    if (!moved || moved->revision != scene.revision || moved->face != 0 || moved->prior_slot)
        throw std::runtime_error("a moved greenhouse probe eye started with stale cube feedback");
}

void check_indoor_lighting_stream() {
    std::stringstream stream(std::ios::binary | std::ios::in | std::ios::out);
    FrameStreamWriter writer(stream, {1280, 720, 1, 3}, digest);
    const IndoorLighting indoor{{{.95f, .85f, .75f, 1}, {.65f, .55f, .45f, 1}, {.35f, .25f, .15f, 1},
                                 {0, -1, 0}, 21.8007f, 2.f}};
    auto outdoor = indoor.lights;
    outdoor.direct_intensity = 4.f;
    TypedSceneFrame frame{.id = 1, .width = 1280, .height = 720};
    frame.indoor_lighting = indoor;
    frame.indoor_lighting->lights.direction[0] = std::numeric_limits<float>::infinity();
    require_rejection([&] { writer.append(frame); });
    frame.indoor_lighting = indoor;
    frame.lighting = outdoor;
    require_rejection([&] { writer.append(frame); });
    frame.lighting.reset();
    const IndoorSurfaceEnvironment surface{{.05f, 0, 0, .5f}, {0, 0, .05f, .5f}, {140, 30, 140, 1},
                                           .45f, 0, .6f, .9f, {0, 0, .5f, 0}, {0, .02f, .3f, 0},
                                           {262, 264, 150, 100}};
    const std::array<float, 12> identity{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
    const RoomProbeFrame probe{1, {140, 30, 140},
        {{RoomProbeProxyId::fish2_env_only, identity}, {RoomProbeProxyId::fish2_wall, identity}},
        {.base = {{{0.f, -1.f, 0.f}, .75f, {.1f, .2f, .3f}}},
         .diffuse = {{{0.f, -1.f, 0.f}, 1.125f, {1.f, .5f, .25f}}}}};
    frame.room_probe = probe;
    require_rejection([&] { writer.append(frame); });
    frame.indoor_surface = surface;
    IndoorLocalLights local{};
    local.grid = {-23.f, 24.5f, 23.f, 24.5f};
    local.dimensions = {16, 16};
    local.cells[89] = {1, 0};
    local.lights.push_back({{81.f, 48.6f, 16.2f, 1.f}, {108.f, 28.52f, 222.5f, .02f},
                            {0.f, -.886f, -.464f, .698f}, {}});
    frame.indoor_local_lights = local;
    frame.indoor_local_lights->cells[89][1] = 1;
    require_rejection([&] { writer.append(frame); });
    frame.indoor_local_lights->cells[89][1] = 0;
    frame.room_probe->placements[0].id = RoomProbeProxyId::fish2_wall;
    require_rejection([&] { writer.append(frame); });
    frame.room_probe = probe;
    frame.room_probe->illuminance.diffuse.front().roughness = std::numeric_limits<float>::infinity();
    require_rejection([&] { writer.append(frame); });
    frame.room_probe = probe;
    auto shade_rows = room_shade_identity;
    shade_rows[0][3] = .45f;
    const RoomShadeProjection shade{shade_rows, .8f};
    frame.room_shade = shade;
    frame.room_shade->rows[0][3] = std::numeric_limits<float>::infinity();
    require_rejection([&] { writer.append(frame); });
    frame.room_shade = shade;
    const RoomShadowCamera shadow{1,
        {1, 0, 0, 0, 0, 0, -1, 0, 0, 1, 0, 0},
        {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, -1, -1, 0, 0, -1, 0},
        {0, -1, 0}, 0};
    frame.room_shadow_camera = shadow;
    frame.room_shadow_camera->source_frame = 2;
    require_rejection([&] { writer.append(frame); });
    frame.room_shadow_camera = shadow;
    frame.indoor_lighting->lights.direction = {0, 0, -1};
    require_rejection([&] { writer.append(frame); });
    frame.indoor_lighting = indoor;
    writer.append(frame);

    ++frame.id;
    frame.room_probe.reset();
    frame.indoor_local_lights.reset();
    auto& scene = frame.room_probe_scene.emplace();
    scene.room_identity = 1;
    scene.revision = frame.id;
    scene.eye = probe.eye;
    scene.illuminance = probe.illuminance;
    constexpr std::string_view shell = "IdrMuseumInsect_0";
    auto& model = scene.models.emplace_back();
    std::ranges::copy(shell, model.archive.begin());
    std::ranges::copy(shell, model.model.begin());
    for (uint16_t index = 0; index < room_probe_face_count; ++index) {
        auto& face = scene.faces[index];
        face.clip_from_world[0] = {1, 0, 0, float(index)};
        face.environment.flags = room_probe_complete_face | room_probe_neutral_pass;
        face.environment.grass_controls = RoomProbeGrassControls{{}, .45f, .25f};
        face.ranges.push_back({0, index, 0, 0, 1, identity});
    }
    frame.room_shadow_camera->source_frame = frame.id;
    const auto greenhouse_shadow = *frame.room_shadow_camera;
    ++scene.revision;
    require_rejection([&] { writer.append(frame); });
    --scene.revision;
    scene.faces[0].ranges[0].model = 1;
    require_rejection([&] { writer.append(frame); });
    scene.faces[0].ranges[0].model = 0;
    writer.append(frame);
    const auto greenhouse = scene;
    check_greenhouse_probe_cycle(greenhouse, surface.probe_eye_gain);

    ++frame.id;
    frame.indoor_lighting.reset();
    frame.indoor_surface.reset();
    frame.room_probe_scene.reset();
    frame.room_shade.reset();
    require_rejection([&] { writer.append(frame); });
    frame.room_shadow_camera.reset();
    frame.lighting = outdoor;
    writer.append(frame);
    writer.finish();

    FrameStreamReader reader(stream, digest);
    TypedSceneFrame decoded{};
    if (!reader.next(decoded) || !decoded.indoor_lighting || decoded.lighting ||
        std::memcmp(&*decoded.indoor_lighting, &indoor, sizeof(indoor)) != 0 ||
        !decoded.indoor_surface || std::memcmp(&*decoded.indoor_surface, &surface, sizeof(surface)) != 0 ||
        decoded.indoor_local_lights != local ||
        decoded.room_probe != probe || !decoded.room_shade || decoded.room_shade->rows != shade.rows ||
        decoded.room_shade->strength != shade.strength || !decoded.room_shadow_camera ||
        std::memcmp(&*decoded.room_shadow_camera, &shadow, sizeof(shadow)) != 0 || decoded.room_probe_scene)
        throw std::runtime_error("indoor material inputs did not round-trip independently of outdoor lights");
    if (!reader.next(decoded) || !decoded.room_probe_scene || !decoded.room_shadow_camera || decoded.room_probe ||
        decoded.indoor_local_lights ||
        std::memcmp(&*decoded.room_shadow_camera, &greenhouse_shadow, sizeof(greenhouse_shadow)) != 0 ||
        decoded.room_probe_scene->room_identity != greenhouse.room_identity ||
        decoded.room_probe_scene->revision != greenhouse.revision || decoded.room_probe_scene->eye != greenhouse.eye ||
        decoded.room_probe_scene->models != greenhouse.models || decoded.room_probe_scene->illuminance != greenhouse.illuminance)
        throw std::runtime_error("greenhouse probe did not round-trip alongside indoor shadow and illuminance");
    for (size_t index = 0; index < room_probe_face_count; ++index) {
        const auto& actual = decoded.room_probe_scene->faces[index];
        const auto& expected = greenhouse.faces[index];
        if (actual.clip_from_world != expected.clip_from_world || actual.ranges != expected.ranges ||
            actual.environment.flags != expected.environment.flags ||
            actual.environment.grass_controls != expected.environment.grass_controls)
            throw std::runtime_error("greenhouse probe face lost source inputs");
    }
    if (!reader.next(decoded) || decoded.indoor_lighting || decoded.indoor_surface || decoded.room_probe ||
        decoded.room_probe_scene || decoded.room_shade || decoded.room_shadow_camera || !decoded.lighting || reader.next(decoded))
        throw std::runtime_error("indoor material inputs survived an outdoor transition");
}

void check_home_room_probe_stream() {
    using namespace native_scene;
    std::stringstream stream(std::ios::binary | std::ios::in | std::ios::out);
    FrameStreamWriter writer(stream, {1280, 720, 11, 4}, digest);
    TypedSceneFrame frame{.id = 11, .width = 1280, .height = 720};
    const IndoorLighting light{{{1, 1, 1, 1}, {1, 1, 1, 1}, {1, 1, 1, 1}, {0, -1, 0}, 3.f, .5f}};
    frame.indoor_lighting = light;
    frame.indoor_surface = IndoorSurfaceEnvironment{};
    auto& scene = frame.home_room_probe.emplace();
    scene.room_identity = 3;
    scene.revision = 10;
    scene.eye = {160.f, 30.f, 130.f};
    scene.room_size = {6, 6};
    scene.lighting = light;
    scene.environment.probe_saturation = .6f;
    scene.illuminance.diffuse = {{{0.f, -1.f, 0.f}, 1.125f, {1.f, .5f, .25f}}};
    HomeRoomProbeAssetRef asset;
    constexpr std::string_view model = "RoomMdlFloor6x6", finish = "RoomTexFloorCommon00";
    std::ranges::copy(model, asset.model.begin());
    std::ranges::copy(finish, asset.finish.begin());
    scene.assets.push_back(asset);
    const std::array<float, 12> world{1, 0, 0, 160, 0, 1, 0, 8, 0, 0, 1, 160};
    const HomeRoomProbePlacement placement{0, world, {1, 0, 0, 1}, {1, 0, 0, 1}, {0, 0, .3f, 0}};
    scene.placements.push_back(placement);
    const HomeRoomProbeClip clip{{{1, 0, 0, 3}, {0, 1, 0, 8}, {0, 0, 1, 30}, {0, 0, -1, 1}}};
    scene.faces.fill(clip);
    scene.placements.front().asset = 1;
    require_rejection([&] { writer.append(frame); });
    scene.placements.front().asset = 0;
    scene.revision = 12;
    require_rejection([&] { writer.append(frame); });
    scene.revision = 10;
    writer.append(frame);
    const auto illuminance = scene.illuminance;
    ++frame.id;
    HomeRoomProbeAssetRef ceiling, curtain, black;
    std::ranges::copy(std::string_view{"RoomMdlCeling6x6"}, ceiling.model.begin());
    std::ranges::copy(std::string_view{"RoomTexWallCommon00"}, ceiling.finish.begin());
    std::ranges::copy(std::string_view{"RoomTexCelingWood00"}, ceiling.auxiliary_finish.begin());
    std::ranges::copy(std::string_view{"RoomMdlCurtainNml"}, curtain.model.begin());
    std::ranges::copy(std::string_view{"RoomTexCurtainCommon00"}, curtain.finish.begin());
    std::ranges::copy(std::string_view{"BlackVR"}, black.model.begin());
    scene.assets.insert(scene.assets.end(), {ceiling, curtain, black});
    for (uint32_t index = 1; index < scene.assets.size(); ++index) {
        auto additional = placement;
        additional.asset = index;
        if (index == 2) additional.palette_offset = 0;
        scene.placements.push_back(additional);
    }
    require_rejection([&] { writer.append(frame); });
    scene.bone_palette.assign(home_room_probe_curtain_bones, world);
    scene.bone_palette.back()[5] = std::numeric_limits<float>::quiet_NaN();
    require_rejection([&] { writer.append(frame); });
    scene.bone_palette.back()[5] = 2.f;
    writer.append(frame);
    const auto extended = scene;
    ++frame.id;
    scene.room_size = {6, 8};
    auto set_model = [](HomeRoomProbeAssetRef& entry, std::string_view model_name) {
        entry.model = {};
        std::ranges::copy(model_name, entry.model.begin());
    };
    set_model(scene.assets[0], "RoomMdlFloor6x8");
    scene.assets[0].shape = 1;
    set_model(scene.assets[1], "RoomMdlCeling6x8");
    require_rejection([&] { writer.append(frame); });
    scene.assets[0].floor_ao = HomeRoomProbeFloorAo::floor_8x8;
    scene.assets[1].floor_ao = HomeRoomProbeFloorAo::floor_8x8;
    HomeRoomProbeAssetRef backdrop;
    set_model(backdrop, room_environment::archive);
    backdrop.environment_binding = 0x20120d05;
    scene.assets.push_back(backdrop);
    auto& backdrop_pose = scene.placements.emplace_back(placement);
    backdrop_pose.asset = static_cast<uint32_t>(scene.assets.size() - 1);
    backdrop_pose.environment_controls = {.25f, 1.f, .5f, -1.f};
    require_rejection([&] { writer.append(frame); });
    backdrop_pose.environment_controls[3] = 1.25f;
    writer.append(frame);
    const auto material_state = scene;
    ++frame.id;
    frame.home_room_probe.reset();
    writer.append(frame);
    writer.finish();

    FrameStreamReader reader(stream, digest);
    TypedSceneFrame decoded{};
    if (!reader.next(decoded) || !decoded.home_room_probe ||
        decoded.home_room_probe->assets != std::vector{asset} || decoded.home_room_probe->placements != std::vector{placement} ||
        decoded.home_room_probe->faces[5] != clip || decoded.home_room_probe->eye != std::array{160.f, 30.f, 130.f} ||
        decoded.home_room_probe->room_identity != 3 || decoded.home_room_probe->revision != 10 ||
        decoded.home_room_probe->environment.probe_saturation != .6f || decoded.home_room_probe->illuminance != illuminance ||
        !reader.next(decoded) || !decoded.home_room_probe || decoded.home_room_probe->assets != extended.assets ||
        decoded.home_room_probe->placements != extended.placements || decoded.home_room_probe->bone_palette != extended.bone_palette ||
        !reader.next(decoded) || !decoded.home_room_probe || decoded.home_room_probe->assets != material_state.assets ||
        decoded.home_room_probe->placements != material_state.placements || decoded.home_room_probe->room_size != material_state.room_size ||
        !reader.next(decoded) || decoded.home_room_probe || reader.next(decoded))
        throw std::runtime_error("the home cube scene did not round-trip and clear");

    HomeRoomProbePublisher publisher;
    RoomProbeIlluminanceLatch latch;
    latch.observe({7, 19, 20, illuminance});
    EvaluatedHomeProbeLayout layout{19, material_state.room_size, material_state.assets, material_state.placements,
                                    material_state.bone_palette};
    constexpr RoomCubeCamera camera{{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0}, {1, 1000}};
    for (uint64_t source = 1; source <= home_room_probe_face_count; ++source) {
        publisher.face(source, 19, uint32_t(source - 1), camera);
        layout.bone_palette.back()[3] = static_cast<float>(source);
        layout.assets.back().environment_binding = 0x20120d00 | static_cast<uint32_t>(source);
        layout.placements.back().environment_controls[0] = static_cast<float>(source) / 8.f;
        if (publisher.publish(source, layout, light, IndoorSurfaceEnvironment{}, latch))
            throw std::runtime_error("the home cube published before its complete lobe bank");
    }
    layout.bone_palette.back()[3] = 7.f;
    const auto generation = publisher.publish(7, layout, light, IndoorSurfaceEnvironment{}, latch);
    if (!generation || generation->revision != 7 || generation->bone_palette != layout.bone_palette ||
        generation->assets != layout.assets || generation->placements != layout.placements)
        throw std::runtime_error("dynamic curtain or window backdrop state restarted the home cube generation");
    layout.bone_palette.back()[3] = 8.f;
    const auto held = publisher.publish(8, layout, light, IndoorSurfaceEnvironment{}, latch);
    if (!held || held->bone_palette != generation->bone_palette)
        throw std::runtime_error("the published home cube generation lost its immutable curtain pose");
    const auto after_gap = publisher.publish(11, layout, light, IndoorSurfaceEnvironment{}, latch);
    if (!after_gap || after_gap->room_identity != held->room_identity || after_gap->revision != held->revision)
        throw std::runtime_error("two missing primary views discarded an evaluated same-room probe");
    layout.floor_owner = 21;
    if (publisher.publish(12, layout, light, IndoorSurfaceEnvironment{}, latch))
        throw std::runtime_error("a different floor owner borrowed an earlier room probe generation");
}

void check_park_ground_light(TypedSceneFrame frame) {
    constexpr uint64_t scene = 0x1000;
    constexpr auto flags_offset = 88 + sizeof(uint64_t);
    const ParkGroundLight ground{{.452729046f, .42f, .38f}};
    const auto read = [&](void* output, uint64_t address, size_t size) {
        if (address != scene + 0x6a4 || size != sizeof(ground.color)) return false;
        std::memcpy(output, ground.color.data(), size);
        return true;
    };
    if (native_sky_source::read_park_ground_light(scene, read) != ground ||
        native_sky_source::read_park_ground_light(scene + 4, read))
        throw std::runtime_error("Park ground light did not read the authored Common RGB source");

    const auto encode = [&](const TypedSceneFrame& input) {
        std::ostringstream data(std::ios::binary);
        FrameStreamWriter writer(data, {input.width, input.height, input.id, 1}, digest);
        writer.append(input);
        writer.finish();
        return data.str();
    };
    const auto legacy = encode(frame);
    frame.park_ground_light = ground;
    const auto expanded = encode(frame);
    const std::string_view payload(reinterpret_cast<const char*>(ground.color.data()), sizeof(ground.color));
    const auto payload_offset = expanded.find(payload);
    uint32_t flags = 0;
    std::memcpy(&flags, expanded.data() + flags_offset, sizeof(flags));
    if (expanded.size() != legacy.size() + sizeof(ground) || payload_offset == std::string::npos ||
        !(flags & frame_stream::has_park_ground_light))
        throw std::runtime_error("Park ground light did not use its 12-byte wire extension");
    auto stripped = expanded;
    stripped.erase(payload_offset, sizeof(ground));
    const uint32_t legacy_flags = flags & ~frame_stream::has_park_ground_light;
    std::memcpy(stripped.data() + flags_offset, &legacy_flags, sizeof(legacy_flags));
    if (stripped != legacy) throw std::runtime_error("Park ground light changed the legacy frame layout");

    std::istringstream source(expanded);
    FrameStreamReader reader(source, digest);
    TypedSceneFrame decoded{};
    if (!reader.next(decoded) || decoded.park_ground_light != ground || reader.next(decoded))
        throw std::runtime_error("Park ground light did not round-trip");
    std::istringstream old_source(legacy);
    FrameStreamReader old_reader(old_source, digest);
    if (!old_reader.next(decoded) || decoded.park_ground_light || old_reader.next(decoded))
        throw std::runtime_error("Legacy frame retained a previous ground color");

    auto malformed = expanded;
    const uint32_t orphan_flags = flags & ~frame_stream::has_lighting;
    std::memcpy(malformed.data() + flags_offset, &orphan_flags, sizeof(orphan_flags));
    require_rejection([&] {
        std::istringstream orphan(malformed);
        FrameStreamReader orphan_reader(orphan, digest);
        orphan_reader.next(decoded);
    });
    frame.park_ground_light->color[0] = std::numeric_limits<float>::quiet_NaN();
    require_rejection([&] { encode(frame); });
    frame.park_ground_light = ground;
    frame.park_probe_surface.reset();
    require_rejection([&] { encode(frame); });
}

void check_park_shadow_zone(TypedSceneFrame frame) {
    constexpr uint64_t scene = 0x1000;
    constexpr auto flags_offset = 88 + sizeof(uint64_t);
    const ParkShadowZone zone{{713.765f, -21.858f}, 60.f, 50.f};
    const auto read = [&](void* output, uint64_t address, size_t size) {
        if (size != sizeof(float)) return false;
        constexpr std::array offsets{0x754u, 0x75cu, 0x640u, 0x644u};
        const std::array values{zone.center_xz[0], zone.center_xz[1], zone.radius, zone.fade};
        for (size_t lane = 0; lane < offsets.size(); ++lane) {
            if (address == scene + offsets[lane]) {
                std::memcpy(output, &values[lane], size);
                return true;
            }
        }
        return false;
    };
    if (native_sky_source::read_park_shadow_zone(scene, read) != zone ||
        native_sky_source::read_park_shadow_zone(scene + 4, read))
        throw std::runtime_error("Park shadow zone lost its authored scene offsets");

    const auto encode = [&](const TypedSceneFrame& input) {
        std::ostringstream data(std::ios::binary);
        FrameStreamWriter writer(data, {input.width, input.height, input.id, 1}, digest);
        writer.append(input);
        writer.finish();
        return data.str();
    };
    const auto legacy = encode(frame);
    frame.park_shadow_zone = zone;
    auto expanded = encode(frame);
    const std::string_view payload(reinterpret_cast<const char*>(&zone), sizeof(zone));
    const auto payload_offset = expanded.find(payload);
    uint32_t flags{};
    std::memcpy(&flags, expanded.data() + flags_offset, sizeof(flags));
    if (expanded.size() != legacy.size() + sizeof(zone) || payload_offset == std::string::npos ||
        !(flags & frame_stream::has_park_shadow_zone))
        throw std::runtime_error("Park shadow zone did not use its 16-byte wire extension");
    auto stripped = expanded;
    stripped.erase(payload_offset, sizeof(zone));
    const auto legacy_flags = flags & ~frame_stream::has_park_shadow_zone;
    std::memcpy(stripped.data() + flags_offset, &legacy_flags, sizeof(legacy_flags));
    if (stripped != legacy) throw std::runtime_error("Park shadow zone changed the legacy frame layout");

    std::istringstream source(expanded);
    FrameStreamReader reader(source, digest);
    TypedSceneFrame decoded{};
    if (!reader.next(decoded) || decoded.park_shadow_zone != zone || reader.next(decoded))
        throw std::runtime_error("Park shadow zone did not round-trip on its source frame");
    std::istringstream old_source(legacy);
    FrameStreamReader old_reader(old_source, digest);
    if (!old_reader.next(decoded) || decoded.park_shadow_zone || old_reader.next(decoded))
        throw std::runtime_error("Legacy frame retained the previous Park shadow zone");

    auto malformed = expanded;
    const auto orphan_flags = flags & ~frame_stream::has_lighting;
    std::memcpy(malformed.data() + flags_offset, &orphan_flags, sizeof(orphan_flags));
    const auto reject_stream = [&](const std::string& bytes) {
        std::istringstream input(bytes);
        FrameStreamReader invalid(input, digest);
        invalid.next(decoded);
    };
    require_rejection([&] { reject_stream(malformed); });
    constexpr auto invalid_fade = std::numeric_limits<float>::infinity();
    std::memcpy(expanded.data() + payload_offset + offsetof(ParkShadowZone, fade), &invalid_fade, sizeof(invalid_fade));
    require_rejection([&] { reject_stream(expanded); });
    frame.park_shadow_zone->fade = -1.f;
    require_rejection([&] { encode(frame); });
    frame.park_shadow_zone = zone;
    frame.park_probe_surface.reset();
    require_rejection([&] { encode(frame); });
}

void check_stream() {
    std::stringstream stream(std::ios::binary | std::ios::in | std::ios::out);
    FrameStreamWriter writer(stream, {1280, 720, 1380, 2}, digest);
    TypedSceneFrame frame{};
    frame.id = 1380;
    frame.width = 1280;
    frame.height = 720;
    frame.camera[12] = 42;
    frame.instances = {{{3}, {1, 1, 1, 1}, {1, 0, 0, 2, 0, 1, 0, 3, 0, 0, 1, 4}}};
    frame.palette_offsets = {0};
    frame.bone_palette = {{{1, 0, 0, 7, 0, 1, 0, 8, 0, 0, 1, 9}}};
    frame.deformation.emplace();
    frame.deformation->drum[3] = 200;
    frame.grass.emplace();
    frame.grass->season = .75;
    frame.grass_edge = NativeSceneLiveGrassEdge{6, {10, 20, 30}, .25f};
    frame.lighting = OutdoorLighting{{1, .8f, .6f, 1}, {.3f, .4f, .5f, 1}, {.1f, .2f, .3f, 1},
                                     {0, -1, 0}, .8f, .5f};
    const SkyScatterParameters sky{{10, .0298527f, .102947f, 0}, {0, -1, 0, 0}};
    frame.sky = sky;
    auto& entrance = frame.entrance.emplace();
    entrance.dark_fog_plane = {0, 0, -1, -10};
    entrance.fog_controls = {.04f, .5f};
    entrance.window_emission = 6.f;
    entrance.has_window_emission = 1;
    entrance.sun_direction = {0, -1, 0, 0};
    entrance.scatter_range = {100, 20, 0, 0};
    entrance.scatter_controls = {.1f, .2f, .8f, 0};
    ParkSkyAtmosphere park_sky{};
    park_sky.scatter = sky;
    park_sky.tint = {1, .8f, .7f, 0};
    // Evaluated at the museum threshold before the first outdoor step.
    park_sky.lookup[0] = -.502486706f;
    park_sky.light_direction = {0, -1, 0, 0};
    park_sky.exposure = {0, 1, .5f, 0};
    frame.park_sky = park_sky;
    frame.park_sky->lookup[0] = std::numeric_limits<float>::quiet_NaN();
    require_rejection([&] { writer.append(frame); });
    frame.park_sky = park_sky;
    ParkCloudState park_clouds{.model = ParkCloudModel::summer, .fingerprints = {11, 22, 33, 44}};
    park_clouds.uv[3][0] = -3.1419f;
    park_clouds.edge_controls = {.75f, .3f, 240.f, .15f};
    frame.park_clouds = park_clouds;
    const SceneTone tone{.75f, .625f};
    frame.scene_tone = tone;
    const auto moon_uv = vr_moon_texture_transform(TextureSrt{0, 1.f, 1.f, 0.1620659f, 0.f, 0.f});
    if (!moon_uv || std::abs((*moon_uv)[0][1] - 0.16135745f) > 5e-5f ||
        std::abs((*moon_uv)[0][2] + 0.07410932f) > 5e-5f || std::abs((*moon_uv)[1][2] - 0.08724815f) > 5e-5f)
        throw std::runtime_error("VRMoon lost the centered texture rotation");
    const VrMoonState::Transform moon_root{{{50, 0, 0, 689.1385f},
                                           {0, 50, 0, -156.7956f}, {0, 0, 50, -658.8199f}}};
    const std::array<float, 16> moon_camera{2.8938117f, 0, 0, -1868.5048f, 0, -4.9271803f, 1.4796381f, 123.1795f,
        0, -.2876183f, -.9577659f, 145.1854f, 0, -.2876125f, -.9577468f, 147.1825f};
    const auto moon_billboard = vr_moon_billboard(moon_root, moon_camera);
    if (!moon_billboard || std::abs((*moon_billboard)[2][1] + 14.380627f) > 1e-4f ||
        std::abs((*moon_billboard)[1][2] - 14.380627f) > 1e-4f || (*moon_billboard)[2][3] != moon_root[2][3])
        throw std::runtime_error("VRMoon lost its evaluated view-facing billboard pose");
    const VrMoonState moon{.texture_keys = {1, 2, 3, 4}, .uv = *moon_uv, .emission = 15.f,
        .force_alpha = 1.f, .prepass_alpha = 1.f, .scatter_start = 20.f, .scatter_range = 45.f};
    frame.moon = moon;
    const std::array waterfall_flow{.17f, -.23f, .31f, -.47f};
    frame.waterfall_flow = waterfall_flow;
    frame.waterfall_flow->front() = std::numeric_limits<float>::infinity();
    require_rejection([&] { writer.append(frame); });
    frame.waterfall_flow = waterfall_flow;
    const OceanWaves waves{{
        {{12.f, 13.f}, {.01f, .02f}, {0.f, 1.f}, .4f},
        {{-18.f, 2.f}, {.03f, .04f}, {1.f, 0.f}, .7f},
    }};
    frame.ocean_waves = waves;
    frame.ocean_waves->back().inverse_extent[0] = 0.f;
    require_rejection([&] { writer.append(frame); });
    frame.ocean_waves = waves;
    const ParkProbeSkyState probe{{0, 20, 0}, {721.8368f, -31.431412f, -123.826904f}, 1.f, 2.5f};
    frame.park_probe_sky = probe;
    frame.park_probe_sky->scatter_origin[0] = std::numeric_limits<float>::quiet_NaN();
    require_rejection([&] { writer.append(frame); });
    frame.park_probe_sky = probe;
    const ParkProbeSurfaceState surface{
        .light_grid = {{645, -23.6f, -104.8f}, {805, 76.4f, 55.2f}, {725, -23.6f, -24.8f},
                       {10, 100, 10}, {16, 1, 16}},
        .ground_projection = {{{1.f / 1440.f, 0, 0, 0}, {0, 0, 1.f / 1280.f, 0}}},
        .radiance_gain = .6f,
        .directional_shadow_weight = .858f,
        .atlas_color_weight = .339f,
        .ambient_occlusion_weight = .5f,
        .grass_edge_blend = .25f,
        .material_response = .1f,
        .material_response_controls = {.1f, .02f, .3f, .4f},
        .environment_override = 1.f,
    };
    frame.park_probe_surface = surface;
    frame.park_probe_surface->ground_projection[1][2] = std::numeric_limits<float>::quiet_NaN();
    require_rejection([&] { writer.append(frame); });
    frame.park_probe_surface = surface;
    frame.park_probe_sky.reset();
    require_rejection([&] { writer.append(frame); });
    frame.park_probe_sky = probe;
    const ParkFacadeControls facade{
        .direct_compensation = 1.25f,
        .feature_albedo = .25f,
        .edge_color = {.05f, .1f, .3f, 1.f},
        .edge_direction = {0, -1, 0},
        .edge_view_axis = {1, 0, 0},
        .edge_curve = {1, 2, .5f, 1.5f},
        .edge_grazing = .75f,
    };
    frame.park_facade_controls = facade;
    frame.park_facade_controls->edge_curve[2] = std::numeric_limits<float>::quiet_NaN();
    require_rejection([&] { writer.append(frame); });
    frame.park_facade_controls = facade;
    check_park_ground_light(frame);
    check_park_shadow_zone(frame);
    const SurfaceEmissionMotion motion{0, 3, {1, 1, .625f, 0}, 13.9f};
    frame.surface_emission_motion = {motion};
    frame.surface_emission_motion.push_back(motion);
    require_rejection([&] { writer.append(frame); });
    frame.surface_emission_motion.pop_back();
    frame.sprites = {{{5}, {0, 0, 1, 1}, {0, 0, 1, 1}, {1, 1, 1, .5}}};
    frame.foliage_v = {1.2f};
    writer.append(frame);
    require_rejection([&] { writer.append(frame); });
    ++frame.id;
    frame.instances.clear();
    frame.palette_offsets.clear();
    frame.bone_palette.clear();
    frame.sprites.clear();
    frame.foliage_v.clear();
    frame.deformation.reset();
    frame.grass.reset();
    require_rejection([&] { writer.append(frame); });
    frame.grass_edge.reset();
    frame.lighting->direction = {0, 0, 0};
    require_rejection([&] { writer.append(frame); });
    frame.lighting.reset();
    frame.sky->sun_direction[0] = std::numeric_limits<float>::quiet_NaN();
    require_rejection([&] { writer.append(frame); });
    frame.sky.reset();
    require_rejection([&] { writer.append(frame); });  // No instance for the remaining material record.
    frame.surface_emission_motion.clear();
    frame.entrance->scatter_range[0] = 0;
    require_rejection([&] { writer.append(frame); });
    frame.entrance.reset();
    frame.park_sky->exposure[2] = 0;
    require_rejection([&] { writer.append(frame); });
    frame.park_sky.reset();
    require_rejection([&] { writer.append(frame); });
    frame.park_clouds.reset();
    frame.moon.reset();
    frame.scene_tone.reset();
    frame.scene_tone = tone;
    require_rejection([&] { writer.append(frame); });
    frame.scene_tone.reset();
    require_rejection([&] { writer.append(frame); });  // The probe also requires ParkVR.
    frame.park_probe_sky.reset();
    require_rejection([&] { writer.append(frame); });  // The surface requires the probe context.
    frame.park_probe_surface.reset();
    require_rejection([&] { writer.append(frame); });  // The facade also requires the probe context.
    frame.park_facade_controls.reset();
    frame.waterfall_flow.reset();
    frame.ocean_waves.reset();
    writer.append(frame);
    writer.finish();

    const auto bytes = stream.str();
    FrameStreamReader reader(stream, digest);
    if (reader.info().first != 1380 || reader.info().count != 2) throw std::runtime_error("bad header");
    TypedSceneFrame decoded{};
    decoded.instances.reserve(64);
    const auto capacity = decoded.instances.capacity();
    if (!reader.next(decoded) || decoded.id != 1380 || decoded.camera[12] != 42 || decoded.instances.at(0).mesh != 3 ||
        decoded.palette_offsets.at(0) != 0 || decoded.bone_palette.at(0).model[3] != 7 ||
        decoded.deformation->drum[3] != 200 || decoded.grass->season != .75 || decoded.sprites.at(0).rgba[3] != .5 ||
        decoded.foliage_v.at(0) != 1.2f || !decoded.grass_edge || decoded.grass_edge->texture != 6 ||
        decoded.grass_edge->eye[2] != 30 || decoded.grass_edge->ratio != .25f || !decoded.lighting ||
        decoded.lighting->direct_intensity != .8f || decoded.lighting->ground_color[1] != .2f ||
        decoded.lighting->direction[1] != -1 || decoded.sky != sky || !decoded.entrance ||
        decoded.entrance->fog_controls != std::array{.04f, .5f} ||
        decoded.entrance->window_emission != 6.f || decoded.entrance->has_window_emission != 1 ||
        decoded.entrance->scatter_controls != std::array{.1f, .2f, .8f, 0.f} || decoded.park_sky != park_sky ||
        decoded.park_clouds != park_clouds || decoded.scene_tone != tone || decoded.moon != moon ||
        decoded.park_probe_sky != probe || decoded.park_probe_surface != surface || decoded.park_facade_controls != facade ||
        decoded.surface_emission_motion != std::vector{motion} || decoded.waterfall_flow != waterfall_flow ||
        decoded.ocean_waves != waves ||
        decoded.instances.capacity() != capacity)
        throw std::runtime_error("rich frame did not survive its wire round trip");
    if (!reader.next(decoded) || decoded.id != 1381 || !decoded.instances.empty() || decoded.deformation || decoded.grass ||
        decoded.grass_edge || decoded.lighting || decoded.sky || decoded.entrance || decoded.park_sky || decoded.park_clouds || decoded.moon ||
        decoded.scene_tone || decoded.park_probe_sky || decoded.park_probe_surface || decoded.park_facade_controls ||
        decoded.waterfall_flow || decoded.ocean_waves ||
        !decoded.surface_emission_motion.empty() ||
        !decoded.palette_offsets.empty() ||
        !decoded.bone_palette.empty() || !decoded.foliage_v.empty() ||
        !decoded.sprites.empty() || decoded.instances.capacity() != capacity || reader.next(decoded))
        throw std::runtime_error("second frame or end of stream was incorrect");
    require_rejection([&] {
        std::istringstream wrong(bytes);
        FrameStreamReader mismatch(wrong, std::string(64, '0'));
    });
    require_rejection([&] {
        std::istringstream truncated(bytes.substr(0, bytes.size() - 1));
        FrameStreamReader short_stream(truncated, digest);
        short_stream.next(decoded);
        short_stream.next(decoded);
    });
    const auto probe_offset = bytes.find(std::string_view(reinterpret_cast<const char*>(&probe), sizeof(probe)));
    if (probe_offset == std::string::npos) throw std::runtime_error("probe controls absent from stream");
    auto corrupted = bytes;
    const float invalid_gain = std::numeric_limits<float>::infinity();
    std::memcpy(corrupted.data() + probe_offset + offsetof(ParkProbeSkyState, sky_scatter_gain),
                &invalid_gain, sizeof(invalid_gain));
    require_rejection([&] {
        std::istringstream nonfinite(corrupted);
        FrameStreamReader corrupt_reader(nonfinite, digest);
        corrupt_reader.next(decoded);
    });
    const auto surface_offset = probe_offset + sizeof(probe);
    if (surface_offset + sizeof(surface) > bytes.size() ||
        std::memcmp(bytes.data() + surface_offset, &surface, sizeof(surface)) != 0)
        throw std::runtime_error("surface controls did not follow the probe sky controls");
    corrupted = bytes;
    std::memcpy(corrupted.data() + surface_offset + offsetof(ParkProbeSurfaceState, radiance_gain),
                &invalid_gain, sizeof(invalid_gain));
    require_rejection([&] {
        std::istringstream nonfinite(corrupted);
        FrameStreamReader corrupt_reader(nonfinite, digest);
        corrupt_reader.next(decoded);
    });
    require_rejection([&] {
        std::istringstream truncated(bytes.substr(0, surface_offset + sizeof(surface) - 1));
        FrameStreamReader short_stream(truncated, digest);
        short_stream.next(decoded);
    });
    const auto flow_offset = surface_offset + sizeof(surface);
    const auto ocean_offset = flow_offset + sizeof(waterfall_flow);
    if (ocean_offset > bytes.size() ||
        std::memcmp(bytes.data() + flow_offset, &waterfall_flow, sizeof(waterfall_flow)) != 0)
        throw std::runtime_error("waterfall offsets did not follow the probe surface controls");
    const auto facade_offset = ocean_offset + sizeof(waves);
    if (facade_offset > bytes.size() || std::memcmp(bytes.data() + ocean_offset, &waves, sizeof(waves)) != 0)
        throw std::runtime_error("ocean waves did not follow waterfall flow");
    corrupted = bytes;
    std::memcpy(corrupted.data() + flow_offset, &invalid_gain, sizeof(invalid_gain));
    require_rejection([&] {
        std::istringstream nonfinite(corrupted);
        FrameStreamReader corrupt_reader(nonfinite, digest);
        corrupt_reader.next(decoded);
    });
    if (facade_offset + sizeof(facade) > bytes.size() ||
        std::memcmp(bytes.data() + facade_offset, &facade, sizeof(facade)) != 0)
        throw std::runtime_error("facade controls did not follow the waterfall offsets");
    corrupted = bytes;
    std::memcpy(corrupted.data() + facade_offset + offsetof(ParkFacadeControls, edge_grazing),
                &invalid_gain, sizeof(invalid_gain));
    require_rejection([&] {
        std::istringstream nonfinite(corrupted);
        FrameStreamReader corrupt_reader(nonfinite, digest);
        corrupt_reader.next(decoded);
    });
    require_rejection([&] {
        std::istringstream truncated(bytes.substr(0, facade_offset + sizeof(facade) - 1));
        FrameStreamReader short_stream(truncated, digest);
        short_stream.next(decoded);
    });

    constexpr size_t first_frame_flags = 4 + 3 * sizeof(uint32_t) + 2 * sizeof(uint64_t) + digest.size();
    uint32_t flags;
    std::memcpy(&flags, bytes.data() + first_frame_flags, sizeof(flags));
    auto orphan = bytes;
    const uint32_t orphan_flags = flags & ~frame_stream::has_park_probe_sky;
    std::memcpy(orphan.data() + first_frame_flags, &orphan_flags, sizeof(orphan_flags));
    orphan.erase(probe_offset, sizeof(probe));
    require_rejection([&] {
        std::istringstream missing_probe(orphan);
        FrameStreamReader orphan_reader(missing_probe, digest);
        orphan_reader.next(decoded);
    });

    // Keep only the facade extension while removing the required probe sky context.
    orphan = bytes;
    const uint32_t facade_orphan_flags = orphan_flags & ~frame_stream::has_park_probe_surface;
    std::memcpy(orphan.data() + first_frame_flags, &facade_orphan_flags, sizeof(facade_orphan_flags));
    orphan.erase(probe_offset, sizeof(probe) + sizeof(surface));
    require_rejection([&] {
        std::istringstream missing_probe(orphan);
        FrameStreamReader orphan_reader(missing_probe, digest);
        orphan_reader.next(decoded);
    });

    auto legacy = bytes;
    const uint32_t pre_facade_flags = flags & ~frame_stream::has_park_facade_controls;
    std::memcpy(legacy.data() + first_frame_flags, &pre_facade_flags, sizeof(pre_facade_flags));
    legacy.erase(facade_offset, sizeof(facade));
    std::istringstream pre_facade(legacy);
    FrameStreamReader pre_facade_reader(pre_facade, digest);
    decoded.park_facade_controls = facade;
    if (!pre_facade_reader.next(decoded) || decoded.park_probe_surface != surface || decoded.park_facade_controls ||
        decoded.surface_emission_motion != std::vector{motion} || decoded.instances.at(0).mesh != 3 ||
        !pre_facade_reader.next(decoded) || pre_facade_reader.next(decoded))
        throw std::runtime_error("legacy frame with probe surface controls did not decode");

    const uint32_t legacy_flags = pre_facade_flags & ~frame_stream::has_park_probe_surface;
    std::memcpy(legacy.data() + first_frame_flags, &legacy_flags, sizeof(legacy_flags));
    legacy.erase(surface_offset, sizeof(surface));
    std::istringstream older(legacy);
    FrameStreamReader older_reader(older, digest);
    decoded.park_probe_surface = surface;
    if (!older_reader.next(decoded) || decoded.park_probe_sky != probe || decoded.park_probe_surface || decoded.park_facade_controls ||
        decoded.surface_emission_motion != std::vector{motion} || decoded.instances.at(0).mesh != 3 ||
        !older_reader.next(decoded) || older_reader.next(decoded))
        throw std::runtime_error("legacy frame with probe sky controls did not decode");

    require_rejection([&] {
        std::istringstream padded(bytes + '!');
        FrameStreamReader extra(padded, digest);
        extra.next(decoded);
        extra.next(decoded);
    });
}
}

int main() {
    try {
        check_sky_source();
        check_stream();
        check_home_room_probe_stream();
        check_particle_material_stream();
        check_plant_wind_stream();
        check_field_grass_stream();
        check_indoor_lighting_stream();
        check_menu_model_preview_stream();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
