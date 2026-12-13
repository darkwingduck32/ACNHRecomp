#include "room_probe_illuminance_source.h"
#include "../model_capture/room_cube_camera_source.h"

#include <bit>
#include <cstring>
#include <iostream>
#include <stdexcept>

using namespace native_scene;

namespace {

struct Memory {
    std::array<std::byte, 0x6000> bytes{};

    bool read(void* value, uint64_t address, size_t size) const {
        if (address > bytes.size() || size > bytes.size() - address) return false;
        std::memcpy(value, bytes.data() + address, size);
        return true;
    }

    template<class T>
    void put(uint64_t address, T value) { std::memcpy(bytes.data() + address, &value, sizeof(value)); }

    template<class T>
    void property(uint64_t record, uint64_t table, uint64_t getter, T value) {
        put(record, table);
        put(table + 0xf0, getter);
        put(record + 0x24, value);
    }
};

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

constexpr uint64_t frame = 1880, base = 0x4000000000, owner = 0x1000, manager = 0x2000, target = 0x900;
using Words = std::array<uint32_t, 7>;
// Bit pattern from the evaluated F1880 generation, joined independently to stock F1882.
constexpr std::array<Words, 4> authored{{
    {0x80000000, 0xbf800000, 0xb4a8885a, 0x3f800000, 0x3da84f3a, 0x3dd865dd, 0x3df07130},
    {0xbf0d5a07, 0xbdc86e89, 0xbf53f657, 0x3f467d07, 0x3d195d43, 0x3d0de130, 0x3cedd211},
    {0x80000000, 0xbf800000, 0xb4a8885a, 0x3f9003c6, 0x40241792, 0x3fa41792, 0x3f03460f},
    {0xbf7af3e7, 0xbd3b4def, 0xbe44d790, 0x3f33515e, 0x00000000, 0x00000000, 0x00000000},
}};

Memory fixture() {
    Memory memory;
    memory.put(owner + 0x280, uint64_t{0x2300});
    memory.put(0x2308, manager);
    memory.put(owner + 0x2a8, target);
    memory.put(owner + 0x684, uint32_t{6});
    memory.put(target + 0x30, uint16_t{512});
    memory.put(target + 0x32, uint16_t{256});
    memory.put(manager + 0x1f8, uint32_t{5});
    memory.put(manager + 0x200, uint64_t{0x2400});
    for (size_t slot = 0; slot < 5; ++slot) {
        const uint64_t object = 0x3000 + 0x280 * slot;
        memory.put(0x2400 + 8 * slot, object);
        memory.property(object + 0x158, 0x100, base + 0x628568, uint8_t(slot < authored.size()));
        if (slot == authored.size()) continue;
        const auto lobe = std::bit_cast<ParkProbeLobe>(authored[slot]);
        memory.property(object + 0x230, 0x100, base + 0x628568, uint8_t(slot < 3));
        memory.property(object + 0x188, 0x200, base + 0x5ffa88, lobe.light_travel);
        memory.property(object + 0x200, 0x300, base + 0x60cba4, lobe.roughness);
        memory.property(object + 0x1c0, 0x400, base + 0x648840, lobe.color);
    }
    return memory;
}

void test_cube_camera() {
    Memory memory;
    constexpr uint64_t owner = 0x100, views = 0x1000, raster = 0x2400, block = views + 0x410;
    constexpr std::array<float, 12> view{1, 0, 0, -160, 0, 0, -1, 160, 0, 1, 0, -8};
    memory.put(owner + 0x10, uint32_t{2});
    memory.put(owner + 0x18, views);
    memory.put(block, view);
    memory.put(raster + 0x98, std::array{1.f, 10000.f});
    const auto read = [&](void* value, uint64_t address, size_t size) { return memory.read(value, address, size); };
    uint64_t selected{};
    const auto camera = read_room_cube_camera(read, owner, 1, raster, &selected);
    require(camera && selected == block && camera->view == view && camera->eye() == std::array{160.f, 8.f, 160.f},
            "Wrong original room cube view or eye");
    const auto clip = camera->clip_from_world();
    require(clip[0] == std::array{1.f, 0.f, 0.f, -160.f} &&
                clip[1] == std::array{0.f, 0.f, 1.f, -160.f} &&
                clip[3] == std::array{0.f, -1.f, 0.f, 8.f},
            "Unexpected room cube clip orientation");
    require(!read_room_cube_camera(read, owner, 2, raster), "An absent room cube view was admitted");
    memory.put(raster + 0x98, std::array{10.f, 1.f});
    require(!read_room_cube_camera(read, owner, 1, raster), "A reversed probe depth range was admitted");
}

void test() {
    auto memory = fixture();
    const auto read = [&](void* value, uint64_t address, size_t size) { return memory.read(value, address, size); };
    const auto generation = read_room_probe_illuminance_generation(read, frame, base, owner, manager);
    require(generation && generation->source_frame == frame && generation->owner == owner && generation->target == target,
            "Missing original room probe generation identity");
    const auto& lobes = generation->lobes;
    require(lobes.base.size() == 1 && lobes.diffuse.size() == 3, "Wrong base or diffuse lobe count");
    require(std::bit_cast<Words>(lobes.base[0]) == authored.back(), "The source altered a base lobe word");
    for (size_t slot = 0; slot < lobes.diffuse.size(); ++slot)
        require(std::bit_cast<Words>(lobes.diffuse[slot]) == authored[slot], "The source altered a diffuse lobe word");

    RoomProbeIlluminanceLatch latch;
    constexpr std::array<uint64_t, 6> faces{1874, 1875, 1876, 1877, 1878, 1879};
    latch.observe(*generation);
    require(latch.for_faces(frame, 1874, faces, owner) == generation, "Six faces did not join their original lobe generation");
    require(!latch.for_faces(frame - 1, 1874, faces), "A lobe generation was visible before it happened");
    require(!latch.for_faces(frame, 1875, faces), "A new room borrowed the preceding room's cube faces");
    require(!latch.for_faces(frame, 1874, faces, owner + 1), "A different probe owner borrowed the lobe generation");
    auto skip_face = faces;
    ++skip_face[2];
    require(!latch.for_faces(frame, 1874, skip_face), "An incomplete camera cycle borrowed the lobe generation");

    auto competing = *generation;
    ++competing.owner;
    latch.observe(competing);
    latch.observe(*generation);
    require(!latch.for_faces(frame, 1874, faces), "Conflicting probes at a generation frame were admitted");
    latch.reset();
    latch.observe(*generation);
    require(latch.for_faces(frame, 1874, faces).has_value(), "A new source could not start after reset");
    latch.reset();
    require(!latch.for_faces(frame, 1874, faces), "Reset retained old room illuminance");

    memory.put(0x200 + 0xf0, base + 1);
    require(!read_room_probe_illuminance_generation(read, frame, base, owner, manager), "An unverified property getter was admitted");
    require(!read_room_probe_illuminance_generation(read, frame, base, owner, manager + 1), "A detached manager was admitted");
}

}  // namespace

int main() try {
    test_cube_camera();
    test();
    std::cout << "Matched all 28 stock lobe words and verified the six-face generation latch\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
