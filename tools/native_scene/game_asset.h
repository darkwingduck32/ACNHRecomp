#pragma once

#include "snapshot.h"

#include <filesystem>
#include <memory>
#include <string_view>

namespace native_scene {

// Reads original game archives. Each immutable archive can serve multiple
// concurrent requests for sections of the same model.
class GameAssetArchive {
public:
    GameAssetArchive(const std::filesystem::path& romfs, std::string_view archive);

    Mesh mesh(std::string_view model, std::string_view shape, bool texcoords) const;
    std::optional<Scene> room_surface(std::string_view model, uint32_t shape, std::string_view finish,
                                      const std::filesystem::path& romfs) const;
    std::optional<Scene> rigid_furniture(std::string_view model, std::string_view body, std::string_view fabric,
                                        const std::filesystem::path& romfs) const;

private:
    std::optional<Texture> texture(std::string_view name) const;
    struct Archive;
    std::shared_ptr<const Archive> archive_;
};

}  // namespace native_scene
