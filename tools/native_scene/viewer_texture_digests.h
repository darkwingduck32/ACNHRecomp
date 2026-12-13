#pragma once

#include "render.h"
#include "windows_catalog.h"

namespace native_scene {

inline std::vector<StreamedTextureDigest> digest_streamed_textures(std::span<Texture> textures) {
    std::vector<StreamedTextureDigest> digests;
    digests.reserve(textures.size());
    for (auto& texture : textures) {
        catalog_digest::Sha256 digest;
        digest.update(texture.rgba);
        for (auto& level : texture.lower_mips) digest.update(level);
        digests.push_back(digest.finish());
    }
    return digests;
}

}
