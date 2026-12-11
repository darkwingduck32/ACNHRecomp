#include "game_asset.h"
#include "game_material.h"
#include "nvn_bc_decode.h"
#include "nvn_tiling.h"

#include <zstd.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <fstream>
#include <map>
#include <mutex>
#include <ranges>
#include <stdexcept>
#include <string>

namespace native_scene {
namespace {

using Bytes = std::span<const uint8_t>;
constexpr uint64_t max_archive_bytes = 1ull << 30;

class BinaryView {
public:
    explicit BinaryView(Bytes data) : data_(data) {}

    Bytes bytes(uint64_t offset, uint64_t length) const {
        if (offset > data_.size() || length > data_.size() - offset)
            throw std::invalid_argument("asset record is outside its file");
        return data_.subspan(static_cast<size_t>(offset), static_cast<size_t>(length));
    }

    size_t size() const { return data_.size(); }
    uint8_t u8(uint64_t offset) const { return bytes(offset, 1)[0]; }
    uint16_t u16(uint64_t offset) const { return integer<uint16_t>(offset); }
    uint32_t u32(uint64_t offset) const { return integer<uint32_t>(offset); }
    uint64_t u64(uint64_t offset) const { return integer<uint64_t>(offset); }
    float f32(uint64_t offset) const { return std::bit_cast<float>(u32(offset)); }
    bool is(uint64_t offset, std::string_view magic) const {
        return offset <= size() && magic.size() <= size() - offset &&
               std::ranges::equal(bytes(offset, magic.size()), magic);
    }

    std::string_view name(uint64_t offset) const {
        const auto length = u16(offset);
        const auto value = bytes(offset + 2, length + 1);
        if (!length || value.back() != 0) throw std::invalid_argument("invalid asset string");
        return {reinterpret_cast<const char*>(value.data()), length};
    }

private:
    template <typename T>
    T integer(uint64_t offset) const {
        const auto source = bytes(offset, sizeof(T));
        uint64_t value = 0;
        for (size_t i = 0; i < source.size(); ++i) value |= uint64_t{source[i]} << (8 * i);
        return static_cast<T>(value);
    }

    Bytes data_;
};

bool archive_name(std::string_view name) {
    constexpr std::string_view allowed = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_";
    return !name.empty() && name.size() <= 95 && name.find_first_not_of(allowed) == std::string_view::npos;
}

std::vector<uint8_t> read_asset_file(const std::filesystem::path& path, uint64_t limit) {
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    const auto size = input.tellg();
    if (size < 0 || static_cast<uint64_t>(size) > limit)
        throw std::runtime_error("could not open game asset " + path.filename().string());
    std::vector<uint8_t> bytes(static_cast<size_t>(size));
    input.seekg(0);
    if (!input.read(reinterpret_cast<char*>(bytes.data()), size))
        throw std::runtime_error("could not read game asset " + path.filename().string());
    return bytes;
}

std::vector<uint8_t> load_archive(const std::filesystem::path& romfs, std::string_view archive) {
    if (!archive_name(archive)) throw std::invalid_argument("invalid game archive name");
    const auto directory = std::filesystem::canonical(romfs / "Model");
    const auto path = std::filesystem::canonical(directory / (std::string(archive) + ".Nin_NX_NVN.zs"));
    if (path.parent_path() != directory) throw std::invalid_argument("game archive is outside Model");
    const auto compressed = read_asset_file(path, max_archive_bytes);
    const auto expected = ZSTD_getFrameContentSize(compressed.data(), compressed.size());
    if (expected == ZSTD_CONTENTSIZE_ERROR || expected == ZSTD_CONTENTSIZE_UNKNOWN ||
        !expected || expected > max_archive_bytes)
        throw std::invalid_argument("unsupported Zstandard game archive size");
    std::vector<uint8_t> decoded(static_cast<size_t>(expected));
    const auto actual = ZSTD_decompress(decoded.data(), decoded.size(), compressed.data(), compressed.size());
    if (ZSTD_isError(actual) || actual != decoded.size())
        throw std::invalid_argument("could not decompress game archive " + std::string(archive));
    return decoded;
}

std::array<float, 3> resident_preset(const std::filesystem::path& path, uint32_t ordinal,
                                     const std::array<uint32_t, 3>& channels) {
    constexpr uint32_t row_id = 0x54706054;
    const auto data = read_asset_file(path, 1ull << 20);
    const BinaryView file(data);
    file.bytes(0, 28);
    const uint64_t count = file.u32(0), stride = file.u32(4), columns = file.u16(8);
    const auto start = 28 + columns * 8;
    if (file.u8(10) != 1 || file.u8(11) != 1 || !file.is(12, "VSCB") ||
        ordinal >= count || !stride || start > file.size() || count * stride != file.size() - start)
        throw std::invalid_argument("invalid resident color preset table");
    const auto row = start + ordinal * stride;
    const auto column = [&](uint32_t key, uint32_t size) {
        std::optional<uint64_t> offset;
        for (uint64_t i = 0; i < columns; ++i) {
            const auto field = 28 + i * 8;
            if (file.u32(field) != key) continue;
            if (offset) throw std::invalid_argument("duplicate resident color preset column");
            offset = file.u32(field + 4);
        }
        if (!offset || *offset + size > stride) throw std::invalid_argument("missing resident color preset column");
        return row + *offset;
    };
    if (file.u16(column(row_id, 2)) != ordinal) throw std::invalid_argument("resident color preset row differs");
    std::array<float, 3> result{};
    for (size_t i = 0; i < channels.size(); ++i) {
        result[i] = file.f32(column(channels[i], 4));
        if (!std::isfinite(result[i])) throw std::invalid_argument("nonfinite resident color preset");
    }
    return result;
}

std::array<float, 3> resident_skin_rgb(const std::filesystem::path& romfs, uint32_t selector) {
    // mSkin channels are authored in BGR order in the preset table.
    return resident_preset(romfs / "Bcsv/CharaMakeSkinColorParam.bcsv", selector,
                           {0x4d4e9d26, 0xe54e85d4, 0x2dae0aa4});
}

struct ArchiveMember {
    std::string_view name;
    Bytes data;
};

std::vector<ArchiveMember> archive_members(Bytes data) {
    const BinaryView sarc(data);
    if (!sarc.is(0, "SARC")) return {{sarc.is(0, "FRES") ? "output.bfres" : "", data}};
    if (!sarc.is(0, "SARC") || sarc.u16(4) != 0x14 || sarc.u16(6) != 0xfeff ||
        sarc.u32(8) != sarc.size() || !sarc.is(0x14, "SFAT") || sarc.u16(0x18) != 12)
        throw std::invalid_argument("expected a little-endian Switch SARC");
    const uint64_t payload = sarc.u32(12);
    const auto count = sarc.u16(0x1a);
    constexpr uint64_t table = 0x20;
    const auto sfnt = table + uint64_t{count} * 16;
    const auto names = sfnt + 8;
    if (payload < names || payload > sarc.size() ||
        !sarc.is(sfnt, "SFNT") || sarc.u16(sfnt + 4) != 8)
        throw std::invalid_argument("invalid SARC name table");
    std::vector<ArchiveMember> members;
    for (uint64_t i = 0; i < count; ++i) {
        const auto record = table + i * 16;
        const auto name_field = sarc.u32(record + 4);
        std::string_view name;
        if (name_field >> 24) {
            const auto offset = names + uint64_t{name_field & 0xffffff} * 4;
            if (offset >= payload) throw std::invalid_argument("SARC name is outside the string table");
            const auto tail = sarc.bytes(offset, payload - offset);
            const auto end = std::ranges::find(tail, uint8_t{0});
            if (end == tail.end()) throw std::invalid_argument("unterminated SARC name");
            name = {reinterpret_cast<const char*>(tail.data()), static_cast<size_t>(end - tail.begin())};
        }
        const auto start = sarc.u32(record + 8);
        const auto finish = sarc.u32(record + 12);
        if (finish < start) throw std::invalid_argument("invalid SARC member size");
        members.push_back({name, sarc.bytes(payload + start, finish - start)});
    }
    return members;
}

Bytes model_member(std::span<const ArchiveMember> members) {
    Bytes found;
    for (const auto& member : members) {
        if (member.name != "output.bfres") continue;
        if (member.data.empty() || !found.empty()) throw std::invalid_argument("invalid SARC model member");
        found = member.data;
    }
    if (found.empty()) throw std::invalid_argument("game archive is missing output.bfres");
    return found;
}

struct TextureRecord {
    BinaryView file;
    uint64_t info;
    std::string_view name;
};

void scan_textures(Bytes data, std::vector<TextureRecord>& results, unsigned depth = 0) {
    const BinaryView member(data);
    if (member.is(0, "SARC")) {
        if (depth >= 4) throw std::invalid_argument("too many nested SARC archives");
        for (const auto& child : archive_members(data)) scan_textures(child.data, results, depth + 1);
        return;
    }
    constexpr std::array<uint8_t, 8> magic{'B', 'N', 'T', 'X', 0, 0, 0, 0};
    while (data.size() >= 0x30) {
        const auto match = std::ranges::search(data, magic);
        if (match.empty()) return;
        data = data.subspan(match.begin() - data.begin());
        const BinaryView candidate(data);
        if (data.size() < 0x30) return;
        if (!candidate.is(0x20, "NX  ") || candidate.u16(0xc) != 0xfeff) {
            data = data.subspan(magic.size());
            continue;
        }
        const auto length = candidate.u32(0x1c);
        if (length < 0x30) throw std::invalid_argument("truncated BNTX header");
        const BinaryView file(candidate.bytes(0, length));
        const auto count = file.u32(0x24);
        const auto table = file.u64(0x28);
        file.bytes(table, uint64_t{count} * 8);
        for (uint64_t i = 0; i < count; ++i) {
            const auto info = file.u64(table + i * 8);
            file.bytes(info, 0x78);
            if (!file.is(info, "BRTI")) throw std::invalid_argument("invalid BNTX texture record");
            results.push_back({file, info, file.name(file.u64(info + 0x60))});
        }
        data = data.subspan(length);
    }
}

struct AlbedoFormat {
    uint32_t nvn;
    uint32_t bytes;
};

AlbedoFormat albedo_format(uint32_t format) {
    switch (format) {
        case 0x1a01:
        case 0x1a06: return {0x42, 8};  // BC1 with one-bit alpha, as in the reference albedo importer.
        case 0x1c01:
        case 0x1c06: return {0x44, 16};
        case 0x1d01: return {0x49, 8};
        case 0x1e01: return {0x4b, 16};
        case 0x2001:
        case 0x2006: return {0x4d, 16};
    }
    throw std::invalid_argument("unsupported BNTX color format");
}

Bytes texture_payload(const TextureRecord& texture) {
    const auto& [file, info, name] = texture;
    const auto mips = file.u64(info + 0x70);
    file.bytes(mips, 8);
    return file.bytes(file.u64(mips), file.u32(info + 0x50));
}

uint64_t texture_fingerprint(Bytes bytes) {
    uint64_t hash = 14695981039346656037ull;
    for (const auto byte : bytes) hash = (hash ^ byte) * 1099511628211ull;
    return hash;
}

bool matches_face_binding(const TextureRecord& texture, uint32_t format, uint32_t width,
                          uint16_t levels, uint64_t fingerprint) {
    const auto& [file, info, name] = texture;
    if (file.u32(info + 0x1c) != format || file.u32(info + 0x24) != width ||
        file.u32(info + 0x28) != 128 || file.u16(info + 0x16) != levels ||
        file.u16(info + 0x12) != 0 || file.u32(info + 0x2c) != 1 ||
        file.u32(info + 0x30) != 1 || file.u16(info + 0x18) != 1) return false;
    // The face observation fingerprints only the authored base mip. Furniture
    // recolors fingerprint the full tiled payload, including the remaining levels.
    const size_t size = width * (format == 0x1a06 ? 64 : 128);
    const auto payload = texture_payload(texture);
    return payload.size() >= size && texture_fingerprint(payload.first(size)) == fingerprint;
}

Texture decode_color(const TextureRecord& texture, bool mask) {
    const auto& [file, info, name] = texture;
    const auto width = file.u32(info + 0x24), height = file.u32(info + 0x28);
    const auto levels = file.u16(info + 0x16);
    const auto block_height = file.u32(info + 0x34) & 7;
    const uint64_t pixels = uint64_t{width} * height;
    if (file.u16(info + 0x12) != 0 || !width || !height || width > 8192 || height > 8192 ||
        pixels > (16ull << 20) || file.u32(info + 0x2c) != 1 || file.u32(info + 0x30) != 1 ||
        !levels || levels > 15 || block_height > 5)
        throw std::invalid_argument("unsupported BNTX color layout " + std::string(name));
    const auto encoding = file.u32(info + 0x1c);
    if (mask && (file.u16(info + 0x18) != 1 || (encoding != 0x1d01 && encoding != 0x0b06)))
        throw std::invalid_argument("unsupported BNTX opacity layout " + std::string(name));
    const bool rgba = encoding == 0x0b06;
    const auto format = rgba ? AlbedoFormat{0, 4} : albedo_format(encoding);
    const auto block = rgba ? 1u : 4u;
    const auto mips = file.u64(info + 0x70);
    file.bytes(mips, uint64_t{levels} * 8);
    const auto start = file.u64(mips);
    const auto tiled = texture_payload(texture);
    const auto bw = (width + block - 1) / block, bh = (height + block - 1) / block;
    const auto gob_height = nx::nvn::mip_block_height_gobs(bh, 1u << block_height);
    const auto base_size = nx::nvn::block_linear_size(bw, bh, 1, format.bytes, gob_height, 1);
    if (base_size > tiled.size()) throw std::invalid_argument("truncated BNTX color data");
    auto previous = start;
    for (uint64_t i = 1; i < levels; ++i) {
        const auto offset = file.u64(mips + 8 * i);
        if (offset <= previous || offset >= start + tiled.size() || (i == 1 && offset < start + base_size))
            throw std::invalid_argument("invalid BNTX mip offsets");
        previous = offset;
    }
    std::vector<uint8_t> linear(uint64_t{bw} * bh * format.bytes);
    nx::nvn::deswizzle_block_linear(tiled.data(), linear.data(), bw, bh, 1, format.bytes, gob_height, 1);
    if (rgba) return Texture{width, height, std::move(linear)};
    Texture result{width, height, std::vector<uint8_t>(pixels * 4)};
    const auto channels = nx::nvn::bc_decoded_bytes(format.nvn);
    if (channels == 4) {
        nx::nvn::bc_decode(format.nvn, linear.data(), width, height, 1, result.rgba.data());
    } else {
        std::vector<uint8_t> compact(pixels * channels);
        nx::nvn::bc_decode(format.nvn, linear.data(), width, height, 1, compact.data());
        for (size_t i = 0; i < pixels; ++i) {
            const auto red = compact[channels * i];
            const auto green = channels == 1 ? red : compact[2 * i + 1];
            const auto blue = channels == 1 ? red : uint8_t{0};
            result.rgba[4 * i] = red;
            result.rgba[4 * i + 1] = green;
            result.rgba[4 * i + 2] = blue;
            result.rgba[4 * i + 3] = 255;
        }
    }
    return result;
}

// BFRES stores GPU attributes directly and uses big-endian attribute format
// identifiers even on Switch little-endian resources.
enum class VertexFormat : uint16_t {
    float3 = 0x0518, half4 = 0x0515, half2 = 0x0512, float2 = 0x0517,
    unorm8x2 = 0x0109, snorm8x2 = 0x0209, unorm16x2 = 0x0112, snorm16x2 = 0x0212,
    uint8 = 0x0302, uint8x2 = 0x0309, uint8x4 = 0x030b, unorm8x4 = 0x010b,
};

uint32_t vertex_width(VertexFormat format) {
    switch (format) {
        case VertexFormat::float3: return 12;
        case VertexFormat::half4:
        case VertexFormat::float2: return 8;
        case VertexFormat::half2:
        case VertexFormat::unorm16x2:
        case VertexFormat::snorm16x2:
        case VertexFormat::uint8x4:
        case VertexFormat::unorm8x4: return 4;
        case VertexFormat::unorm8x2:
        case VertexFormat::snorm8x2:
        case VertexFormat::uint8x2: return 2;
        case VertexFormat::uint8: return 1;
    }
    throw std::invalid_argument("unsupported BFRES vertex format");
}

float half(uint16_t bits) {
    const int exponent = (bits >> 10) & 31;
    const int fraction = bits & 1023;
    if (exponent == 31) throw std::invalid_argument("nonfinite BFRES half float");
    const auto magnitude = exponent ? std::ldexp(static_cast<float>(1024 + fraction), exponent - 25)
                                    : std::ldexp(static_cast<float>(fraction), -24);
    return bits & 0x8000 ? -magnitude : magnitude;
}

float component(const BinaryView& file, VertexFormat format, uint64_t offset, uint32_t channel) {
    switch (format) {
        case VertexFormat::float3:
        case VertexFormat::float2: return file.f32(offset + 4 * channel);
        case VertexFormat::half4:
        case VertexFormat::half2: return half(file.u16(offset + 2 * channel));
        case VertexFormat::unorm8x2: return file.u8(offset + channel) / 255.0f;
        case VertexFormat::unorm16x2: return file.u16(offset + 2 * channel) / 65535.0f;
        case VertexFormat::snorm8x2:
            return std::max(-1.0f, std::bit_cast<int8_t>(file.u8(offset + channel)) / 127.0f);
        case VertexFormat::snorm16x2:
            return std::max(-1.0f, std::bit_cast<int16_t>(file.u16(offset + 2 * channel)) / 32767.0f);
        default: break;
    }
    throw std::invalid_argument("unsupported BFRES vertex format");
}

struct Region {
    uint64_t begin, end;

    bool contains(uint64_t offset, uint64_t length) const {
        return offset >= begin && offset <= end && length <= end - offset;
    }
};

struct VertexStream {
    VertexFormat format;
    uint64_t offset;
    uint32_t stride, count;
};

struct ModelSection {
    uint64_t shape{};
    std::string_view name;
    std::string_view color;
    std::string_view opacity;
    std::optional<float> alpha_cutoff;
    bool front_faces_only{};
};

constexpr BoneMatrix identity_bind{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};

class ModelFile {
public:
    explicit ModelFile(Bytes data) : file_(data) {
        file_.bytes(0, 0xde);
        if (!file_.is(0, "FRES") || file_.u16(12) != 0xfeff || file_.u32(8) != 0x00090000 ||
            file_.u32(0x1c) != file_.size())
            throw std::invalid_argument("expected a little-endian Switch BFRES 9 model");
        const uint64_t relocations = file_.u32(0x18);
        file_.bytes(relocations, 16 + 3 * 24);
        if (!file_.is(relocations, "_RLT") || file_.u32(relocations + 4) != relocations ||
            file_.u32(relocations + 8) < 3)
            throw std::invalid_argument("invalid BFRES relocation table");
        indices_ = region(relocations + 16 + 24);
        vertices_ = region(relocations + 16 + 2 * 24);
        const auto pool = file_.u64(0xb0);
        file_.bytes(pool, 16);
        if (indices_.end > vertices_.begin || file_.u64(pool + 8) != indices_.begin)
            throw std::invalid_argument("invalid BFRES GPU buffer base");
    }

    Mesh mesh(std::string_view model_name, std::string_view shape_name, bool texcoords) const {
        const auto model = model_record(model_name);
        const auto shape = named_record(file_.u64(model + 40), file_.u16(model + 106), 96, "FSHP", shape_name);
        return geometry(shape, texcoords);
    }

    Mesh geometry(uint64_t shape, bool texcoords) const {
        const auto mesh_record = file_.u64(shape + 24);
        const auto mesh_count = file_.u8(shape + 91);
        if (!mesh_count) throw std::invalid_argument("empty BFRES shape");
        file_.bytes(mesh_record, uint64_t{mesh_count} * 56);
        const auto vertex_record = file_.u64(shape + 16);
        Mesh result;
        result.positions = attributes<3>(vertex_record, "_p0");
        result.indices = triangles(mesh_record, result.positions.size());
        if (texcoords) result.texcoords = attributes<2>(vertex_record, "_u0");
        return result;
    }

    Mesh resident_mesh(std::string_view material) const {
        const auto model = model_record("PlayerBody");
        const auto skeleton = file_.u64(model + 24);
        file_.bytes(skeleton, 64);
        if (!file_.is(skeleton, "FSKL") || file_.u16(skeleton + 56) != 46 ||
            file_.u16(skeleton + 58) != 30 || file_.u16(skeleton + 60) != 1)
            throw std::invalid_argument("resident palette differs from PlayerBody");
        const auto shape = named_record(file_.u64(model + 40), file_.u16(model + 106), 96, "FSHP",
                                        "Body__" + std::string(material));
        if (file_.u8(shape + 90) != 4 || file_.u8(shape + 91) != 1)
            throw std::invalid_argument("unexpected resident skin layout");
        const auto index = file_.u16(shape + 82), count = file_.u16(model + 108);
        const auto table = file_.u64(model + 56);
        file_.bytes(table, uint64_t{count} * 168);
        const auto entry = table + uint64_t{index} * 168;
        if (index >= count || !file_.is(entry, "FMAT") || file_.name(file_.u64(entry + 8)) != material)
            throw std::invalid_argument("unexpected resident material");
        auto mesh = geometry(shape, true);
        mesh.skin = vertex_influences(file_.u64(shape + 16), 4, 30, true);
        mesh.joint_count = 30;
        mesh.texture = 0;
        return mesh;
    }

    uint64_t model_record(std::string_view name) const {
        return named_record(file_.u64(0x28), file_.u16(0xdc), 120, "FMDL", name);
    }

    std::optional<uint64_t> skeleton(uint64_t model, uint32_t bones) const {
        const auto skeleton = file_.u64(model + 24);
        file_.bytes(skeleton, 64);
        if (!bones || bones > 256 || !file_.is(skeleton, "FSKL") || file_.u16(skeleton + 56) != bones)
            return std::nullopt;
        const auto bone = file_.u64(skeleton + 16);
        file_.bytes(bone, 96);
        constexpr std::array<float, 10> identity{1, 1, 1, 0, 0, 0, 1, 0, 0, 0};
        if (file_.u16(bone + 48) != 0xffff || !std::ranges::all_of(
            std::views::iota(size_t{0}, identity.size()), [&](size_t i) {
                return file_.f32(bone + 56 + 4 * i) == identity[i];
            }))
            return std::nullopt;
        return skeleton;
    }

    std::vector<std::optional<ModelSection>> sections(uint64_t model, bool animated) const {
        const auto count = file_.u16(model + 106);
        const auto shapes = file_.u64(model + 40);
        file_.bytes(shapes, uint64_t{count} * 96);
        std::vector<std::optional<ModelSection>> sections;
        sections.reserve(count);
        for (uint64_t i = 0; i < count; ++i) sections.push_back(section(model, shapes + i * 96, animated));
        return sections;
    }

    std::optional<ModelSection> room_section(uint64_t model, uint32_t ordinal, bool animated) const {
        const auto count = file_.u16(model + 106);
        if (ordinal >= count) return std::nullopt;
        const auto shapes = file_.u64(model + 40);
        file_.bytes(shapes, uint64_t{count} * 96);
        return section(model, shapes + uint64_t{ordinal} * 96, animated);
    }

    void attach_skin(Mesh& mesh, uint64_t shape, uint64_t skeleton, std::vector<GameSkinBinding>& bindings,
                     size_t& authored_bindings) const {
        const auto active = file_.u8(shape + 90);
        const auto bone = file_.u16(shape + 84);
        if (!active && !bone) return;
        const auto bones = file_.u16(skeleton + 56);
        if (bone >= bones) throw std::invalid_argument("BFRES attachment bone exceeds the skeleton");
        if (bindings.empty()) {
            bindings = matrix_bindings(skeleton, bones);
            authored_bindings = bindings.size();
        }
        if (active) {
            if (!authored_bindings || active > 4) throw std::invalid_argument("unsupported BFRES vertex skin");
            mesh.skin = vertex_influences(file_.u64(shape + 16), active, authored_bindings);
            if (mesh.positions.size() != mesh.skin.size()) throw std::invalid_argument("BFRES skin vertex count differs");
            return;
        }
        auto bind = std::ranges::find_if(bindings, [&](const auto& candidate) {
            return candidate.bone == bone && candidate.inverse == identity_bind;
        });
        const auto slot = static_cast<size_t>(bind - bindings.begin());
        if (bind == bindings.end()) {
            if (bindings.size() >= 256) throw std::invalid_argument("too many BFRES attachment bones");
            bindings.push_back({bone, identity_bind});
        }
        mesh.skin.assign(mesh.positions.size(), SkinInfluence{{static_cast<uint8_t>(slot), 0, 0, 0}, {255, 0, 0, 0}});
    }

private:
    // A missing result requires the general decoder. An empty section is
    // filtered by both the native and the reference paths.
    std::optional<ModelSection> section(uint64_t model, uint64_t shape, bool animated) const {
        if (!file_.is(shape, "FSHP")) return std::nullopt;
        if ((!animated && (file_.u16(shape + 84) || file_.u8(shape + 90))) || !file_.u8(shape + 91))
            return ModelSection{};
        const auto mesh = file_.u64(shape + 24);
        file_.bytes(mesh, 56);
        if (!file_.u32(mesh + 44)) return ModelSection{};
        const auto material_id = file_.u16(shape + 82), materials = file_.u16(model + 108);
        const auto table = file_.u64(model + 56);
        file_.bytes(table, uint64_t{materials} * 168);
        if (material_id >= materials) return std::nullopt;
        const auto material = table + uint64_t{material_id} * 168;
        if (!file_.is(material, "FMAT")) return std::nullopt;
        const auto material_name = file_.name(file_.u64(material + 8));
        if (material_name == "mShadow" || material_name == "mOutside" || material_name == "mDummyCeling")
            return ModelSection{};
        const auto assignment = file_.u64(material + 32);
        file_.bytes(assignment, 64);
        if (!assignment || !file_.u64(assignment + 40) || !file_.u64(assignment + 56)) return ModelSection{};
        const auto mode = render_string(material, "gsys_render_state_mode");
        if (mode != "opaque" && mode != "mask") return std::nullopt;
        const bool front_only = mode == "opaque" && render_string(material, "gsys_render_state_display_face") == "front" &&
            file_.name(file_.u64(assignment)) == "Park_UBER" &&
            shader_alias(assignment, "_a0") == "_albgry0";
        const auto texture_count = file_.u8(material + 157);
        const auto textures = file_.u64(material + 48);
        file_.bytes(textures, uint64_t{texture_count} * 8);
        std::string_view color, opacity;
        for (uint64_t i = 0; i < texture_count; ++i) {
            const auto ref = file_.name(file_.u64(textures + i * 8));
            if (opacity.empty() && ref.ends_with("_OP")) opacity = ref;
            if (color.empty() && (ref.ends_with("_Alb") || ref.ends_with("_AlbGry"))) color = ref;
        }
        if (color.empty()) return std::nullopt;
        std::optional<float> cutoff;
        if (mode == "mask") {
            const auto value = render_value(material, "gsys_alpha_test_value", 1);
            if (!value || opacity.empty() || render_string(material, "gsys_alpha_test_func") != "gequal")
                return std::nullopt;
            cutoff = file_.f32(*value);
            if (!std::isfinite(*cutoff) || *cutoff < 0 || *cutoff > 1) return std::nullopt;
        } else if (front_only) {
            cutoff = 0.0f;
        } else if (!opacity.empty()) {
            cutoff = 0.5f;
        }
        return ModelSection{shape, file_.name(file_.u64(shape + 8)), color, opacity, cutoff, front_only};
    }

    std::string_view shader_alias(uint64_t assignment, std::string_view key) const {
        const auto dictionary = file_.u64(assignment + 40);
        file_.bytes(dictionary, 24);
        const auto count = file_.u32(dictionary + 4);
        file_.bytes(dictionary, 24 + uint64_t{count} * 16);
        const auto table = file_.u64(assignment + 32);
        file_.bytes(table, uint64_t{count} * 8);
        for (uint64_t i = 0; i < count; ++i) {
            if (file_.name(file_.u64(dictionary + 32 + i * 16)) == key)
                return file_.name(file_.u64(table + i * 8));
        }
        return {};
    }

    std::string_view render_string(uint64_t material, std::string_view key) const {
        const auto value = render_value(material, key, 2);
        return value ? file_.name(file_.u64(*value)) : std::string_view{};
    }

    std::optional<uint64_t> render_value(uint64_t material, std::string_view key, uint8_t kind) const {
        const auto records = file_.u64(material + 16);
        const auto count = file_.u16(material + 154);
        file_.bytes(records, uint64_t{count} * 24);
        std::optional<uint64_t> value;
        for (uint64_t i = 0; i < count; ++i) {
            const auto info = records + 24 * i;
            if (file_.name(file_.u64(info)) != key) continue;
            if (file_.u16(info + 16) != 1 || file_.u8(info + 18) != kind || value)
                throw std::invalid_argument("invalid BFRES material render info");
            value = file_.u64(info + 8);
        }
        return value;
    }

    Region region(uint64_t record) const {
        const uint64_t start = file_.u32(record + 8), size = file_.u32(record + 12);
        file_.bytes(start, size);
        if (!start || !size) throw std::invalid_argument("missing BFRES GPU section");
        return {start, start + size};
    }

    uint64_t named_record(uint64_t start, uint16_t count, uint32_t stride,
                          std::string_view magic, std::string_view name) const {
        file_.bytes(start, uint64_t{count} * stride);
        std::optional<uint64_t> found;
        for (uint64_t i = 0; i < count; ++i) {
            const auto offset = start + i * stride;
            if (!file_.is(offset, magic)) throw std::invalid_argument("invalid BFRES record table");
            if (file_.name(file_.u64(offset + 8)) != name) continue;
            if (found) throw std::invalid_argument("duplicate BFRES record " + std::string(name));
            found = offset;
        }
        if (!found) throw std::invalid_argument("missing BFRES record " + std::string(name));
        return *found;
    }

    VertexStream vertex_stream(uint64_t vertex, std::string_view semantic) const {
        file_.bytes(vertex, 88);
        if (!file_.is(vertex, "FVTX")) throw std::invalid_argument("invalid BFRES vertex record");
        const auto attrs = file_.u64(vertex + 8), sizes = file_.u64(vertex + 48), strides = file_.u64(vertex + 56);
        const auto attr_count = file_.u8(vertex + 76), stream_count = file_.u8(vertex + 77);
        const auto count = file_.u32(vertex + 80);
        file_.bytes(attrs, uint64_t{attr_count} * 16);
        file_.bytes(sizes, uint64_t{stream_count} * 16);
        file_.bytes(strides, uint64_t{stream_count} * 16);
        std::optional<uint64_t> attribute;
        for (uint64_t i = 0; i < attr_count; ++i) {
            const auto entry = attrs + i * 16;
            if (file_.name(file_.u64(entry)) != semantic) continue;
            if (attribute) throw std::invalid_argument("duplicate BFRES vertex attribute");
            attribute = entry;
        }
        if (!count || !attribute) throw std::invalid_argument("missing BFRES vertex attribute " + std::string(semantic));
        const auto entry = *attribute;
        const auto format = static_cast<VertexFormat>((file_.u8(entry + 8) << 8) | file_.u8(entry + 9));
        const auto width = vertex_width(format);
        const auto field = file_.u16(entry + 12), stream = file_.u16(entry + 14);
        if (stream >= stream_count) throw std::invalid_argument("BFRES vertex stream index is out of range");
        uint64_t cursor = indices_.begin + file_.u32(vertex + 72), start = 0;
        uint32_t size = 0;
        for (uint64_t i = 0; i <= stream; ++i) {
            start = (cursor + 7) & ~uint64_t{7};
            size = file_.u32(sizes + i * 16);
            if (!vertices_.contains(start, size))
                throw std::invalid_argument("BFRES vertex stream is outside the GPU section");
            cursor = start + size;
        }
        const auto stride = file_.u32(strides + uint64_t{stream} * 16);
        if (field + width > stride || field + width > size || count - 1 > (size - field - width) / stride)
            throw std::invalid_argument("BFRES vertex attribute exceeds its stride or stream");
        return {format, start + field, stride, count};
    }

    template <size_t Channels>
    std::vector<std::array<float, Channels>> attributes(uint64_t vertex, std::string_view semantic) const {
        const auto stream = vertex_stream(vertex, semantic);
        const auto format = stream.format;
        const bool position_format = format == VertexFormat::float3 || format == VertexFormat::half4;
        const bool uv_format = format == VertexFormat::half2 || format == VertexFormat::float2 ||
            format == VertexFormat::unorm8x2 || format == VertexFormat::snorm8x2 ||
            format == VertexFormat::unorm16x2 || format == VertexFormat::snorm16x2;
        if (!(Channels == 3 ? position_format : uv_format))
            throw std::invalid_argument("BFRES vertex format does not match its semantic");
        std::vector<std::array<float, Channels>> values(stream.count);
        auto offset = stream.offset;
        for (auto& value : values) {
            for (uint32_t channel = 0; channel < Channels; ++channel) {
                value[channel] = component(file_, stream.format, offset, channel);
                if (!std::isfinite(value[channel])) throw std::invalid_argument("nonfinite BFRES vertex");
            }
            offset += stream.stride;
        }
        return values;
    }

    std::vector<GameSkinBinding> matrix_bindings(uint64_t skeleton, uint32_t bones) const {
        const auto smooth = file_.u16(skeleton + 58), rigid = file_.u16(skeleton + 60);
        const uint32_t count = smooth + rigid;
        if (!count) return {};
        const auto remap = file_.u64(skeleton + 24), inverse = file_.u64(skeleton + 32);
        if (count > 256 || !remap || (smooth && !inverse)) throw std::invalid_argument("invalid BFRES skin remap");
        file_.bytes(remap, uint64_t{count} * 2);
        file_.bytes(inverse, uint64_t{smooth} * sizeof(BoneMatrix));
        std::vector<GameSkinBinding> binds;
        binds.reserve(count);
        for (uint64_t i = 0; i < count; ++i) {
            GameSkinBinding bind{file_.u16(remap + 2 * i), identity_bind};
            if (i < smooth) {
                for (size_t j = 0; j < bind.inverse.size(); ++j)
                    bind.inverse[j] = file_.f32(inverse + i * sizeof(BoneMatrix) + j * sizeof(float));
            }
            if (bind.bone >= bones || !std::ranges::all_of(bind.inverse, [](float value) { return std::isfinite(value); }))
                throw std::invalid_argument("invalid BFRES skin binding");
            binds.push_back(bind);
        }
        return binds;
    }

    std::vector<SkinInfluence> vertex_influences(uint64_t vertex, uint32_t active, size_t count,
                                                bool keep_unused_indices = false) const {
        const auto joints = vertex_stream(vertex, "_i0");
        if ((joints.format != VertexFormat::uint8 && joints.format != VertexFormat::uint8x2 &&
             joints.format != VertexFormat::uint8x4) || vertex_width(joints.format) < active)
            throw std::invalid_argument("unsupported BFRES skin index format");
        std::optional<VertexStream> weights;
        if (active > 1) {
            weights = vertex_stream(vertex, "_w0");
            if ((weights->format != VertexFormat::unorm8x2 && weights->format != VertexFormat::unorm8x4) ||
                vertex_width(weights->format) < active || weights->count != joints.count)
                throw std::invalid_argument("unsupported BFRES skin weight format");
        }
        std::vector<SkinInfluence> result(joints.count);
        for (uint64_t i = 0; i < joints.count; ++i) {
            auto& influence = result[i];
            for (uint32_t j = 0; j < active; ++j) {
                influence.weights[j] = weights ? file_.u8(weights->offset + i * weights->stride + j) : 255;
                if (influence.weights[j] || keep_unused_indices) {
                    const auto index = file_.u8(joints.offset + i * joints.stride + j);
                    if (influence.weights[j] || index < count) influence.joints[j] = index;
                }
            }
            if (!valid_influence(influence, static_cast<uint32_t>(count)))
                throw std::invalid_argument("invalid BFRES skin weights or matrix index");
        }
        return result;
    }

    std::vector<uint32_t> triangles(uint64_t record, size_t vertex_count) const {
        if (file_.u32(record + 36) != 3) throw std::invalid_argument("expected a BFRES triangle list");
        const auto encoding = file_.u32(record + 40);
        const auto count = file_.u32(record + 44);
        if (encoding > 2 || !count || count % 3) throw std::invalid_argument("invalid BFRES index format or count");
        const auto width = 1u << encoding;
        const auto size = uint64_t{count} * width;
        const auto start = indices_.begin + file_.u32(record + 32);
        if (size > file_.u32(file_.u64(record + 24)) || !indices_.contains(start, size))
            throw std::invalid_argument("BFRES index stream is outside the GPU section");
        const uint64_t first = file_.u32(record + 48);
        std::vector<uint32_t> indices(count);
        uint64_t offset = start;
        for (auto& index : indices) {
            const uint64_t value = width == 1 ? file_.u8(offset) : width == 2 ? file_.u16(offset) : file_.u32(offset);
            if (first + value >= vertex_count) throw std::invalid_argument("BFRES index exceeds its vertex count");
            index = static_cast<uint32_t>(first + value);
            offset += width;
        }
        return indices;
    }

    BinaryView file_;
    Region indices_{}, vertices_{};
};

}  // namespace

struct GameAssetArchive::Archive {
    Archive(const std::filesystem::path& root, std::string_view archive)
        : romfs(root), name(archive), bytes(load_archive(romfs, archive)), members(archive_members(bytes)) {}

    const TextureRecord* texture(std::string_view name) const {
        std::call_once(index_textures, [&] {
            std::vector<TextureRecord> records;
            for (const auto& member : members) scan_textures(member.data, records);
            textures = std::move(records);
        });
        const TextureRecord* found = nullptr;
        for (const auto& record : textures) {
            if (record.name != name) continue;
            if (found) throw std::invalid_argument("duplicate BNTX texture " + std::string(name));
            found = &record;
        }
        return found;
    }

    const std::filesystem::path romfs;
    const std::string name;
    const std::vector<uint8_t> bytes;
    const std::vector<ArchiveMember> members;
    mutable std::once_flag index_textures;
    mutable std::vector<TextureRecord> textures;
};

GameAssetArchive::GameAssetArchive(const std::filesystem::path& romfs, std::string_view archive)
    : archive_(std::make_shared<Archive>(romfs, archive)) {}

Mesh GameAssetArchive::mesh(std::string_view model, std::string_view shape, bool texcoords) const {
    return ModelFile(model_member(archive_->members)).mesh(model, shape, texcoords);
}

std::optional<Texture> GameAssetArchive::texture(std::string_view name, bool mask) const {
    const auto* found = archive_->texture(name);
    return found ? std::optional{decode_color(*found, mask)} : std::nullopt;
}

bool GameAssetArchive::matches_texture(std::string_view name, uint64_t fingerprint) const {
    const auto* found = archive_->texture(name);
    return found && texture_fingerprint(texture_payload(*found)) == fingerprint;
}

std::optional<ResidentExpression> GameAssetArchive::resident_expression(std::string_view expression, uint32_t selectors,
                                                                        std::string_view observed_archive,
                                                                        uint64_t albedo_binding,
                                                                        uint64_t mix_binding) const {
    if (archive_->name != "PlayerBody" || selectors > 0xffff || !albedo_binding || !mix_binding)
        return std::nullopt;
    const auto end = expression.find('_');
    if (end == std::string_view::npos) return std::nullopt;
    const auto material = expression.substr(0, end), variant = expression.substr(end + 1);
    const bool eye = material == "mEye";
    constexpr std::string_view digits = "0123456789";
    if ((!eye && material != "mMouth") || variant.empty() || variant.size() > 2 ||
        variant.find_first_not_of(digits) != std::string_view::npos) return std::nullopt;
    const auto valid_archive = [&](std::string_view name) {
        const std::string_view prefix = !eye ? "PlayerMouth" : name.starts_with("PlayerEyeBite") ?
            "PlayerEyeBite" : "PlayerEye";
        if (!name.starts_with(prefix)) return false;
        name.remove_prefix(prefix.size());
        return name.size() == 2 && name.find_first_not_of(digits) == std::string_view::npos;
    };
    const auto albedo_name = std::string(material) + "_Alb." + std::string(variant);
    const auto mix_name = std::string(material) + "_Mix." + std::string(variant);
    const uint32_t width = eye ? 256 : 128;
    const uint16_t levels = eye ? 9 : 8;
    const uint32_t albedo_format = eye ? 0x2006 : 0x1a06;
    struct Pair { Texture albedo, mix; std::string archive; };
    const auto decode_pair = [&](std::string_view name) -> std::optional<Pair> {
        const GameAssetArchive candidate(archive_->romfs, name);
        const auto* albedo = candidate.archive_->texture(albedo_name);
        const auto* mix = candidate.archive_->texture(mix_name);
        if (!albedo || !mix || !matches_face_binding(*albedo, albedo_format, width, levels, albedo_binding) ||
            !matches_face_binding(*mix, 0x2001, width, levels, mix_binding)) return std::nullopt;
        return Pair{decode_color(*albedo, false), decode_color(*mix, false), std::string(name)};
    };
    constexpr std::string_view suffix = ".Nin_NX_NVN.zs";
    const auto directory = archive_->romfs / "Model";
    std::optional<Pair> pair;
    if (valid_archive(observed_archive) &&
        std::filesystem::is_regular_file(directory / (std::string(observed_archive) + std::string(suffix))))
        pair = decode_pair(observed_archive);
    if (!pair) {
        std::vector<std::string> candidates;
        for (const auto& entry : std::filesystem::directory_iterator(directory)) {
            const auto filename = entry.path().filename().string();
            if (!filename.ends_with(suffix)) continue;
            const auto name = std::string_view(filename).substr(0, filename.size() - suffix.size());
            if (name != observed_archive && valid_archive(name)) candidates.emplace_back(name);
        }
        std::ranges::sort(candidates);
        for (const auto& name : candidates) {
            pair = decode_pair(name);
            if (pair) break;
        }
    }
    if (!pair) return std::nullopt;

    const auto skin = resident_skin_rgb(archive_->romfs, selectors & 0xff);
    std::optional<std::array<float, 3>> iris;
    if (eye) iris = resident_preset(archive_->romfs / "Bcsv/CharaMakeEyeColorParam.bcsv", selectors >> 8,
                                   {0xa05e5f9f, 0x085e476d, 0x68bed0ef});
    const ModelFile file(model_member(archive_->members));
    ResidentExpression result{};
    result.texture_archive = std::move(pair->archive);
    result.scene.textures.push_back(bake_resident_expression(std::move(pair->albedo), pair->mix, skin, iris));
    result.scene.meshes.push_back(file.resident_mesh(material));
    return result;
}

Scene GameAssetArchive::resident_skin(uint32_t selector) const {
    if (archive_->name != "PlayerBody" || selector > 0xff) throw std::invalid_argument("invalid resident skin request");
    auto albedo = texture("mSkin_Alb");
    if (!albedo) throw std::invalid_argument("resident body lacks authored skin albedo");
    const ModelFile file(model_member(archive_->members));
    Scene scene{};
    scene.textures.push_back(tint_resident_skin(std::move(*albedo), resident_skin_rgb(archive_->romfs, selector)));
    scene.meshes.push_back(file.resident_mesh("mSkin"));
    return scene;
}

std::optional<DecodedGameModel> GameAssetArchive::room_surface(std::string_view model, uint32_t bones, uint32_t shape,
                                                             std::string_view finish) const {
    if (!model.starts_with("RoomMdl") || (!finish.empty() && !finish.starts_with("RoomTex")))
        return std::nullopt;
    const ModelFile file(model_member(archive_->members));
    const auto record = file.model_record(model);
    const auto skeleton = file.skeleton(record, bones);
    if (!skeleton) return std::nullopt;
    const auto section = file.room_section(record, shape, bones > 1);
    if (!section || section->name.empty()) return std::nullopt;
    std::optional<GameAssetArchive> shared;
    const auto room_texture = [&](std::string_view name, bool mask) {
        if (auto found = texture(name, mask)) return found;
        if (!shared) shared.emplace(archive_->romfs, "RoomTexShareTexture");
        return shared->texture(name, mask);
    };
    auto color = texture(section->color);
    if (color && !finish.empty()) return std::nullopt;
    if (!color && !finish.empty()) {
        constexpr std::pair<std::string_view, std::string_view> finishes[]{
            {"mDummyWall_Alb", "RoomTexWall"}, {"mDummyFloor_Alb", "RoomTexFloor"},
            {"mDummyStairs_Alb", "RoomTexStairs"}, {"mDummyCurtain_Alb", "RoomTexCurtain"},
            {"mDummyArch_Alb", "RoomTexArch"}, {"mDummyLanding_Alb", "RoomTexLanding"},
            {"mDummyLanding_Alb", "RoomTexWall"},
        };
        if (!std::ranges::any_of(finishes, [&](const auto& entry) {
            return entry.first == section->color && finish.starts_with(entry.second);
        })) return std::nullopt;
        color = GameAssetArchive(archive_->romfs, finish).texture(std::string(finish) + "_Alb");
    }
    if (!color && finish.empty()) color = room_texture(section->color, false);
    if (!color) return std::nullopt;
    if (!section->opacity.empty()) {
        const auto opacity = room_texture(section->opacity, true);
        if (!opacity) return std::nullopt;
        color = apply_opacity(std::move(*color), *opacity);
    }
    DecodedGameModel result{};
    auto mesh = file.geometry(section->shape, true);
    size_t authored_bindings = 0;
    file.attach_skin(mesh, section->shape, *skeleton, result.bindings, authored_bindings);
    mesh.joint_count = static_cast<uint32_t>(result.bindings.size());
    mesh.texture = 0;
    mesh.alpha_cutoff = section->alpha_cutoff;
    mesh.front_faces_only = section->front_faces_only;
    if (mesh.front_faces_only) mesh.vertex_coverage.assign(mesh.positions.size(), 1.0f);
    result.scene.meshes.push_back(std::move(mesh));
    result.scene.textures.push_back(std::move(*color));
    return result;
}

std::optional<DecodedGameModel> GameAssetArchive::furniture(std::string_view model, uint32_t bones,
                                                           GameMaterialVariant body, GameMaterialVariant fabric) const {
    if (!model.starts_with("Ftr") || !archive_->name.starts_with("Ftr")) return std::nullopt;
    const ModelFile file(model_member(archive_->members));
    const auto record = file.model_record(model);
    const auto skeleton = file.skeleton(record, bones);
    if (!skeleton) return std::nullopt;
    const auto sections = file.sections(record, bones > 1);
    if (std::ranges::any_of(sections, [](const auto& section) { return !section; })) return std::nullopt;

    const auto select = [&](GameMaterialVariant request, std::string_view tag) -> std::optional<GameAssetArchive> {
        const auto prefix = archive_->name + std::string(tag);
        const auto valid_variant = [&](std::string_view name) {
            if (!name.starts_with(prefix)) return false;
            name.remove_prefix(prefix.size());
            return !name.empty() && name.find_first_not_of("0123456789") == std::string_view::npos;
        };
        const auto albedo = "m" + std::string(tag) + "_Alb";
        if (!request.archive.empty()) {
            if (!valid_variant(request.archive)) throw std::invalid_argument("furniture remake archive differs from the model");
            GameAssetArchive witnessed(archive_->romfs, request.archive);
            if (!request.fingerprint || witnessed.matches_texture(albedo, request.fingerprint)) return witnessed;
        }
        if (!request.fingerprint || matches_texture(albedo, request.fingerprint)) return std::nullopt;
        constexpr std::string_view suffix = ".Nin_NX_NVN.zs";
        std::optional<GameAssetArchive> selected;
        for (const auto& entry : std::filesystem::directory_iterator(archive_->romfs / "Model")) {
            const auto filename = entry.path().filename().string();
            if (!filename.ends_with(suffix)) continue;
            const auto name = std::string_view(filename).substr(0, filename.size() - suffix.size());
            if (!valid_variant(name)) continue;
            GameAssetArchive candidate(archive_->romfs, name);
            if (!candidate.matches_texture(albedo, request.fingerprint)) continue;
            if (selected) throw std::invalid_argument("ambiguous furniture remake fingerprint");
            selected = std::move(candidate);
        }
        if (!selected) throw std::invalid_argument("missing furniture remake fingerprint");
        return selected;
    };

    const auto body_archive = select(body, "ReBody");
    const auto fabric_archive = select(fabric, "ReFabric");
    bool used_body = false, used_fabric = false;
    const auto resolve = [&](std::string_view name, bool mask) {
        if (body_archive && name.starts_with("mReBody_")) {
            used_body = true;
            return body_archive->texture(name, mask);
        }
        if (fabric_archive && name.starts_with("mReFabric_")) {
            used_fabric = true;
            return fabric_archive->texture(name, mask);
        }
        return texture(name, mask);
    };
    std::map<std::pair<std::string_view, std::string_view>, uint32_t> materials;
    DecodedGameModel result{};
    size_t authored_bindings = 0;
    for (const auto& section : sections) {
        if (section->name.empty()) continue;
        const auto [material, added] = materials.try_emplace(
            std::pair{section->color, section->opacity}, static_cast<uint32_t>(materials.size()));
        if (added) {
            auto color = resolve(section->color, false);
            if (!color) return std::nullopt;
            if (!section->opacity.empty()) {
                const auto opacity = resolve(section->opacity, true);
                if (!opacity) return std::nullopt;
                color = apply_opacity(std::move(*color), *opacity);
            }
            result.scene.textures.push_back(std::move(*color));
        }
        auto mesh = file.geometry(section->shape, true);
        file.attach_skin(mesh, section->shape, *skeleton, result.bindings, authored_bindings);
        mesh.texture = material->second;
        mesh.alpha_cutoff = section->alpha_cutoff;
        mesh.front_faces_only = section->front_faces_only;
        if (mesh.front_faces_only) mesh.vertex_coverage.assign(mesh.positions.size(), 1.0f);
        result.scene.meshes.push_back(std::move(mesh));
    }
    if (result.scene.meshes.empty() || (body_archive && !used_body) || (fabric_archive && !used_fabric))
        return std::nullopt;
    for (auto& mesh : result.scene.meshes)
        if (!mesh.skin.empty()) mesh.joint_count = static_cast<uint32_t>(result.bindings.size());
    if (body_archive) result.variants[0] = body_archive->archive_->name;
    if (fabric_archive) result.variants[1] = fabric_archive->archive_->name;
    return result;
}

}  // namespace native_scene
