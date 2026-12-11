#include "game_asset.h"
#include "nvn_bc_decode.h"
#include "nvn_tiling.h"

#include <zstd.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <fstream>
#include <map>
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

std::vector<uint8_t> load_archive(const std::filesystem::path& romfs, std::string_view archive) {
    if (!archive_name(archive)) throw std::invalid_argument("invalid game archive name");
    const auto directory = std::filesystem::canonical(romfs / "Model");
    const auto path = std::filesystem::canonical(directory / (std::string(archive) + ".Nin_NX_NVN.zs"));
    if (path.parent_path() != directory) throw std::invalid_argument("game archive is outside Model");
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    const auto size = input.tellg();
    if (size < 0 || static_cast<uint64_t>(size) > max_archive_bytes)
        throw std::runtime_error("could not open game archive " + std::string(archive));
    std::vector<uint8_t> compressed(static_cast<size_t>(size));
    input.seekg(0);
    if (!input.read(reinterpret_cast<char*>(compressed.data()), size))
        throw std::runtime_error("could not read game archive " + std::string(archive));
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

Texture decode_color(const TextureRecord& texture) {
    const auto& [file, info, name] = texture;
    const auto width = file.u32(info + 0x24), height = file.u32(info + 0x28);
    const auto levels = file.u16(info + 0x16);
    const auto block_height = file.u32(info + 0x34) & 7;
    const auto image_size = file.u32(info + 0x50);
    const uint64_t pixels = uint64_t{width} * height;
    if (file.u16(info + 0x12) != 0 || !width || !height || width > 8192 || height > 8192 ||
        pixels > (16ull << 20) || file.u32(info + 0x2c) != 1 || file.u32(info + 0x30) != 1 ||
        !levels || levels > 15 || block_height > 5)
        throw std::invalid_argument("unsupported BNTX color layout " + std::string(name));
    const auto format = albedo_format(file.u32(info + 0x1c));
    const auto mips = file.u64(info + 0x70);
    file.bytes(mips, uint64_t{levels} * 8);
    const auto start = file.u64(mips);
    const auto tiled = file.bytes(start, image_size);
    const auto bw = (width + 3) / 4, bh = (height + 3) / 4;
    const auto gob_height = nx::nvn::mip_block_height_gobs(bh, 1u << block_height);
    const auto base_size = nx::nvn::block_linear_size(bw, bh, 1, format.bytes, gob_height, 1);
    if (base_size > tiled.size()) throw std::invalid_argument("truncated BNTX color data");
    auto previous = start;
    for (uint64_t i = 1; i < levels; ++i) {
        const auto offset = file.u64(mips + 8 * i);
        if (offset <= previous || offset >= start + image_size || (i == 1 && offset < start + base_size))
            throw std::invalid_argument("invalid BNTX mip offsets");
        previous = offset;
    }
    std::vector<uint8_t> linear(uint64_t{bw} * bh * format.bytes);
    nx::nvn::deswizzle_block_linear(tiled.data(), linear.data(), bw, bh, 1, format.bytes, gob_height, 1);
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
};

uint32_t vertex_width(VertexFormat format) {
    switch (format) {
        case VertexFormat::float3: return 12;
        case VertexFormat::half4:
        case VertexFormat::float2: return 8;
        case VertexFormat::half2:
        case VertexFormat::unorm16x2:
        case VertexFormat::snorm16x2: return 4;
        case VertexFormat::unorm8x2:
        case VertexFormat::snorm8x2: return 2;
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

struct RigidSection {
    std::string_view name;
    std::string_view color;
};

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
        const auto model = named_record(file_.u64(0x28), file_.u16(0xdc), 120, "FMDL", model_name);
        const auto shape = named_record(file_.u64(model + 40), file_.u16(model + 106), 96, "FSHP", shape_name);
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

    std::vector<std::optional<RigidSection>> rigid_sections(std::string_view name) const {
        const auto model = named_record(file_.u64(0x28), file_.u16(0xdc), 120, "FMDL", name);
        if (!has_rigid_root(model)) return {};
        const auto count = file_.u16(model + 106);
        const auto shapes = file_.u64(model + 40);
        file_.bytes(shapes, uint64_t{count} * 96);
        std::vector<std::optional<RigidSection>> sections;
        sections.reserve(count);
        for (uint64_t i = 0; i < count; ++i) sections.push_back(rigid_section(model, shapes + i * 96));
        return sections;
    }

    std::optional<RigidSection> room_section(std::string_view name, uint32_t ordinal) const {
        const auto model = named_record(file_.u64(0x28), file_.u16(0xdc), 120, "FMDL", name);
        const auto count = file_.u16(model + 106);
        if (ordinal >= count || !has_rigid_root(model)) return std::nullopt;
        const auto shapes = file_.u64(model + 40);
        file_.bytes(shapes, uint64_t{count} * 96);
        return rigid_section(model, shapes + uint64_t{ordinal} * 96);
    }

private:
    // A missing result requires the general decoder. An empty section is
    // filtered by both the native and the reference paths.
    std::optional<RigidSection> rigid_section(uint64_t model, uint64_t shape) const {
        if (!file_.is(shape, "FSHP")) return std::nullopt;
        if (file_.u16(shape + 84) || file_.u8(shape + 90) || !file_.u8(shape + 91))
            return RigidSection{};
        const auto mesh = file_.u64(shape + 24);
        file_.bytes(mesh, 56);
        if (!file_.u32(mesh + 44)) return RigidSection{};
        const auto material_id = file_.u16(shape + 82), materials = file_.u16(model + 108);
        const auto table = file_.u64(model + 56);
        file_.bytes(table, uint64_t{materials} * 168);
        if (material_id >= materials) return std::nullopt;
        const auto material = table + uint64_t{material_id} * 168;
        if (!file_.is(material, "FMAT")) return std::nullopt;
        const auto material_name = file_.name(file_.u64(material + 8));
        if (material_name == "mShadow" || material_name == "mOutside" || material_name == "mDummyCeling")
            return RigidSection{};
        const auto assignment = file_.u64(material + 32);
        file_.bytes(assignment, 64);
        if (!assignment || !file_.u64(assignment + 40) || !file_.u64(assignment + 56)) return RigidSection{};
        if (render_string(material, "gsys_render_state_mode") != "opaque") return std::nullopt;

        if (render_string(material, "gsys_render_state_display_face") == "front" &&
            file_.name(file_.u64(assignment)) == "Park_UBER" &&
            shader_alias(assignment, "_a0") == "_albgry0")
            return std::nullopt;
        const auto texture_count = file_.u8(material + 157);
        const auto textures = file_.u64(material + 48);
        file_.bytes(textures, uint64_t{texture_count} * 8);
        std::string_view color;
        for (uint64_t i = 0; i < texture_count; ++i) {
            const auto ref = file_.name(file_.u64(textures + i * 8));
            if (ref.ends_with("_OP")) return std::nullopt;
            if (color.empty() && (ref.ends_with("_Alb") || ref.ends_with("_AlbGry"))) color = ref;
        }
        if (color.empty()) return std::nullopt;
        return RigidSection{file_.name(file_.u64(shape + 8)), color};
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

    bool has_rigid_root(uint64_t model) const {
        const auto skeleton = file_.u64(model + 24);
        file_.bytes(skeleton, 64);
        if (!file_.is(skeleton, "FSKL") || file_.u16(skeleton + 56) != 1) return false;
        const auto bone = file_.u64(skeleton + 16);
        file_.bytes(bone, 96);
        constexpr std::array<float, 10> identity{1, 1, 1, 0, 0, 0, 1, 0, 0, 0};
        return file_.u16(bone + 48) == 0xffff && std::ranges::all_of(
            std::views::iota(size_t{0}, identity.size()), [&](size_t i) {
                return file_.f32(bone + 56 + 4 * i) == identity[i];
            });
    }

    std::string_view render_string(uint64_t material, std::string_view key) const {
        const auto records = file_.u64(material + 16);
        const auto count = file_.u16(material + 154);
        file_.bytes(records, uint64_t{count} * 24);
        std::string_view value;
        for (uint64_t i = 0; i < count; ++i) {
            const auto info = records + 24 * i;
            if (file_.name(file_.u64(info)) != key) continue;
            if (file_.u16(info + 16) != 1 || file_.u8(info + 18) != 2 || !value.empty())
                throw std::invalid_argument("invalid BFRES material render info");
            value = file_.name(file_.u64(file_.u64(info + 8)));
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

    VertexStream vertex_stream(uint64_t vertex, std::string_view semantic, bool position) const {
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
        if (position != (format == VertexFormat::float3 || format == VertexFormat::half4))
            throw std::invalid_argument("BFRES vertex format does not match its semantic");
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
        const auto stream = vertex_stream(vertex, semantic, Channels == 3);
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
    Archive(const std::filesystem::path& romfs, std::string_view archive)
        : bytes(load_archive(romfs, archive)), members(archive_members(bytes)) {}

    const std::vector<uint8_t> bytes;
    const std::vector<ArchiveMember> members;
};

GameAssetArchive::GameAssetArchive(const std::filesystem::path& romfs, std::string_view archive)
    : archive_(std::make_shared<Archive>(romfs, archive)) {}

Mesh GameAssetArchive::mesh(std::string_view model, std::string_view shape, bool texcoords) const {
    return ModelFile(model_member(archive_->members)).mesh(model, shape, texcoords);
}

std::optional<Texture> GameAssetArchive::texture(std::string_view name) const {
    std::vector<TextureRecord> records;
    for (const auto& member : archive_->members) scan_textures(member.data, records);
    const TextureRecord* found = nullptr;
    for (const auto& record : records) {
        if (record.name != name) continue;
        if (found) throw std::invalid_argument("duplicate BNTX texture " + std::string(name));
        found = &record;
    }
    if (!found) return std::nullopt;
    return decode_color(*found);
}

std::optional<Scene> GameAssetArchive::room_surface(std::string_view model, uint32_t shape, std::string_view finish,
                                                  const std::filesystem::path& romfs) const {
    if (!model.starts_with("RoomMdl") || (!finish.empty() && !finish.starts_with("RoomTex")))
        return std::nullopt;
    const ModelFile file(model_member(archive_->members));
    const auto section = file.room_section(model, shape);
    if (!section || section->name.empty()) return std::nullopt;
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
        color = GameAssetArchive(romfs, finish).texture(std::string(finish) + "_Alb");
    }
    if (!color && finish.empty()) color = GameAssetArchive(romfs, "RoomTexShareTexture").texture(section->color);
    if (!color) return std::nullopt;
    auto mesh = file.mesh(model, section->name, true);
    mesh.texture = 0;
    Scene scene{};
    scene.meshes.push_back(std::move(mesh));
    scene.textures.push_back(std::move(*color));
    return scene;
}

std::optional<Scene> GameAssetArchive::rigid_furniture(std::string_view model, std::string_view body,
                                                      std::string_view fabric,
                                                      const std::filesystem::path& romfs) const {
    const auto valid_variant = [&](std::string_view variant, std::string_view tag) {
        if (variant.empty()) return true;
        if (!variant.starts_with(model)) return false;
        variant.remove_prefix(model.size());
        if (!variant.starts_with(tag)) return false;
        variant.remove_prefix(tag.size());
        return !variant.empty() && variant.find_first_not_of("0123456789") == std::string_view::npos;
    };
    if (!model.starts_with("Ftr") || !valid_variant(body, "ReBody") || !valid_variant(fabric, "ReFabric"))
        return std::nullopt;

    const ModelFile file(model_member(archive_->members));
    const auto sections = file.rigid_sections(model);
    if (std::ranges::any_of(sections, [](const auto& section) { return !section; })) return std::nullopt;
    bool used_body = false, used_fabric = false;
    std::optional<GameAssetArchive> body_archive, fabric_archive;
    std::map<std::string_view, uint32_t> materials;
    Scene scene{};
    for (const auto& section : sections) {
        if (section->name.empty()) continue;
        const auto [material, added] = materials.try_emplace(section->color, static_cast<uint32_t>(materials.size()));
        if (added) {
            std::optional<Texture> color;
            if (section->color.starts_with("mReBody_") && !body.empty()) {
                if (!body_archive) body_archive.emplace(romfs, body);
                color = body_archive->texture(section->color);
                used_body = color.has_value();
            } else if (section->color.starts_with("mReFabric_") && !fabric.empty()) {
                if (!fabric_archive) fabric_archive.emplace(romfs, fabric);
                color = fabric_archive->texture(section->color);
                used_fabric = color.has_value();
            } else {
                color = texture(section->color);
            }
            if (!color) return std::nullopt;
            scene.textures.push_back(std::move(*color));
        }
        auto mesh = file.mesh(model, section->name, true);
        mesh.texture = material->second;
        scene.meshes.push_back(std::move(mesh));
    }
    if (scene.meshes.empty() || (!body.empty() && !used_body) || (!fabric.empty() && !used_fabric)) return std::nullopt;
    return scene;
}

}  // namespace native_scene
