#include "album_capture_channel.h"
#include "design_channel.h"
#include "furnishing_visibility.h"
#include "island_layout_channel.h"
#include "live_assets_channel.h"
#include "live_channel.h"
#include "reference_capture/live_window.h"
#include "scene_status.h"
#include "viewer_input.h"

#include <iostream>
#include <thread>

namespace {
using namespace native_scene;
constexpr std::string_view digest = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
constexpr std::string_view wrong = "ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff";

void require(bool value, const char* error) {
    if (!value) throw std::runtime_error(error);
}

void check_furnishing_visibility() {
    namespace visibility = furnishing_visibility;
    constexpr uint32_t asset = asset_channel::dynamic_bit | 512u;
    const auto masked = visibility::reference(asset, 5);
    require(masked && visibility::asset_index(*masked) == 512 && visibility::mask(*masked) == 5,
            "furnishing visibility changed the registered asset ID");
    require(visibility::visible(5, 0) && !visibility::visible(5, 1) && visibility::visible(5, 2) &&
            !visibility::visible(5, UINT32_MAX), "furnishing visibility tested the wrong original section");
    require(visibility::asset_index(asset) == 512 && !visibility::mask(asset) && visibility::visible(0, 1),
            "unmasked references stopped retaining all sections");
    require(!visibility::reference(asset, 0) && !visibility::reference(asset, 16) &&
            !visibility::reference(asset | shore_contact::anchor_bit, 5),
            "invalid or conflicting furnishing visibility was packed");
    require(!shore_contact::pending(*masked) &&
            !visibility::tagged(island_layout::shoreline_tag | 1u) &&
            !visibility::tagged(asset | shore_contact::anchor_bit | shore_contact::water_bit),
            "furnishing visibility overlaps a shoreline reference");
}

template <class F> void rejects(F action, const char* error) {
    try {
        action();
    } catch (const std::exception&) {
        return;
    }
    throw std::runtime_error(error);
}

void check_island_layout(const std::wstring& name) {
    island_layout::Mailbox reader(name, false);
    require(!reader.updated(0), "a missing island had a layout update");
    island_layout::Mailbox writer(name, true);
    rejects([&] { island_layout::Mailbox second(name, true); }, "second island writer attached");
    island_layout::Layout layout{};
    layout.tiles.front() = 25;
    layout.acres.back() = 42;
    require(writer.publish(layout) == 1, "initial island revision was lost");
    const auto initial = reader.updated(0);
    require(initial && initial->revision == 1 && initial->layout == layout, "island payload was not preserved");
    require(writer.publish(layout) == 1 && !reader.updated(1), "unchanged layout invalidated the atlas");
    layout.tiles[6] = 2;
    require(writer.publish(layout) == 2, "terrain edit did not advance the layout");
    layout.acres.front() = 38;
    require(writer.publish(layout) == 3, "shoreline edit did not advance the layout");
    const auto latest = reader.updated(1);
    require(latest && latest->revision == 3 && latest->layout == layout, "latest island revision was not coherent");
}

void check_album_capture(const std::wstring& name) {
    album_capture::Channel viewer(name, true);
    album_capture::Channel title(name, false);
    const std::string path = "H:/screenshots/Island.png";
    require(!viewer.take() && !title.publish(0, path), "invalid photo request entered the album queue");
    for (uint64_t i = 1; i <= 8; ++i)
        require(title.publish(i, path + std::to_string(i)), "photo request was lost");
    require(!title.publish(9, path), "full photo queue replaced an unread request");
    for (uint64_t i = 1; i <= 8; ++i) {
        const auto request = viewer.take();
        require(request && request->frame == i && request->path.data() == path + std::to_string(i),
                "photo request changed across the album channel");
    }
    require(!viewer.take() && title.publish(9, path), "album queue did not reuse a consumed slot");
    const auto reused = viewer.take();
    require(reused && reused->frame == 9, "album queue reused the wrong slot");
}

void check_design(const std::wstring& name) {
    design_channel::Pixels first{};
    first.back() = 255;
    auto second = first;
    second.front() = 192;
    const auto digest = design_channel::hash(first);
    require(!design_channel::read(name, digest), "unpublished design had pixels");
    {
        design_channel::Publisher source(name);
        require(source.publish(first) == digest, "original design was lost");
        const auto next = source.publish(second);
        require(next && next != digest, "replacement design reused the original entry");
        require(source.publish(first) == digest && design_channel::read(name, digest) == first &&
                design_channel::read(name, next) == second, "design change replaced immutable pixels");
    }
    require(!design_channel::read(name, digest), "design pixels outlived their source");

    asset_channel::Asset garment;
    require(garment.assign(garment.archive, "tops") && garment.assign(garment.model, asset_channel::custom_shirt),
            "custom garment identifier was rejected");
    garment.kind = asset_channel::Kind::custom_shirt;
    garment.bone_count = 18;
    require(!garment.valid(), "custom garment was accepted without a design");
    garment.body_digest = digest;
    require(garment.valid(), "mannequin garment was rejected without an equipped item");
    garment.kind = asset_channel::Kind::clothing;
    garment.body_digest = 0;
    require(!garment.valid(), "regular clothing was accepted without an equipped item");
}

void check_face_archive_hint(const std::wstring& name) {
    using namespace asset_channel;
    Registry registry(name, true);
    Asset face;
    face.kind = Kind::face;
    face.bone_count = 30;
    face.body_digest = 1;
    face.fabric_digest = 2;
    require(face.assign(face.archive, "PlayerBody") && face.assign(face.model, "mEye_5"),
            "facial expression identifier was rejected");
    require(face.assign(face.body, "PlayerEye16") && registry.enroll(face) == dynamic_bit,
            "facial expression archive hint was rejected");
    require(face.assign(face.body, "PlayerEyeBite00") && registry.enroll(face) == dynamic_bit,
            "another eye archive changed the active expression ID");
    require(face.assign(face.body, "PlayerMouth03") && !registry.enroll(face),
            "an eye expression accepted a mouth archive hint");
    face.body = {};
    require(registry.enroll(face) == dynamic_bit, "an expression with no archive hint changed ID");
    face.fabric_digest = 3;
    require(registry.enroll(face) == (dynamic_bit | 1u), "a different Mix binding retained the expression ID");

    constexpr uint64_t first_normal = 0x00123456789abcde;
    assign_face_normal(face, first_normal);
    require(Asset::name(face.fabric) == "00123456789abcde" && face_normal_digest(face) == first_normal,
            "face normal digest did not round trip as fixed-width lowercase hexadecimal");
    require(registry.enroll(face) == (dynamic_bit | 2u), "a signed normal reused the baked expression ID");
    require(face.assign(face.body, "PlayerEye01") && registry.enroll(face) == (dynamic_bit | 2u),
            "a normal-mapped expression ID changed when its archive hint changed");

    assign_face_normal(face, 0xffffffffffffffffull);
    require(registry.enroll(face) == (dynamic_bit | 3u) && face_normal_digest(registry.at(3)) == 0xffffffffffffffffull,
            "a different normal did not receive its own registry entry");
    for (const auto malformed : {"0000000000000000", "00123456789ABCDE", "00123456789abcdeg", "00123456789abcd"}) {
        require(face.assign(face.fabric, malformed) && !registry.enroll(face), "an invalid face normal digest was accepted");
    }
    assign_face_normal(face, 0);
    require(face_normal_digest(face) == 0 && registry.enroll(face) == (dynamic_bit | 1u),
            "an empty normal digest failed to resolve the older expression");
}

void check_room_archive_registry(const std::wstring& name) {
    using namespace asset_channel;
    const auto key = name + L"-room-archives";
    Registry assets(key, true);
    Registry reader(key, false, RegistryUse::room_archives);
    require(reader.size() == 0, "archive reader attached to the scene asset registry");
    Registry opened(key, true, RegistryUse::room_archives);
    Asset cue;
    cue.kind = Kind::room_archive;
    cue.item_id = 1510;
    require(Asset::assign(cue.archive, "RoomMdlFloor6x6"), "valid room archive name rejected");
    cue.model = cue.archive;
    require(!assets.enroll(cue) && opened.enroll(cue) == dynamic_bit && reader.at(0) == cue,
            "opening a room archive altered the scene asset registry");
    require(opened.enroll(cue) == dynamic_bit && reader.size() == 1, "duplicate archive open in one frame was queued");
    cue.item_id = 1720;
    require(opened.enroll(cue) == (dynamic_bit | 1) && reader.at(1) == cue,
            "reopening an archive on a later frame did not publish a fresh cue");
    cue.item_id = 0;
    require(!opened.enroll(cue) && assets.size() == 0, "untimed cue entered an asset registry");

    cue.item_id = 1724;
    Asset::assign(cue.archive, "TopsTexTopTshirtsHHellofr0");
    cue.model = cue.archive;
    require(loading_archive_priority(Asset::name(cue.archive)) == ArchiveLoadPriority::resident &&
            !assets.enroll(cue) && opened.enroll(cue) == (dynamic_bit | 2) && reader.size() == 3 && reader.at(2) == cue,
            "resident archive cue did not join the room archive channel");
    Asset::assign(cue.archive, "NpcNmlCat00");
    cue.model = cue.archive;
    require(!opened.enroll(cue), "an unrelated model entered the loading archive registry");
    Asset::assign(cue.archive, "ToolAnimation10300");
    cue.model = cue.archive;
    require(!opened.enroll(cue), "a game-only tool animation entered the loading archive registry");
    Asset::assign(cue.archive, "Layout_DIYRecipeIcon_FtrWashstandBowl");
    cue.model = cue.archive;
    require(loading_archive_priority(Asset::name(cue.archive)) == ArchiveLoadPriority::menu &&
            !assets.enroll(cue) && opened.enroll(cue) == (dynamic_bit | 3) && reader.at(3) == cue,
            "an opened menu icon did not reach the existing loading archive channel");
    Asset::assign(cue.archive, "UmbrellaVinyl0");
    cue.model = cue.archive;
    require(loading_archive_priority(Asset::name(cue.archive)) == ArchiveLoadPriority::resident &&
            !assets.enroll(cue) && opened.enroll(cue) == (dynamic_bit | 4) && reader.at(4) == cue,
            "an opened umbrella did not join the resident archive queue");
}

void check_paged_asset_registry(const std::wstring& name) {
    using namespace asset_channel;
    const auto key = name + L"-asset-pages";
    Registry reader(key, false);
    require(reader.size() == 0, "an unconnected registry exposed assets");
    Registry writer(key, true);
    rejects([&] { Registry second(key, true); }, "a second live registry publisher attached");
    Asset furniture;
    furniture.bone_count = 1;
    require(Asset::assign(furniture.archive, "FtrFixture") && Asset::assign(furniture.model, "FtrFixture"),
            "fixture name was rejected");
    for (uint32_t i = 0; i < 2 * page_capacity + 17; ++i) {
        furniture.body_digest = i + 1;
        require(writer.enroll(furniture) == (dynamic_bit | i), "asset registration failed at a page boundary");
        if (i >= page_capacity - 1 && i % page_capacity < 2) {
            require(reader.size() == i + 1 && reader.at(i) == furniture,
                    "the published count exposed an incomplete asset page");
        }
    }
    Registry late_reader(key, false);
    require(late_reader.at(2 * page_capacity + 16) == furniture && late_reader.at(0).body_digest == 1,
            "a late viewer failed to read paged and original assets");
    furniture.body_digest = page_capacity + 1;
    require(writer.enroll(furniture) == (dynamic_bit | page_capacity), "an asset on a later page lost its original ID");
    require(reader.size() == 2 * page_capacity + 17, "a repeated asset consumed a new ID");

    Asset face;
    face.kind = Kind::face;
    face.bone_count = 30;
    face.body_digest = 0x1234;
    face.fabric_digest = 0x5678;
    require(Asset::assign(face.archive, "PlayerBody") && Asset::assign(face.model, "mEye_5") &&
            Asset::assign(face.body, "PlayerEye16"), "fixture face name was rejected");
    const auto id = writer.enroll(face);
    require(id == (dynamic_bit | (2 * page_capacity + 17)), "a late expression failed to register");
    require(Asset::assign(face.body, "PlayerEyeBite00") && writer.enroll(face) == id,
            "a different search hint duplicated an expression on a later page");

    Asset crop;
    crop.kind = Kind::rooted_crop;
    crop.bone_count = 1;
    Asset::assign(crop.archive, "PltVgtPumpkin");
    Asset::assign(crop.model, "PltVgtPumpkin3Lv2");
    const auto crop_slot = reader.size();
    require(writer.enroll(crop) == (dynamic_bit | crop_slot) && reader.at(crop_slot) == crop,
            "the evaluated crop growth model did not reach the viewer");
    Asset::assign(crop.archive, "PltVgtCarrot");
    require(!writer.enroll(crop), "a crop model registered against the wrong archive");

    Asset particle;
    particle.kind = Kind::reaction_particle;
    particle.bone_count = 1;
    require(Asset::assign(particle.archive, "Park_Static"), "fixture particle archive was rejected");
    for (const auto model : {"Mnp_HappyFlowerLayered", "Mnp_HappyRippleWarped", "Mnp_HappySparkle"}) {
        require(Asset::assign(particle.model, model) && particle.valid(),
                "mapped Joy material was rejected before it could reach the viewer");
        particle.item_id = 2;
        require(!particle.valid(), "unknown mapped Joy material was accepted");
        particle.item_id = 0;
    }
    require(Asset::assign(particle.model, "Env_RainSplash"), "fixture rain splash name was rejected");
    const auto splash_slot = reader.size();
    require(writer.enroll(particle) == (dynamic_bit | splash_slot) && reader.at(splash_slot) == particle,
            "the producer and viewer did not share the rain splash registration");
    rejects([&] { (void)reader.at(reader.size()); }, "an unpublished asset resolved to a valid entry");
}

void check_legacy_asset_registry(const std::wstring& name) {
    using namespace asset_channel;
    const auto key = name + L"-asset-legacy";
    const auto mapping_key = win32_channel::prefix(key) + L".assets-v2";
    const win32_channel::Handle mapping(CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
                                                           sizeof(Shared), mapping_key.c_str()));
    require(mapping.get() != nullptr, "could not create a v2 registry fixture");
    auto* shared = static_cast<Shared*>(MapViewOfFile(mapping.get(), FILE_MAP_WRITE, 0, 0, sizeof(Shared)));
    require(shared != nullptr, "could not map a v2 registry fixture");
    Asset legacy;
    legacy.bone_count = 1;
    Asset::assign(legacy.archive, "FtrLegacy");
    Asset::assign(legacy.model, "FtrLegacy");
    shared->assets[0] = legacy;
    InterlockedExchange(&shared->count, 1);
    UnmapViewOfFile(shared);
    Registry reader(key, false);
    require(reader.size() == 1 && reader.at(0) == legacy, "the current viewer could not read a v2 producer");
}

void check_npc_face_mask(const std::wstring& name) {
    using namespace asset_channel;
    Registry registry(name, true);
    Asset face;
    face.kind = Kind::villager;
    face.bone_count = 34;
    face.item_id = 2;
    require(face.assign(face.archive, "NpcSpGstB") && face.assign(face.model, "NpcSpGstB"),
            "Wisp expression identifier was rejected");
    require(registry.enroll(face) == dynamic_bit, "Wisp neutral expression was rejected");
    face.fabric_digest = 0x20380;
    require(!registry.enroll(face), "Wisp accepted a Mix binding without an albedo binding");
    face.body_digest = 0x1d500;
    require(registry.enroll(face) == (dynamic_bit | 1u), "Wisp lost its independently observed Mix binding");
    face.fabric_digest = 0x20668;
    require(registry.enroll(face) == (dynamic_bit | 2u), "Wisp retained the asset ID when the Mix binding changed");
    face.item_id = 0;
    require(!registry.enroll(face), "Wisp's body back accepted a facial Mix binding");
}

void check_villager_mouth_bindings(const std::wstring& name) {
    using namespace asset_channel;
    const auto channel = name + L"-villager-mouth";
    Registry writer(channel, true);
    Registry reader(channel, false);
    Asset legacy;
    legacy.kind = Kind::villager;
    legacy.bone_count = 45;
    legacy.item_id = 3;
    require(Asset::assign(legacy.archive, "NpcNmlCat05") && Asset::assign(legacy.model, "NpcNmlCat05"),
            "ordinary villager identifier was rejected");
    require(writer.enroll(legacy) == dynamic_bit, "old ordinary neutral registration was rejected");
    legacy.body_digest = 0x1d500;
    require(writer.enroll(legacy) == (dynamic_bit | 1u) && !reader.at(1).villager_mouth_bindings(),
            "old ordinary albedo-only registration did not round trip");

    auto mouth = legacy;
    VillagerMouthBindings bindings{0x1d500, 0x20380, 0x26380};
    require(mouth.assign_villager_mouth_bindings(bindings) && writer.enroll(mouth) == (dynamic_bit | 2u) &&
            reader.at(2).villager_mouth_bindings() == bindings,
            "the three evaluated mouth bindings did not round trip");
    require(writer.enroll(mouth) == (dynamic_bit | 2u), "the same mouth bindings changed registration");
    bindings.normal += 8;
    require(mouth.assign_villager_mouth_bindings(bindings) && writer.enroll(mouth) == (dynamic_bit | 3u),
            "a different mouth normal reused a registration");
    bindings.mix += 8;
    require(mouth.assign_villager_mouth_bindings(bindings) && writer.enroll(mouth) == (dynamic_bit | 4u),
            "a different mouth Mix reused a registration");
    auto malformed = mouth;
    malformed.fabric_digest |= uint64_t{1} << 54;
    require(!writer.enroll(malformed), "reserved mouth binding bits were accepted");
    malformed.fabric_digest = mouth.fabric_digest & (VillagerMouthBindings::offset_limit - 1);
    require(!writer.enroll(malformed), "an incomplete mouth binding was accepted");
    malformed = mouth;
    malformed.body = {};
    require(!writer.enroll(malformed), "packed mouth bindings were accepted without the tag");
    malformed = mouth;
    Asset::assign(malformed.archive, "NpcSpGstB");
    Asset::assign(malformed.model, "NpcSpGstB");
    require(!writer.enroll(malformed), "Wisp accepted the ordinary mouth bindings");
    bindings.mix = VillagerMouthBindings::offset_limit;
    require(!mouth.assign_villager_mouth_bindings(bindings), "out-of-range mouth offset was assigned");
    bindings.mix = bindings.normal;
    require(!mouth.assign_villager_mouth_bindings(bindings), "one BRTI was assigned to two mouth slots");
}

void check_input(const std::wstring& name) {
    namespace input = viewer_input;
    input::Reader reader(name);
    {
        input::Writer writer(name);
        rejects([&] { input::Writer second(name); }, "second input writer attached");
        require(reader.sample() == 0, "initial pad state was held");
        require(!writer.key(VK_ESCAPE, true), "window close mapped to pad input");
        writer.key('W', true);
        writer.key(VK_SPACE, true);
        auto state = reader.sample();
        require((state & input::buttons) == 1 && input::axis(state, input::left_y) == 1, "input chord was lost");
        writer.key('S', true);
        require(input::axis(reader.sample(), input::left_y) == 0, "opposed stick keys did not cancel");
        writer.key('W', false);
        require(input::axis(reader.sample(), input::left_y) == -1, "stick release lost the other key");
        writer.clear();
        require(reader.sample() == 0, "pad stayed held after reset");
        writer.key('W', true);
    }
    require(reader.sample() == 0, "pad stayed held after writer close");
    input::Writer replacement(name);
    replacement.key('I', true);
    require(input::axis(reader.sample(), input::right_y) == 1, "replacement input writer was ignored");
}

void check_status(const std::wstring& name) {
    using scene_status::Phase;
    scene_status::Reader reader(name);
    require(reader.sample().phase == Phase::waiting, "missing source had an active scene status");
    {
        scene_status::Writer writer(name);
        rejects([&] { scene_status::Writer second(name); }, "second status writer attached");
        writer.update(1400, 0);
        require(reader.sample().phase == Phase::starting, "source startup status was lost");
        writer.update(1400, 0, 1400);
        const auto title = reader.sample();
        require(title.phase == Phase::title && title.frame == 1400, "ready title status was lost");
        writer.update(1403, 0, 1400);
        require(reader.sample().phase == Phase::title, "short title observation gap opened a transition");
        writer.update(1404, 0, 1400);
        require(reader.sample().phase == Phase::loading && reader.sample().frame == 1404,
                "title dismissal did not open a loading transition");
        writer.update(1405, 1405, 1405);
        require(reader.sample().phase == Phase::title, "a live backdrop displaced the title prompt");
        writer.update(1410, 1410, 1405);
        require(reader.sample().phase == Phase::gameplay, "first available scene was ignored");
        writer.update(1413, 1410);
        require(reader.sample().phase == Phase::gameplay, "short publication gap opened a transition");
        writer.update(1414, 1410);
        const auto loading = reader.sample();
        require(loading.phase == Phase::loading && loading.frame == 1414, "sustained gap did not open a transition");
        writer.update(1418, 1410, 0, 1418);
        const auto saved = reader.sample();
        require(saved.phase == Phase::saved && saved.frame == 1418, "save completion was lost during the scene gap");
        writer.update(1420, 1420);
        require(reader.sample().phase == Phase::gameplay, "resumed scene did not close the transition");
    }
    require(reader.sample().phase == Phase::waiting, "closed source left stale status");
}
}

int main() try {
    const auto name = L"test-" + std::to_wstring(GetCurrentProcessId());
    check_furnishing_visibility();
    check_island_layout(name);
    check_album_capture(name);
    check_design(name);
    check_face_archive_hint(name);
    check_room_archive_registry(name);
    check_paged_asset_registry(name);
    check_legacy_asset_registry(name);
    check_npc_face_mask(name);
    check_villager_mouth_bindings(name);
    check_input(name);
    check_status(name);
    require(_wputenv_s(L"NX_NATIVE_SCENE_LIVE_LIBRARY", L"") == 0 &&
            _wputenv_s(L"NX_NATIVE_SCENE_CHANNEL", name.c_str()) == 0 &&
            _wputenv_s(L"NX_NATIVE_TERRAIN_FRAME", L"1400") == 0 &&
            _wputenv_s(L"NX_NATIVE_SCENE_LIVE_FRAMES", L"3") == 0, "external test configuration failed");
    const auto publication = native_capture::live::frame_window();
    require(publication.first == 1400 && publication.last == 1402, "publication depended on an in-player renderer DLL");
    rejects([] { SceneChannelReader invalid(L"Global\\arbitrary", digest); }, "unscoped name accepted");
    SceneChannelReader receiver(name, digest);
    TypedSceneFrame decoded{};
    require(!receiver.next(decoded).frame, "missing publisher supplied a frame");
    SceneChannelWriter sender(name);
    rejects([&] { SceneChannelWriter second(name); }, "second publisher attached");
    require(!receiver.next(decoded).frame, "empty publisher supplied a frame");

    TypedSceneFrame scene{};
    scene.width = 1280;
    scene.height = 720;
    scene.camera[0] = 0.25f;
    scene.instances.push_back({});
    scene.id = 1400;
    require(sender.publish(scene, digest), "first publish was lost");
    require(receiver.notification() && WaitForSingleObject(receiver.notification(), 0) == WAIT_OBJECT_0,
            "frame publication did not signal the waiting viewer");
    SceneChannelReader wrong_catalog(name, wrong);
    rejects([&] { wrong_catalog.next(decoded); }, "foreign catalog was accepted");
    const auto first = receiver.next(decoded);
    require(receiver.transport_version() == 2 && first.frame && !first.closed &&
            decoded.id == 1400 && decoded.camera[0] == 0.25f &&
            decoded.instances.size() == 1, "first typed frame mismatched");
    require(!receiver.next(decoded).frame, "same frame delivered twice");
    rejects([&] { sender.publish(scene, digest); }, "repeated source ID was accepted");

    scene.id = 1401;
    require(sender.publish(scene, digest), "second publish was lost");
    scene.id = 1402;
    scene.camera[0] = 0.5f;
    require(sender.publish(scene, digest), "third publish was lost");
    const auto caught_up = receiver.next(decoded);
    require(caught_up.frame && caught_up.recovered && !caught_up.closed && decoded.id == 1401 &&
            decoded.camera[0] == 0.25f, "consecutive predecessor was lost to a newer publication");
    const auto recent = receiver.next(decoded);
    require(recent.frame && !recent.recovered && decoded.id == 1402 && decoded.camera[0] == .5f,
            "recovering the predecessor lost the latest frame");

    // Hold the current slot as if a reader were suspended while copying it.
    using scene_channel::Handle;
    const auto key = scene_channel::prefix(name);
    Handle map(OpenFileMappingW(FILE_MAP_WRITE, FALSE, (key + L".map").c_str()));
    require(map.get() != nullptr, "could not open test publication");
    scene_channel::View shared(MapViewOfFile(map.get(), FILE_MAP_WRITE, 0, 0, sizeof(scene_channel::SharedFrames)));
    require(shared.get() != nullptr, "could not view test publication");
    const auto slot = scene_channel::latest_slot(scene_channel::published(shared.as<scene_channel::SharedFrames>()));
    Handle locked(CreateEventW(nullptr, TRUE, FALSE, nullptr)), resume(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    require(locked.get() && resume.get(), "could not open test slot events");
    std::jthread stalled([&] {
        Handle mutex(OpenMutexW(SYNCHRONIZE | MUTEX_MODIFY_STATE, FALSE, scene_channel::slot_key(key, slot).c_str()));
        if (!mutex.get()) return;
        const scene_channel::Lock lock(mutex.get(), 500);
        if (!lock) return;
        SetEvent(locked.get());
        WaitForSingleObject(resume.get(), 3000);
    });
    require(WaitForSingleObject(locked.get(), 500) == WAIT_OBJECT_0, "test reader did not lock the slot");
    for (uint64_t id = 1403; id <= 1405; ++id) {
        scene.id = id;
        require(sender.publish(scene, digest), "stalled reader blocked a publication");
    }
    SetEvent(resume.get());
    stalled.join();
    const auto jumped = receiver.next(decoded);
    require(jumped.frame && !jumped.recovered && decoded.id == 1405, "reader drained stale backlog");

    scene.id = 1406;
    require(sender.publish(scene, digest), "penultimate frame was lost");
    scene.id = 1407;
    require(sender.publish(scene, digest), "final frame was lost");
    sender.finish();
    require(WaitForSingleObject(receiver.notification(), 0) == WAIT_OBJECT_0,
            "channel completion did not signal the waiting viewer");
    require(receiver.completed(), "completion polling missed the publisher's final state");
    const auto last = receiver.next(decoded);
    require(last.frame && last.closed && !last.recovered && decoded.id == 1407 && decoded.camera[0] == 0.5f,
            "latest or end-of-stream marker was lost");
    const auto done = receiver.next(decoded);
    require(!done.frame && done.closed, "closed publisher replayed its last frame");
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
