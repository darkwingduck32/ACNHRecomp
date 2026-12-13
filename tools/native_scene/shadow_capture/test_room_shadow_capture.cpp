#include "room_shadow_capture.h"

#include <cstring>
#include <fstream>
#include <iostream>
#include <map>
#include <stdexcept>

using namespace native_scene;

namespace {

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

struct SourceRow {
    uint64_t kind, frame, site, caller, object, related;
    std::array<uint32_t, 32> words;
    std::array<char, 80> names;
};
static_assert(sizeof(SourceRow) == 256);

struct StockRow {
    std::array<uint64_t, 16> ids;
    std::array<uint32_t, 40> draw;
    std::array<char, 32> shaders;
    std::array<uint32_t, 64> camera;
    std::array<uint32_t, 96> model_banks;
};
static_assert(sizeof(StockRow) == 960);

template<class Row, class Visit>
void read_rows(const char* path, Visit visit) {
    std::ifstream input(path, std::ios::binary);
    require(bool(input), "Could not open the original room shadow witness");
    Row row{};
    while (input.read(reinterpret_cast<char*>(&row), sizeof row)) visit(row);
    require(input.eof() && !input.gcount(), "Incomplete room shadow witness row");
}

std::array<float, 28> camera_words(const RoomShadowCamera& camera) {
    std::array<float, 28> result{};
    std::copy(camera.view.begin(), camera.view.end(), result.begin());
    std::copy(camera.projection.begin(), camera.projection.end(), result.begin() + camera.view.size());
    return result;
}

void exercise_resets(const RoomShadowCamera& camera) {
    RoomShadowCapture feed;
    const auto direction = RoomShadowDirection{camera.light_direction, camera.light_index};
    const auto words = camera_words(camera);
    feed.observe_light(1, direction);
    feed.observe_camera(1, words);
    require(!feed.finish_primary(2), "A new frame borrowed the previous room camera");
    require(!feed.finish_primary(1), "A late primary pass reopened a prior frame");
    feed.observe_light(2, direction);
    feed.observe_camera(2, words);
    require(!feed.finish_primary(2), "Late author callbacks modified a sealed frame");

    feed.observe_camera(3, words);
    feed.observe_light(3, direction);
    require(!feed.finish_primary(3), "An out-of-order light sample validated a frame");

    feed.observe_light(4, direction);
    auto alternate = words;
    alternate[15] += 1.0f;
    feed.observe_camera(4, words);
    feed.observe_camera(4, alternate);
    require(!feed.finish_primary(4), "Two conflicting active cameras were admitted");

    feed.observe_light(5, direction);
    feed.observe_camera(5, std::nullopt);
    require(!feed.finish_primary(5), "An unreadable camera was admitted");

    feed.observe_light(6, direction);
    feed.observe_camera(6, words);
    feed.reset();
    require(!feed.finish_primary(6), "A reset kept data from the previous scene");

    feed.observe_light(7, direction);
    feed.observe_camera(7, words);
    feed.observe_camera(6, alternate);
    const auto clean = feed.finish_primary(7);
    require(clean && valid_room_shadow_camera(*clean, 7), "A valid current camera did not survive a stale callback");
    require(!valid_room_shadow_camera(*clean, 8), "Typed validation accepted the wrong source frame");
    require(!feed.finish_primary(7), "The typed camera was published twice");
    auto wrong_direction = direction.direction;
    wrong_direction[0] += 0.1f;
    require(!room_shadow_matches_direction(*clean, wrong_direction), "The room light comparison accepted a stale direction");
}

void check_fixture(const char* source_file, const char* stock_file) {
    RoomShadowCapture feed;
    std::map<uint64_t, RoomShadowCamera> frames;
    read_rows<SourceRow>(source_file, [&](const SourceRow& row) {
        if (row.kind == 1 && row.site == 0x39cd0fc && row.caller == 0x39ce504) {
            std::array<float, 28> data{};
            std::memcpy(data.data(), row.words.data(), sizeof data);
            feed.observe_camera(row.frame, data);
        } else if (row.kind == 2 && row.site == 0x39af5e0) {
            RoomShadowDirection data;
            std::memcpy(data.direction.data(), row.words.data(), sizeof data.direction);
            data.index = row.words[3];
            feed.observe_light(row.frame, data);
        } else if (row.kind == 3 && row.site == 0x39052e0 && row.caller == 0x386d430 && row.words[0] == 0) {
            const auto typed = feed.finish_primary(row.frame);
            require(typed.has_value(), "Evaluated room camera was unavailable at primary publication");
            constexpr std::array room_direction{-0.771786213f, -0.63588202f, 0.000212870713f};
            require(room_shadow_matches_direction(*typed, room_direction), "Evaluated camera disagrees with the typed room light");
            const auto bytes = std::bit_cast<std::array<unsigned char, sizeof(RoomShadowCamera)>>(*typed);
            auto decoded = std::bit_cast<RoomShadowCamera>(bytes);
            require(valid_room_shadow_camera(decoded, row.frame), "Decoded typed room camera failed validation");
            require(frames.emplace(row.frame, decoded).second, "The source camera was duplicated in the stream");
        }
    });

    std::map<uint64_t, size_t> joined;
    read_rows<StockRow>(stock_file, [&](const StockRow& row) {
        require(row.ids[0] >= 1882 && row.ids[0] <= 1885, "Unexpected stock replay frame");
        require(row.draw[0] == 1536 && row.draw[1] == 1536 && row.draw[2] == 0x32 && row.draw[21] >= 44,
                "Expected the indoor D16 caster pass camera");
        const auto typed = frames.find(row.ids[0] - 1);
        require(typed != frames.end(), "A replay frame has no matching prior-frame source camera");
        const auto& camera = typed->second;
        require(std::memcmp(row.camera.data(), camera.view.data(), sizeof camera.view) == 0 &&
                std::memcmp(row.camera.data() + 28, camera.projection.data(), sizeof camera.projection) == 0,
                "The source camera differs from the depth draw camera");
        ++joined[row.ids[0]];
    });
    require(joined.size() == 4, "Expected four stock room shadow frames");
    for (const auto& [frame, count] : joined) {
        require(count == 79, "Unexpected stock caster population");
        std::cout << "source " << frame - 1 << " matched all " << count << " shadow draws in replay " << frame << '\n';
    }
    exercise_resets(frames.at(1883));
}

}  // namespace

int main(int argc, char** argv) {
    try {
        require(argc == 3, "Usage: test_room_shadow_capture source.bin stock-casters.bin");
        check_fixture(argv[1], argv[2]);
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
