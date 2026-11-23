#include "nvn_pool_textures.h"

int main() {
    nx::nvn::PoolTextures index;
    index.insert(3, 41);
    index.insert(3, 41);
    index.insert(5, 41);
    index.insert(5, 9);
    index.insert(8, 9);
    // A reinitialized guest may be present in two pools. A replacement can
    // already be registered in one of them.
    index.remove(41, 9);
    if (index.pools().size() != 3) return 1;
    for (const auto& [pool, textures] : index.pools())
        if (textures != std::set<uint64_t>{9}) return 2;
    index.remove(9, 9);
    index.remove(41);
    index.insert(5, 2);
    index.remove(9);
    if (index.pools().size() != 1 || index.pools().at(5) != std::set<uint64_t>{2}) return 3;
    index.remove(2);
    return index.pools().empty() ? 0 : 4;
}
