#include "snapshot.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <fstream>
#include <stdexcept>
#include <string>
#include <string_view>

namespace native_scene {
namespace {

constexpr uint64_t max_file_bytes = 512ull << 20;
constexpr uint64_t max_pixels = 16ull << 20;
constexpr uint32_t max_dimension = 8192;
constexpr uint32_t max_meshes = 4096;
constexpr uint32_t max_instances = 1 << 20;
constexpr uint32_t max_vertices = 1 << 22;
constexpr uint32_t max_indices = 1 << 24;
static_assert(std::endian::native == std::endian::little);
static_assert(sizeof(float) == 4 && sizeof(std::array<float, 2>) == 8 && sizeof(std::array<float, 3>) == 12);

[[noreturn]] void invalid(std::string_view cause) {
    throw std::runtime_error("invalid snapshot: " + std::string(cause));
}

class SnapshotReader {
public:
    explicit SnapshotReader(const std::filesystem::path& path) : file_(path, std::ios::binary | std::ios::ate) {
        if (!file_) invalid("cannot open file");
        const auto size = file_.tellg();
        if (size < 0 || static_cast<uint64_t>(size) > max_file_bytes) invalid("file size");
        left_ = static_cast<uint64_t>(size);
        file_.seekg(0);
    }

    void require(uint64_t bytes) const {
        if (bytes > left_) invalid("truncated file");
    }

    template<class T>
    void read(T* data, size_t count = 1) {
        const size_t bytes = count * sizeof(T);
        require(bytes);
        if (!file_.read(reinterpret_cast<char*>(data), static_cast<std::streamsize>(bytes))) invalid("truncated file");
        left_ -= bytes;
    }

    template<class T>
    T read() {
        T value;
        read(&value);
        return value;
    }

    bool empty() const { return left_ == 0; }

private:
    std::ifstream file_;
    uint64_t left_ = 0;
};

template<size_t N>
bool finite(const std::array<float, N>& values) {
    return std::ranges::all_of(values, [](float value) { return std::isfinite(value); });
}

bool valid_extent(uint32_t width, uint32_t height) {
    return width > 0 && height > 0 && width <= max_dimension && height <= max_dimension &&
           uint64_t{width} * height <= max_pixels;
}

}  // namespace

Scene load_snapshot(const std::filesystem::path& path) {
    SnapshotReader input(path);
    const auto version = input.read<std::array<char, 4>>();
    const bool has_coverage = version == std::array{'N', 'X', 'S', 'C'};
    const bool has_alpha_blend = has_coverage || version == std::array{'N', 'X', 'S', 'B'};
    const bool has_water = has_alpha_blend || version == std::array{'N', 'X', 'S', 'A'};
    const bool has_normals = has_water || version == std::array{'N', 'X', 'S', '9'};
    const bool has_foliage = has_normals || version == std::array{'N', 'X', 'S', '8'};
    const bool has_sprites = has_foliage || version == std::array{'N', 'X', 'S', '7'};
    const bool material_format = has_sprites || version == std::array{'N', 'X', 'S', '6'};
    const bool has_pose_fields = material_format || version == std::array{'N', 'X', 'S', '5'};
    const bool has_mask_fields = has_pose_fields || version == std::array{'N', 'X', 'S', '4'};
    const bool drum_format = version == std::array{'N', 'X', 'S', '3'};
    const bool textured = version == std::array{'N', 'X', 'S', '2'};
    const bool has_table = textured || drum_format || has_mask_fields;
    if (!has_table && version != std::array{'N', 'X', 'S', '1'}) invalid("format version");
    Scene scene;
    scene.width = input.read<uint32_t>();
    scene.height = input.read<uint32_t>();
    if (!valid_extent(scene.width, scene.height)) invalid("image dimensions");
    const auto mesh_count = input.read<uint32_t>();
    const auto instance_count = input.read<uint32_t>();
    if (mesh_count == 0 || mesh_count > max_meshes || instance_count == 0 || instance_count > max_instances)
        invalid("scene counts");
    scene.view_projection = input.read<std::array<float, 16>>();
    if (!finite(scene.view_projection)) invalid("view projection");
    const uint32_t flags = has_mask_fields ? input.read<uint32_t>() : 0;
    if (flags & ~(has_normals ? 7u : material_format ? 3u : 1u)) invalid("format flags");
    if (drum_format || (flags & 1u)) {
        auto& params = scene.drum.emplace();
        params.wave = input.read<std::array<float, 4>>();
        params.drum = input.read<std::array<float, 4>>();
        if (!finite(params.wave) || !finite(params.drum) || params.drum[3] <= 0 ||
            (params.drum[2] != 0 && params.drum[0] == 0)) invalid("Drum parameters");
    }
    if (flags & 2u) {
        auto& grass = scene.grass.emplace();
        grass.project_u = input.read<std::array<float, 4>>();
        grass.project_v = input.read<std::array<float, 4>>();
        grass.uv0 = input.read<std::array<float, 4>>();
        grass.uv1 = input.read<std::array<float, 4>>();
        grass.season = input.read<float>();
        if (!finite(grass.project_u) || !finite(grass.project_v) || !finite(grass.uv0) || !finite(grass.uv1) ||
            !(grass.season >= 0 && grass.season <= 1)) invalid("grass parameters");
    }
    if (flags & 4u) {
        if (!scene.grass) invalid("grass edge without grass parameters");
        auto& edge = scene.grass_edge.emplace();
        edge.texture = input.read<uint32_t>();
        edge.eye = input.read<std::array<float, 3>>();
        edge.ratio = input.read<float>();
        if (!finite(edge.eye) || !(edge.ratio >= 0 && edge.ratio <= 1)) invalid("grass edge parameters");
    }
    const uint64_t instance_bytes = uint64_t{instance_count} * (has_foliage ? 76 : (has_pose_fields ? 72 : 68));
    const uint64_t mesh_header_bytes = has_normals ? 44 : has_foliage ? 40 : material_format ? 28 : (has_pose_fields ? 20 :
                                                               (has_mask_fields ? 16 : (has_table ? 12 : 8)));
    const uint64_t minimum_mesh_and_instance_bytes = mesh_count * mesh_header_bytes + instance_bytes;
    input.require(minimum_mesh_and_instance_bytes);
    if (has_table) {
        const auto texture_count = input.read<uint32_t>();
        if (((textured || has_mask_fields) && !has_water && texture_count == 0) || texture_count > max_snapshot_textures)
            invalid("texture count");
        const uint64_t header_bytes = material_format ? 12 : 8;
        input.require(uint64_t{texture_count} * header_bytes + minimum_mesh_and_instance_bytes);
        scene.textures.reserve(texture_count);
        for (uint32_t i = 0; i < texture_count; ++i) {
            const auto width = input.read<uint32_t>();
            const auto height = input.read<uint32_t>();
            const auto sampler_flags = material_format ? input.read<uint32_t>() : 0;
            if ((sampler_flags & ~(has_normals ? 15u : has_foliage ? 7u : 3u)) ||
                ((sampler_flags & 4u) && !(sampler_flags & 2u)) || ((sampler_flags & 8u) && (sampler_flags & 1u)))
                invalid("texture format or sampler flags");
            if (!valid_extent(width, height)) invalid("texture dimensions");
            Texture description{width, height, {}, bool(sampler_flags & 1), bool(sampler_flags & 2),
                                bool(sampler_flags & 4), bool(sampler_flags & 8)};
            const auto bytes = texture_payload_bytes(description);
            input.require(bytes + uint64_t{texture_count - i - 1} * header_bytes + minimum_mesh_and_instance_bytes);
            Texture& texture = scene.textures.emplace_back(std::move(description));
            texture.rgba.resize(static_cast<size_t>(bytes));
            input.read(texture.rgba.data(), texture.rgba.size());
        }
    }
    if (has_pose_fields) {
        const auto matrix_count = input.read<uint32_t>();
        if (matrix_count > max_bone_matrices) invalid("bone palette size");
        input.require(uint64_t{matrix_count} * sizeof(BoneMatrix) + minimum_mesh_and_instance_bytes);
        scene.bone_palette.resize(matrix_count);
        if (matrix_count) input.read(scene.bone_palette.data(), matrix_count);
        if (!std::ranges::all_of(scene.bone_palette, finite<12>)) invalid("nonfinite bone matrix");
    }
    scene.meshes.reserve(mesh_count);
    for (uint32_t i = 0; i < mesh_count; ++i) {
        const auto vertex_count = input.read<uint32_t>();
        const auto index_count = input.read<uint32_t>();
        const auto material_slot = has_table ? input.read<uint32_t>() : 0;
        const float cutoff = has_mask_fields ? input.read<float>() : -1.0f;
        const auto joint_count = has_pose_fields ? input.read<uint32_t>() : 0;
        const auto mix = material_format ? input.read<uint32_t>() : 0;
        const auto gradient = material_format ? input.read<uint32_t>() : 0;
        const auto gray = has_foliage ? input.read<uint32_t>() : 0;
        const auto foliage_gradient = has_foliage ? input.read<uint32_t>() : 0;
        const auto opacity = has_foliage ? input.read<uint32_t>() : 0;
        const auto normal_slot = has_normals ? input.read<uint32_t>() : 0;
        const bool foliage = gray || foliage_gradient || opacity;
        if (vertex_count == 0 || vertex_count > max_vertices || index_count == 0 || index_count > max_indices ||
            index_count % 3) invalid("geometry counts");
        if (material_slot > scene.textures.size() || (material_slot && scene.textures[material_slot - 1].bc5_signed))
            invalid("mesh texture reference");
        if (cutoff != -1.0f && (!(cutoff >= 0.0f && cutoff <= 1.0f) || !(material_slot || foliage)))
            invalid("alpha cutoff");
        if (joint_count > 256 || (joint_count && !material_slot)) invalid("mesh skin layout");
        const uint64_t vertex_bytes = uint64_t{vertex_count} * (((material_slot || foliage) ? 20 : 12) +
                                                               (joint_count ? sizeof(SkinInfluence) : 0));
        input.require(vertex_bytes + uint64_t{index_count} * 4 +
                      (mesh_count - i - 1) * mesh_header_bytes + instance_bytes);
        Mesh& mesh = scene.meshes.emplace_back();
        if (foliage) {
            const std::optional<uint32_t> mask = opacity ? std::optional<uint32_t>{opacity - 1} : std::nullopt;
            if (!gray || !foliage_gradient || material_slot || joint_count || mix || gradient || normal_slot ||
                bool(mask) != (cutoff >= 0) || !valid_foliage_textures({gray - 1, foliage_gradient - 1, mask}, scene.textures))
                invalid("foliage texture slots or mesh layout");
            mesh.foliage = FoliageTextures{gray - 1, foliage_gradient - 1, mask};
        }
        if (mix || gradient || normal_slot) {
            const auto normal = normal_slot ? std::optional<uint32_t>{normal_slot - 1} : std::nullopt;
            if (!mix || !gradient || material_slot || joint_count ||
                !valid_grass_textures({mix - 1, gradient - 1, normal}, scene.textures))
                invalid("grass texture slots or mesh layout");
            mesh.grass = GrassTextures{mix - 1, gradient - 1, normal};
        }
        if (cutoff >= 0.0f)
            mesh.alpha_cutoff = cutoff;
        mesh.positions.resize(vertex_count);
        mesh.indices.resize(index_count);
        input.read(mesh.positions.data(), mesh.positions.size());
        input.read(mesh.indices.data(), mesh.indices.size());
        if (!std::ranges::all_of(mesh.positions, finite<3>)) invalid("nonfinite position");
        if (std::ranges::any_of(mesh.indices, [vertex_count](uint32_t index) { return index >= vertex_count; }))
            invalid("triangle index");
        if (material_slot || foliage) {
            if (material_slot) mesh.texture = material_slot - 1;
            mesh.texcoords.resize(vertex_count);
            input.read(mesh.texcoords.data(), mesh.texcoords.size());
            if (!std::ranges::all_of(mesh.texcoords, finite<2>)) invalid("nonfinite texture coordinate");
        }
        if (joint_count) {
            mesh.joint_count = joint_count;
            mesh.skin.resize(vertex_count);
            input.read(mesh.skin.data(), mesh.skin.size());
            if (!std::ranges::all_of(mesh.skin, [joint_count](const SkinInfluence& vertex) {
                    return valid_influence(vertex, joint_count);
                })) invalid("skin joint index or weights");
        }
    }
    if (scene.grass && !std::ranges::any_of(scene.meshes, [](const Mesh& mesh) { return mesh.grass.has_value(); }))
        invalid("grass parameters without a ground material");
    if (scene.grass_edge) {
        const auto slot = scene.grass_edge->texture;
        if (slot >= scene.textures.size() || !scene.textures[slot].srgb || !scene.textures[slot].clamp ||
            scene.textures[slot].repeat_v || scene.textures[slot].bc5_signed ||
            !std::ranges::any_of(scene.meshes, [](const Mesh& mesh) { return mesh.grass && mesh.grass->normal; }))
            invalid("grass edge texture or mesh layout");
    }
    scene.instances.reserve(instance_count);
    for (uint32_t i = 0; i < instance_count; ++i) {
        Instance instance;
        instance.mesh = input.read<uint32_t>();
        if (instance.mesh >= mesh_count) invalid("mesh reference");
        instance.rgba = input.read<std::array<float, 4>>();
        instance.model = input.read<std::array<float, 12>>();
        if (has_pose_fields) instance.palette_offset = input.read<uint32_t>();
        if (has_foliage) instance.foliage_v = input.read<float>();
        if (!finite(instance.rgba) || !finite(instance.model)) invalid("nonfinite instance");
        if (!valid_palette_offset(instance.palette_offset, scene.meshes[instance.mesh].joint_count,
                                  scene.bone_palette.size())) invalid("instance palette offset");
        if (scene.meshes[instance.mesh].grass && !scene.grass) invalid("grass instance without frame parameters");
        if (!valid_foliage_ordinate(instance.foliage_v, scene.meshes[instance.mesh].foliage.has_value()))
            invalid("foliage ordinate");
        scene.instances.push_back(instance);
    }
    if (has_sprites) {
        const auto count = input.read<uint32_t>();
        if ((!count && !has_foliage) || count > max_sprites) invalid("sprite count");
        input.require(uint64_t{count} * sizeof(Sprite));
        scene.sprites.resize(count);
        if (count) input.read(scene.sprites.data(), count);
        if (!std::ranges::all_of(scene.sprites, [&](const Sprite& sprite) {
                return valid_sprite(sprite, scene.textures.size()) && !scene.textures[sprite.texture].bc5_signed;
            })) invalid("sprite texture, rectangle or color");
    }
    if (has_water) {
        const auto count = input.read<uint32_t>();
        if ((!count && !has_alpha_blend) || count > mesh_count) invalid("water material count");
        input.require(uint64_t{count} * 8);
        uint32_t first_unused = 0;
        for (uint32_t i = 0; i < count; ++i) {
            const auto index = input.read<uint32_t>();
            const auto surface = static_cast<WaterSurface>(input.read<uint32_t>());
            if (index < first_unused || index >= mesh_count || surface == WaterSurface::none)
                invalid("water material reference");
            auto& mesh = scene.meshes[index];
            mesh.water = surface;
            if (!valid_water_mesh(mesh)) invalid("water surface mesh layout");
            first_unused = index + 1;
        }
    }
    if (has_alpha_blend) {
        const auto count = input.read<uint32_t>();
        if ((!count && !has_coverage) || count > mesh_count) invalid("alpha-blended material count");
        input.require(uint64_t{count} * 4);
        uint32_t first_unused = 0;
        for (uint32_t i = 0; i < count; ++i) {
            const auto index = input.read<uint32_t>();
            if (index < first_unused || index >= mesh_count) invalid("alpha-blended material reference");
            auto& mesh = scene.meshes[index];
            mesh.alpha_blend = true;
            if (!valid_alpha_blend_mesh(mesh)) invalid("alpha-blended mesh layout");
            first_unused = index + 1;
        }
    }
    if (has_coverage) {
        const auto count = input.read<uint32_t>();
        if (!count || count > mesh_count) invalid("vertex coverage mesh count");
        uint32_t first_unused = 0;
        for (uint32_t i = 0; i < count; ++i) {
            const auto index = input.read<uint32_t>();
            const auto flags = input.read<uint32_t>();
            if (index < first_unused || index >= mesh_count || flags > 1) invalid("vertex coverage mesh reference");
            auto& mesh = scene.meshes[index];
            input.require(uint64_t{mesh.positions.size()} * sizeof(float));
            mesh.vertex_coverage.resize(mesh.positions.size());
            input.read(mesh.vertex_coverage.data(), mesh.vertex_coverage.size());
            mesh.front_faces_only = flags != 0;
            if (!valid_vertex_coverage(mesh)) invalid("vertex coverage material or range");
            first_unused = index + 1;
        }
    }
    if (std::ranges::any_of(scene.meshes, [](const Mesh& mesh) {
            return mesh.water == WaterSurface::ocean_translucent && !valid_vertex_coverage(mesh);
        })) invalid("translucent ocean requires vertex coverage");
    if (!input.empty()) invalid("trailing bytes");
    return scene;
}

}  // namespace native_scene
