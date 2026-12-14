#include "snapshot.h"

#include <iostream>
#include <stdexcept>
#include <string_view>

int main(int argc, char** argv) {
    if (argc != 3) return 2;
    const std::string_view expected(argv[2]);
    try {
        const auto scene = native_scene::load_snapshot(argv[1]);
        if (expected != "ok" || scene.width != 320 || scene.height != 240 ||
            scene.meshes.size() != 1 || scene.instances.size() != 1 ||
            scene.meshes[0].indices != std::vector<uint32_t>{0, 1, 2} ||
            scene.instances[0].model[3] != 0.125f || scene.instances[0].model[11] != 0.5f) {
            std::cerr << "unexpected snapshot result\n";
            return 1;
        }
    } catch (const std::runtime_error& error) {
        if (expected == "ok" || std::string_view(error.what()).find(expected) == std::string_view::npos) {
            std::cerr << error.what() << '\n';
            return 1;
        }
    }
}
