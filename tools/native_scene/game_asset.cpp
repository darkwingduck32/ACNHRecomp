#include "game_asset.h"
#include "held_item_family.h"
#include "minimap_infrastructure.h"
#include "field_model_names.h"
#include "field_material_tint.h"
#include "field_excavation.h"
#include "tree_fruits.h"
#include "harvested_produce.h"
#include "museum_exhibits.h"
#include "furnishing_flow.h"
#include "fire_smoke.h"
#include "fire_ignition.h"
#include "furnishing_texture_motion.h"
#include "field_bursts.h"
#include "shovel_contact.h"
#include "shovel_opening.h"
#include "watering_particles.h"
#include "rain_weather.h"
#include "shoreline_foam_clip.h"
#include "game_material.h"
#include "game_world.h"
#include "nvn_astc.h"
#include "nvn_bc_decode.h"
#include "nvn_tiling.h"
#include "reaction_particle_profiles.h"
#include "room_environment.h"
#include "television_program.h"
#include "texture_srt.h"
#include "tree_leaf_particles.h"
#include "flower_contact.h"
#include "rooted_crops.h"
#include "river_ripples.h"
#include "swimming_wake.h"
#include "hud_capture/diy_recipe_atlas.h"
#include "hud_capture/critterpedia_atlas.h"
#include "hud_capture/menu_icon_key.h"
#include "hud_capture/nook_miles_atlas.h"
#include "hud_capture/map_facility_atlas.h"
#include "hud_capture/camera_guide_atlas.h"
#include "hud_capture/tool_ring_atlas.h"
#include "hud_capture/home_storage_atlas.h"
#include "hud_capture/wardrobe_atlas.h"
#include "hud_capture/camera_filter_atlas.h"
#include "hud_capture/passport_atlas.h"
#include "hud_capture/phone_atlas_layout.h"
#include "hud_capture/software_keyboard_atlas.h"
#include "hud_capture/reaction_atlas_layout.h"
#include "hud_capture/reaction_list_atlas_layout.h"

#include <zstd.h>

#include <algorithm>
#include <atomic>
#include <bit>
#include <charconv>
#include <cmath>
#include <exception>
#include <fstream>
#include <map>
#include <mutex>
#include <ranges>
#include <utility>
#include <set>
#include <stdexcept>
#include <string>
#include <thread>
#include <tuple>

extern "C" long yaz0_decode(const uint8_t* input, size_t length, uint8_t* output, size_t size);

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

std::optional<std::array<float, 3>> packed_linear_rgb(std::string_view bits) {
    if (bits.size() != 24 || bits.find_first_not_of("0123456789abcdef") != std::string_view::npos)
        return std::nullopt;
    std::array<float, 3> result{};
    for (size_t i = 0; i < result.size(); ++i) {
        const auto* start = bits.data() + i * 8;
        uint32_t encoded{};
        const auto parsed = std::from_chars(start, start + 8, encoded, 16);
        if (parsed.ec != std::errc{} || parsed.ptr != start + 8) return std::nullopt;
        result[i] = std::bit_cast<float>(encoded);
        if (!std::isfinite(result[i]) || result[i] < 0 || result[i] > 1) return std::nullopt;
    }
    return result;
}

class BcsvTable {
public:
    explicit BcsvTable(Bytes data) : file_(data) {
        file_.bytes(0, 28);
        count_ = file_.u32(0);
        stride_ = file_.u32(4);
        columns_ = file_.u16(8);
        start_ = 28 + uint64_t{columns_} * 8;
        if (file_.u8(10) != 1 || file_.u8(11) != 1 || !file_.is(12, "VSCB") ||
            !stride_ || start_ > file_.size() || uint64_t{count_} * stride_ != file_.size() - start_)
            throw std::invalid_argument("invalid authored BCSV layout");
    }

    uint32_t count() const { return count_; }
    uint64_t row_offset(uint32_t ordinal) const { return start_ + uint64_t{ordinal} * stride_; }

    BinaryView row(uint32_t ordinal) const {
        if (ordinal >= count_) throw std::invalid_argument("BCSV row exceeds the authored table");
        return BinaryView(file_.bytes(row_offset(ordinal), stride_));
    }

    uint32_t column(uint32_t key, uint32_t size) const {
        std::optional<uint32_t> offset;
        for (uint64_t i = 0; i < columns_; ++i) {
            const auto field = 28 + i * 8;
            if (file_.u32(field) != key) continue;
            if (offset) throw std::invalid_argument("duplicate BCSV column");
            offset = file_.u32(field + 4);
        }
        if (!offset || uint64_t{*offset} + size > stride_) throw std::invalid_argument("missing BCSV column");
        return *offset;
    }

private:
    BinaryView file_;
    uint64_t start_{};
    uint32_t count_{}, stride_{}, columns_{};
};

std::vector<uint8_t> read_asset_file(const std::filesystem::path& path, uint64_t limit);

// Excavated holes multiply their albedo by the dig color of the ground attribute they
// open (ColGroundAttributeParam), bound per draw as c4[8] in the stock material program.
std::array<float, 3> ground_dig_color(const std::filesystem::path& romfs, uint16_t attribute) {
    const auto data = read_asset_file(romfs / "Bcsv/ColGroundAttributeParam.bcsv", 1ull << 20);
    const BcsvTable table(data);
    const auto id = table.column(0x54706054, 2), color = table.column(0x2e1e45c3, 16);
    for (uint32_t row = 0; row < table.count(); ++row) {
        const auto record = table.row(row);
        if (record.u16(id) != attribute) continue;
        const auto text = record.bytes(color, 8);
        if (text[0] != '#') break;
        std::array<float, 3> rgb{};
        for (size_t channel = 0; channel < 3; ++channel) {
            const std::string digits(reinterpret_cast<const char*>(text.data()) + 1 + 2 * channel, 2);
            size_t used = 0;
            const auto value = std::stoul(digits, &used, 16);
            if (used != 2) throw std::invalid_argument("invalid ground dig color");
            rgb[channel] = static_cast<float>(value) / 255.f;
        }
        return rgb;
    }
    throw std::invalid_argument("missing ground dig color");
}

void tint_display_texels(std::vector<uint8_t>& rgba, const std::array<float, 3>& tint) {
    const auto to_linear = [](float v) { return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f); };
    const auto to_display = [](float v) { return v <= 0.0031308f ? v * 12.92f : 1.055f * std::pow(v, 1.f / 2.4f) - 0.055f; };
    for (size_t i = 0; i + 3 < rgba.size(); i += 4)
        for (size_t channel = 0; channel < 3; ++channel) {
            const float linear = to_linear(rgba[i + channel] / 255.f) * tint[channel];
            rgba[i + channel] = static_cast<uint8_t>(std::lround(std::clamp(to_display(linear), 0.f, 1.f) * 255.f));
        }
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

std::vector<uint8_t> load_zstd_asset(const std::filesystem::path& path) {
    const auto compressed = read_asset_file(path, max_archive_bytes);
    const auto expected = ZSTD_getFrameContentSize(compressed.data(), compressed.size());
    if (expected == ZSTD_CONTENTSIZE_ERROR || expected == ZSTD_CONTENTSIZE_UNKNOWN ||
        !expected || expected > max_archive_bytes)
        throw std::invalid_argument("unsupported Zstandard game archive size");
    std::vector<uint8_t> decoded(static_cast<size_t>(expected));
    const auto actual = ZSTD_decompress(decoded.data(), decoded.size(), compressed.data(), compressed.size());
    if (ZSTD_isError(actual) || actual != decoded.size())
        throw std::invalid_argument("could not decompress game archive " + path.filename().string());
    return decoded;
}

std::vector<uint8_t> load_archive(const std::filesystem::path& romfs, std::string_view archive,
                                  const char* folder = "Model") {
    if (!archive_name(archive)) throw std::invalid_argument("invalid game archive name");
    const auto directory = std::filesystem::canonical(romfs / folder);
    const auto path = std::filesystem::canonical(directory / (std::string(archive) + ".Nin_NX_NVN.zs"));
    if (path.parent_path() != directory) throw std::invalid_argument("game archive is outside its resource directory");
    return load_zstd_asset(path);
}

std::vector<uint8_t> load_yaz0_asset(const std::filesystem::path& path) {
    const auto input = read_asset_file(path, max_archive_bytes);
    const BinaryView file(input);
    if (file.size() < 16 || !file.is(0, "Yaz0")) throw std::invalid_argument("expected a Yaz0 game archive");
    uint32_t size = 0;
    for (const auto byte : file.bytes(4, 4)) size = (size << 8) | byte;
    if (!size || size > max_archive_bytes) throw std::invalid_argument("invalid Yaz0 game archive size");
    std::vector<uint8_t> output(size);
    if (yaz0_decode(input.data(), input.size(), output.data(), output.size()) != static_cast<long>(size))
        throw std::invalid_argument("could not decompress the Yaz0 game archive");
    return output;
}

std::array<float, 3> resident_preset(const std::filesystem::path& path, uint32_t ordinal,
                                     const std::array<uint32_t, 3>& channels) {
    constexpr uint32_t row_id = 0x54706054;
    const auto data = read_asset_file(path, 1ull << 20);
    const BcsvTable table(data);
    const auto row = table.row(ordinal);
    if (row.u16(table.column(row_id, 2)) != ordinal) throw std::invalid_argument("resident color preset row differs");
    std::array<float, 3> result{};
    for (size_t i = 0; i < channels.size(); ++i) {
        result[i] = row.f32(table.column(channels[i], 4));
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

uint64_t face_binding(const TextureRecord& texture, uint32_t format, bool eye) {
    const auto& [file, info, name] = texture;
    const uint32_t width = eye ? 256 : 128;
    if (file.u32(info + 0x1c) != format || file.u32(info + 0x24) != width ||
        file.u32(info + 0x28) != 128 || file.u16(info + 0x16) != (eye ? 9 : 8) ||
        file.u16(info + 0x12) != 0 || file.u32(info + 0x2c) != 1 ||
        file.u32(info + 0x30) != 1 || file.u16(info + 0x18) != 1) return 0;
    // The face observation fingerprints only the authored base mip. Furniture
    // recolors fingerprint the full tiled payload, including the remaining levels.
    const size_t size = width * (format == 0x1a06 ? 64 : 128);
    const auto payload = texture_payload(texture);
    return payload.size() >= size ? texture_fingerprint(payload.first(size)) : 0;
}

bool face_archive(std::string_view name, bool eye) {
    const std::string_view prefix = !eye ? "PlayerMouth" : name.starts_with("PlayerEyeBite") ?
        "PlayerEyeBite" : "PlayerEye";
    return name.starts_with(prefix) && name.size() == prefix.size() + 2 &&
           name.substr(prefix.size()).find_first_not_of("0123456789") == std::string_view::npos;
}

bool face_variant(std::string_view name) {
    return !name.empty() && name.size() <= 2 && name.find_first_not_of("0123456789") == std::string_view::npos;
}

struct UntiledTextureLevel {
    uint32_t width, height;
    std::vector<uint8_t> bytes;
};

UntiledTextureLevel untile_level(const TextureRecord& texture, uint32_t block, uint32_t block_bytes,
                                uint32_t block_rows = 0, uint32_t level = 0) {
    const auto& [file, info, name] = texture;
    const auto base_width = file.u32(info + 0x24), base_height = file.u32(info + 0x28);
    const auto levels = file.u16(info + 0x16);
    const auto block_height = file.u32(info + 0x34) & 7;
    const uint64_t pixels = uint64_t{base_width} * base_height;
    if (file.u16(info + 0x12) != 0 || !base_width || !base_height || base_width > 8192 || base_height > 8192 ||
        pixels > (16ull << 20) || file.u32(info + 0x2c) != 1 || file.u32(info + 0x30) != 1 ||
        !levels || levels > 15 || level >= levels || block_height > 5)
        throw std::invalid_argument("unsupported BNTX color layout " + std::string(name));
    const auto mips = file.u64(info + 0x70);
    file.bytes(mips, uint64_t{levels} * 8);
    const auto start = file.u64(mips);
    const auto tiled = texture_payload(texture);
    const auto width = std::max(1u, base_width >> level), height = std::max(1u, base_height >> level);
    const auto rows_per_block = block_rows ? block_rows : block;
    const auto bw = (width + block - 1) / block, bh = (height + rows_per_block - 1) / rows_per_block;
    const auto gob_height = nx::nvn::mip_block_height_gobs(bh, 1u << block_height);
    const auto level_size = nx::nvn::block_linear_size(bw, bh, 1, block_bytes, gob_height, 1);
    uint64_t level_start = start, level_end = start + tiled.size();
    auto previous = start;
    for (uint64_t i = 1; i < levels; ++i) {
        const auto offset = file.u64(mips + 8 * i);
        if (offset <= previous || offset >= start + tiled.size())
            throw std::invalid_argument("invalid BNTX mip offsets");
        if (i == level) level_start = offset;
        if (i == level + 1) level_end = offset;
        previous = offset;
    }
    if (level_size > level_end - level_start) throw std::invalid_argument("truncated BNTX color data");
    std::vector<uint8_t> linear(uint64_t{bw} * bh * block_bytes);
    nx::nvn::deswizzle_block_linear(tiled.data() + (level_start - start), linear.data(), bw, bh, 1,
                                  block_bytes, gob_height, 1);
    return {width, height, std::move(linear)};
}

UntiledTextureLevel untile_base_level(const TextureRecord& texture, uint32_t block, uint32_t block_bytes,
                                      uint32_t block_rows = 0) {
    return untile_level(texture, block, block_bytes, block_rows);
}

Texture decode_color(const TextureRecord& texture, bool mask, uint32_t level = 0) {
    const auto& [file, info, name] = texture;
    const auto encoding = file.u32(info + 0x1c);
    if (mask && (file.u16(info + 0x18) != 1 || (encoding != 0x1d01 && encoding != 0x0b06)))
        throw std::invalid_argument("unsupported BNTX opacity layout " + std::string(name));
    const bool rgba = encoding == 0x0b06, red = encoding == 0x0201;
    const auto format = red ? AlbedoFormat{0, 1} : rgba ? AlbedoFormat{0, 4} : albedo_format(encoding);
    auto [width, height, linear] = untile_level(texture, rgba || red ? 1u : 4u, format.bytes, 0, level);
    if (rgba) return Texture{width, height, std::move(linear)};
    const size_t pixels = size_t{width} * height;
    Texture result{width, height, std::vector<uint8_t>(pixels * 4)};
    if (red) {
        for (size_t i = 0; i < pixels; ++i) {
            const auto value = linear[i];
            const std::array<uint8_t, 4> pixel{value, value, value, 255};
            std::ranges::copy(pixel, result.rgba.begin() + 4 * i);
        }
        return result;
    }
    const auto channels = nx::nvn::bc_decoded_bytes(format.nvn);
    if (channels == 4) {
        nx::nvn::bc_decode(format.nvn, linear.data(), width, height, 1, result.rgba.data());
    } else {
        std::vector<uint8_t> compact(pixels * channels);
        nx::nvn::bc_decode(format.nvn, linear.data(), width, height, 1, compact.data());
        // The texture view's alpha selector (top byte: 0 zero, 1 one, 2-5 R, G, B, A) decides what
        // the original shaders read as w; BC4 and BC5 have no stored alpha lane of their own.
        const auto alpha_source = file.u32(info + 0x58) >> 24;
        for (size_t i = 0; i < pixels; ++i) {
            const auto red = compact[channels * i];
            const auto green = channels == 1 ? red : compact[2 * i + 1];
            const auto blue = channels == 1 ? red : uint8_t{0};
            result.rgba[4 * i] = red;
            result.rgba[4 * i + 1] = green;
            result.rgba[4 * i + 2] = blue;
            result.rgba[4 * i + 3] = alpha_source == 2 ? compact[channels * i] :
                                     alpha_source == 3 ? (channels == 2 ? compact[2 * i + 1] : uint8_t{0}) :
                                     alpha_source == 0 || alpha_source == 4 ? uint8_t{0} : uint8_t{255};
        }
    }
    return result;
}

struct ShorelineFoamTextures {
    std::string_view base, indirection, origin, normal;
};

constexpr ShorelineFoamTextures wave_foam_textures{
    "mWaveFoam_AlbGry", "mWaveFoam_WavSclXY", "mWaveFoam_AlbOry", "mWaveFoam_Ind"};
constexpr ShorelineFoamTextures white_foam_textures{"mWhiteFoam_AlbGry", "mWhiteFoam_WavSclX", {}, {}};
constexpr std::string_view ocean_base_normal = "mSeaWave_Nrm";
constexpr std::array ocean_base_uv{.5f, .5f, 0.f, .5f};
constexpr std::array ocean_indirect_scale{.1f, .008f};

Texture decode_shoreline_foam_texture(const TextureRecord& source) {
    const auto& [file, info, name] = source;
    const auto encoding = file.u32(info + 0x1c), swizzle = file.u32(info + 0x58);
    const bool mask = encoding == 0x1d01 && swizzle == 0x02020202;
    const bool normal = encoding == 0x1e02 && swizzle == 0x03030302;
    const bool wave_indirection = encoding == 0x0901 && swizzle == 0x03020202;
    const bool white_indirection = encoding == 0x1d02 && swizzle == 0x01020202;
    const auto levels = file.u16(info + 0x16);
    const auto width = file.u32(info + 0x24), height = file.u32(info + 0x28);
    if ((!mask && !normal && !wave_indirection && !white_indirection) || file.u16(info + 0x18) != 1 ||
        !width || !height || levels != std::bit_width(std::max(width, height)))
        throw std::invalid_argument("unsupported shoreline foam texture " + std::string(name));

    const auto decode = [&](uint32_t level) {
        auto image = untile_level(source, wave_indirection ? 1 : 4, wave_indirection ? 2 : normal ? 16 : 8, 0, level);
        if (mask || normal) return std::move(image.bytes);
        const auto count = size_t{image.width} * image.height;
        std::vector<uint8_t> signed_red;
        if (white_indirection) {
            signed_red.resize(count);
            nx::nvn::bc_decode(0x4a, image.bytes.data(), image.width, image.height, 1, signed_red.data());
        }
        std::vector<uint8_t> rgba(count * 4);
        for (size_t i = 0; i < count; ++i) {
            // White's signed red lane is carried as biased UNORM and restored before use.
            // Both indirection shaders use the authored green and alpha swizzle lanes.
            const auto r = wave_indirection ? image.bytes[i * 2] :
                static_cast<uint8_t>(std::max(-127, int(std::bit_cast<int8_t>(signed_red[i]))) + 128);
            const auto a = wave_indirection ? image.bytes[i * 2 + 1] : uint8_t{255};
            std::fill_n(rgba.begin() + i * 4, 3, r);
            rgba[i * 4 + 3] = a;
        }
        return rgba;
    };

    Texture result{.width = width, .height = height, .rgba = decode(0), .bc5_signed = normal,
                   .clamp_v = name == wave_foam_textures.base, .bc4 = mask};
    result.lower_mips.reserve(levels - 1);
    for (uint32_t level = 1; level < levels; ++level) result.lower_mips.push_back(decode(level));
    return result;
}

std::optional<Texture> actor_albedo_blocks(const TextureRecord& record) {
    const auto& file = record.file;
    const auto info = record.info;
    if (file.u32(info + 0x1c) != 0x2006 || file.u32(info + 0x58) != 0x05040302 || file.u16(info + 0x18) != 1)
        return std::nullopt;
    const auto width = file.u32(info + 0x24), height = file.u32(info + 0x28);
    const auto levels = file.u16(info + 0x16);
    if (!width || !height || levels != std::bit_width(std::max(width, height))) return std::nullopt;
    // The albedo-only actor pass consumes display-encoded colors. Preserve that interpretation
    // while sampling the original BC7 blocks and authored mip chain on the device.
    Texture result{.width = width, .height = height, .rgba = untile_level(record, 4, 16).bytes,
                   .clamp = true, .anisotropic_4x = true, .bc7 = true};
    result.lower_mips.reserve(levels - 1);
    for (uint32_t level = 1; level < levels; ++level)
        result.lower_mips.push_back(untile_level(record, 4, 16, 0, level).bytes);
    return result;
}

void attach_authored_mips(Texture& base, const TextureRecord* color, const TextureRecord* opacity = nullptr,
                         uint32_t max_level = UINT32_MAX) {
    if (!color) return;
    try {
        const uint32_t levels = color->file.u16(color->info + 0x16);
        const auto matches = [&](const TextureRecord& record) {
            return record.file.u16(record.info + 0x16) == levels &&
                   record.file.u32(record.info + 0x24) == base.width &&
                   record.file.u32(record.info + 0x28) == base.height;
        };
        if (levels < 2 || levels != std::bit_width(std::max(base.width, base.height)) ||
            !matches(*color) || (opacity && !matches(*opacity)))
            return;
        const auto last_level = std::min(levels - 1, max_level);
        std::vector<std::vector<uint8_t>> mips;
        mips.reserve(last_level);
        for (uint32_t level = 1; level <= last_level; ++level) {
            auto pigment = decode_color(*color, false, level);
            if (opacity) pigment = apply_opacity(std::move(pigment), decode_color(*opacity, true, level));
            mips.push_back(std::move(pigment.rgba));
        }
        base.lower_mips = std::move(mips);
    } catch (const std::invalid_argument&) {
        // Keep the base texture usable if an optional level cannot be loaded.
    }
}

bool apply_park_texture_alpha(Texture& texture, uint32_t swizzle) {
    constexpr uint32_t rgba_channels = 0x05040302;
    constexpr uint32_t rgb_one_channels = 0x01040302;
    constexpr uint32_t rgb_blue_channels = 0x04040302;
    if (swizzle == rgba_channels) return true;
    if (swizzle != rgb_one_channels && swizzle != rgb_blue_channels) return false;
    const auto apply = [blue_alpha = swizzle == rgb_blue_channels](std::span<uint8_t> rgba) {
        for (size_t i = 3; i < rgba.size(); i += 4)
            rgba[i] = blue_alpha ? rgba[i - 1] : uint8_t{255};
    };
    apply(texture.rgba);
    for (auto& level : texture.lower_mips) apply(level);
    return true;
}

std::optional<Texture> decode_surface_emission(const TextureRecord& source) {
    // The surface emission program reads RGB and supplies its own opacity.
    const auto swizzle = source.file.u32(source.info + 0x58);
    if (source.file.u32(source.info + 0x1c) != 0x1a06 ||
        (swizzle != 0x01040302 && swizzle != 0x05040302))
        return std::nullopt;
    auto result = decode_color(source, false);
    result.srgb = true;
    for (size_t i = 3; i < result.rgba.size(); i += 4) result.rgba[i] = 255;
    return result;
}

std::optional<Texture> decode_surface_normal(const TextureRecord& source, bool authored_mips = false) {
    if (source.file.u32(source.info + 0x1c) != 0x1e02 || source.file.u32(source.info + 0x58) != 0x01000302 ||
        source.file.u16(source.info + 0x18) != 1)
        return std::nullopt;
    auto [width, height, blocks] = untile_base_level(source, 4, 16);
    Texture normal{.width = width, .height = height, .rgba = std::move(blocks), .bc5_signed = true};
    if (authored_mips) {
        const auto levels = source.file.u16(source.info + 0x16);
        if (levels > std::bit_width(std::max(width, height))) return std::nullopt;
        normal.lower_mips.reserve(levels - 1);
        for (uint32_t level = 1; level < levels; ++level)
            normal.lower_mips.push_back(untile_level(source, 4, 16, 0, level).bytes);
    }
    return normal;
}

// A Park TEV tint mask: unsigned BC4 with a red-broadcast view and its authored mip chain.
std::optional<Texture> decode_park_tint_mask(const TextureRecord& source) {
    const auto& [file, info, name] = source;
    const auto width = file.u32(info + 0x24), height = file.u32(info + 0x28);
    const auto levels = file.u16(info + 0x16);
    if (file.u32(info + 0x1c) != 0x1d01 || file.u32(info + 0x58) != 0x02020202 || file.u16(info + 0x18) != 1 ||
        !width || !height || width > 4096 || height > 4096 || levels != std::bit_width(std::max(width, height)))
        return {};
    Texture result{.width = width, .height = height, .rgba = untile_level(source, 4, 8).bytes,
                   .anisotropic_4x = true, .bc4 = true};
    result.lower_mips.reserve(levels - 1);
    for (uint32_t level = 1; level < levels; ++level)
        result.lower_mips.push_back(untile_level(source, 4, 8, 0, level).bytes);
    return result;
}

std::optional<Texture> decode_waterfall_mask(const TextureRecord* source) {
    if (!source) return {};
    const auto& [file, info, name] = *source;
    constexpr uint32_t side = 128, levels = 8;
    if (file.u32(info + 0x1c) != 0x1d01 || file.u32(info + 0x58) != 0x02020202 ||
        file.u16(info + 0x18) != 1 || file.u16(info + 0x16) != levels ||
        file.u32(info + 0x24) != side || file.u32(info + 0x28) != side)
        return {};
    Texture result{.width = side, .height = side, .rgba = untile_level(*source, 4, 8).bytes,
                   .anisotropic_4x = true, .bc4 = true};
    result.lower_mips.reserve(levels - 1);
    for (uint32_t level = 1; level < levels; ++level)
        result.lower_mips.push_back(untile_level(*source, 4, 8, 0, level).bytes);
    return result;
}

Texture apply_road_gradient(Texture mix, const Texture& gradient) {
    // The base road material uses the first row of the authored color ramp.
    std::array<std::array<uint8_t, 4>, 256> ramp{};
    for (size_t i = 0; i < ramp.size(); ++i) {
        const auto x = std::clamp((i + 0.5) * gradient.width / ramp.size() - 0.5, 0.0,
                                  static_cast<double>(gradient.width - 1));
        const auto left = static_cast<size_t>(x), right = std::min(left + 1, size_t{gradient.width - 1});
        for (size_t channel = 0; channel < 4; ++channel)
            ramp[i][channel] = static_cast<uint8_t>(std::lround(std::lerp(
                static_cast<double>(gradient.rgba[left * 4 + channel]),
                static_cast<double>(gradient.rgba[right * 4 + channel]), x - left)));
    }
    for (size_t i = 0; i < mix.rgba.size(); i += 4)
        std::ranges::copy(ramp[mix.rgba[i]], mix.rgba.begin() + i);
    return mix;
}

Scene textured_surface(Mesh mesh, Texture texture) {
    Scene result{};
    mesh.texture = 0;
    result.meshes.push_back(std::move(mesh));
    result.textures.push_back(std::move(texture));
    return result;
}

Texture design_texture(std::span<const uint8_t> pixels) {
    constexpr uint32_t side = 32;
    if (pixels.size() != side * side * 4) throw std::invalid_argument("invalid live design dimensions");
    return {side, side, {pixels.begin(), pixels.end()}, false, true};
}

constexpr uint32_t no_particle_section = UINT32_MAX;
constexpr uint64_t particle_section_bytes = 32;

struct ParticleSection {
    uint64_t offset, end, data, attributes;
    uint32_t child, next;
    uint16_t count;
};

struct ParticleTexture {
    uint64_t identifier = reaction_particles::no_binding;
    std::string_view name;
    uint32_t sampling{};
    bool operator==(const ParticleTexture&) const = default;
};

struct ParticleEmitter {
    ParticleSection section;
    std::array<ParticleTexture, 3> textures;
    uint64_t primitive;
};

template <size_t Count>
std::array<float, Count> particle_values(const BinaryView& file, uint64_t offset) {
    std::array<float, Count> result{};
    for (size_t i = 0; i < Count; ++i) {
        result[i] = file.f32(offset + 4 * i);
        if (!std::isfinite(result[i])) throw std::invalid_argument("nonfinite particle attribute");
    }
    return result;
}

class ParticleFile {
public:
    explicit ParticleFile(Bytes archive) : file_(member(archive)) {
        if (file_.size() < 0x40 || !file_.is(0, "VFXB    ") || file_.u16(10) != 0x26 ||
            file_.u16(12) != 0xfeff || file_.u32(0x1c) != file_.size())
            throw std::invalid_argument("unsupported particle file header");
        std::map<std::string_view, ParticleSection> top;
        for (const auto section : sections(file_.u16(0x16), file_.size())) {
            const auto spelling = file_.bytes(section.offset, 4);
            const std::string_view type(reinterpret_cast<const char*>(spelling.data()), 4);
            if (!top.try_emplace(type, section).second) throw std::invalid_argument("duplicate particle file section");
        }
        const auto emitters = top.find("ESTA"), textures = top.find("GRTF");
        if (emitters == top.end() || textures == top.end() || !emitters->second.count || textures->second.count != 1)
            throw std::invalid_argument("particle file is missing the emitter or texture library");
        const auto& sets = emitters->second;
        std::set<std::string_view> names;
        for (const auto group : sections(sets.offset + sets.child, sets.end, sets.count)) {
            if (!file_.is(group.offset, "ESET") || group.data != group.offset + 0x20 || group.offset + 0x70 > group.end)
                throw std::invalid_argument("invalid particle emitter set");
            const auto name = resource_name(group.data + 0x10, group.offset + 0x70);
            if (!names.insert(name).second) throw std::invalid_argument("duplicate particle emitter name");
            groups_.emplace_back(name, group);
        }
        texture_names(textures->second);
        if (const auto primitive = top.find("PRMA"); primitive != top.end()) primitives_ = primitive->second;
        if (const auto models = top.find("G3PR"); models != top.end()) primitive_models_ = models->second;
        const auto library = textures->second;
        if (library.data < library.offset + particle_section_bytes || library.data >= library.end ||
            !file_.is(library.data, "BNTX"))
            throw std::invalid_argument("invalid particle BNTX offset");
        const auto bntx_size = file_.u32(library.data + 0x1c);
        scan_textures(file_.bytes(library.data, bntx_size), textures_);
        if (textures_.empty()) throw std::invalid_argument("missing particle BNTX textures");
    }

    std::string_view name(uint32_t ordinal) const {
        if (ordinal >= groups_.size()) throw std::invalid_argument("invalid particle effect ordinal");
        return groups_[ordinal].first;
    }

    std::vector<ParticleEmitter> emitters(uint32_t ordinal) const {
        name(ordinal);
        const auto& group = groups_[ordinal].second;
        constexpr std::array<uint64_t, 3> bindings{0xa40, 0xa60, 0xa80};
        std::vector<ParticleEmitter> result;
        for (const auto part : sections(group.offset + group.child, group.end, group.count)) {
            if (!file_.is(part.offset, "EMTR") || part.data < part.offset + particle_section_bytes ||
                part.data + bindings.back() + 12 > part.attributes || part.attributes > part.end)
                throw std::invalid_argument("invalid particle emitter");
            ParticleEmitter emitter{part, {}, file_.u64(part.data + 0x8c0)};
            for (size_t i = 0; i < bindings.size(); ++i) {
                const auto offset = part.data + bindings[i];
                const auto id = file_.u64(offset);
                if (id == reaction_particles::no_binding) continue;
                const auto name = texture_names_.find(id);
                if (name == texture_names_.end()) throw std::invalid_argument("unknown emitter texture");
                emitter.textures[i] = {id, name->second, file_.u32(offset + 8)};
            }
            result.push_back(emitter);
        }
        return result;
    }

    const TextureRecord& texture(std::string_view name) const {
        const TextureRecord* found = nullptr;
        for (const auto& texture : textures_) {
            if (texture.name != name) continue;
            if (found) throw std::invalid_argument("duplicate particle texture");
            found = &texture;
        }
        if (!found) throw std::invalid_argument("missing particle texture " + std::string(name));
        return *found;
    }

    uint32_t emitter_program(const ParticleEmitter& emitter) const {
        return file_.u32(emitter.section.data + 0x954);
    }

    uint64_t emitter_model(const ParticleEmitter& emitter) const {
        return file_.u64(emitter.section.data + 0x910);
    }

    void validate_swimming_wake(const ParticleEmitter& emitter, const swimming_wake::Layer& layer) const {
        using namespace swimming_wake;
        const auto resource = emitter.section.data;
        const bool sheet = layer.surface == Surface::sheet;
        const auto& [primary, detail, intensity] = emitter.textures;
        if (emitter_program(emitter) != layer.program || emitter.primitive != no_binding ||
            file_.u32(resource + 0x958) != UINT32_MAX || file_.u8(resource + 0x792) != layer.mode ||
            file_.u64(resource + 0x910) != model_binding(layer) ||
            primary.identifier != layer.texture || primary.sampling != layer.sampling ||
            detail.identifier != detail_binding(layer) ||
            intensity.identifier != (sheet ? splash_intensity : no_binding) ||
            (is_depth_ring(layer.surface) && detail.sampling !=
                (layer.surface == Surface::shore_ring ? 0x0101u : 0x0202u)) ||
            (sheet && (detail.sampling != 0x0101 || intensity.sampling != 0x0201)))
            throw std::invalid_argument("unexpected swimming wake emitter bindings");
    }

    void validate_river_ripple(const ParticleEmitter& emitter, const river_ripples::Layer& layer) const {
        using namespace river_ripples;
        const auto resource = emitter.section.data;
        const auto& [primary, secondary, unused] = emitter.textures;
        if (emitter_program(emitter) != layer.program || emitter.primitive != unbound ||
            file_.u64(resource + 0x910) != (layer.geometry ? layer.geometry->id : unbound) ||
            file_.u32(resource + 0x958) != UINT32_MAX || file_.u8(resource + 0x792) != 0 ||
            primary.identifier != primary_texture || primary.sampling != 0x0202 ||
            secondary.identifier != layer.secondary_texture || secondary.sampling != 0x0101 ||
            unused.identifier != unbound)
            throw std::invalid_argument("unexpected river ripple emitter bindings");
        if (layer.primary_palette()) {
            const auto count = file_.u32(resource + 0x60);
            if (!count || count > 8) throw std::invalid_argument("invalid river ripple palette count");
            for (uint32_t i = 0; i < count; ++i) {
                const auto color = particle_values<4>(file_, resource + 0x3c0 + i * 16);
                if (color[3] != 0.f || std::ranges::any_of(color, [](float value) { return value < 0.f; }))
                    throw std::invalid_argument("invalid river ripple birth palette");
            }
        }
    }

    void validate_fountain(const ParticleEmitter& emitter, const fountain_effects::Material& material) const {
        const auto data = emitter.section.data;
        if (emitter.primitive != material.emission_mesh || emitter_program(emitter) != material.program ||
            (material.index_count && file_.u64(data + 0x910) != material.model_id))
            throw std::invalid_argument("unexpected fountain particle geometry");
        const bool jet = material.index_count != 0;
        const std::array<uint32_t, 3> addressing = material.layer == fountain_effects::Layer::column ?
            std::array{0x01000101u, 0x0101u, 0x0101u} : std::array{jet ? 0x0101u : 0u, 0x0101u, 0x01000101u};
        for (size_t i = 0; i < material.textures.size(); ++i) {
            const auto& binding = emitter.textures[i];
            if (binding.identifier != material.texture_ids[i] || binding.name != material.textures[i] ||
                (binding.identifier != fountain_effects::unbound && binding.sampling != addressing[i]))
                throw std::invalid_argument("unexpected fountain particle texture binding");
        }
    }

    std::array<float, 2> origin(const ParticleEmitter& emitter) const {
        return particle_values<2>(file_, emitter.section.data + 0xd0);
    }

    void validate_furnishing_impact(const ParticleEmitter& emitter, uint32_t program, bool ring) const {
        const auto& [first, second, third] = emitter.textures;
        using namespace furnishing_flow;
        if (emitter.primitive != reaction_particles::no_binding || file_.u32(emitter.section.data + 0x954) != program ||
            first.identifier != (ring ? ring_noise : splash_mask) || first.sampling != 0x0101 ||
            second.identifier != (ring ? ring_mask : reaction_particles::no_binding) ||
            (ring ? second.sampling != 0 : file_.u64(emitter.section.data + 0x910) != splash_model_id) ||
            third.identifier != reaction_particles::no_binding)
            throw std::invalid_argument("unexpected furnishing impact particle binding");
    }

    void validate_furnishing_steam(const ParticleEmitter& emitter) const {
        using namespace furnishing_flow;
        const auto data = emitter.section.data;
        const auto& [noise, mask, unused] = emitter.textures;
        if (emitter.primitive != reaction_particles::no_binding || file_.u32(data + 0x954) != steam_program ||
            noise.identifier != steam_noise || noise.sampling != 0x0101 || mask.identifier != steam_mask ||
            mask.sampling != 0x0202 || unused.identifier != reaction_particles::no_binding ||
            particle_values<4>(file_, data + 0x2d0) != std::array{1.f, 1.f, .01f, .01f} ||
            particle_values<4>(file_, data + 0x2e0) != std::array{.1f, .1f, 0.f, 0.f} ||
            particle_values<4>(file_, data + 0x3a0) != std::array{0.f, 0.f, 1.f, 1.f} ||
            particle_values<4>(file_, data + 0x440) != std::array{.025f, .025f, .025f, .25f} ||
            particle_values<4>(file_, data + 0x450) != std::array{.25f, .25f, .25f, 1.f} ||
            particle_values<4>(file_, data + 0x550) != std::array{.1f, .1f, .1f, .26f} ||
            particle_values<4>(file_, data + 0x560) != std::array{.1f, .1f, .1f, .69f})
            throw std::invalid_argument("unexpected furnishing steam particle binding");
    }

    Bytes furnishing_flow_model(const ParticleEmitter& emitter, const furnishing_flow::Effect& effect,
                                bool shutting_off) const {
        const auto origin = emitter.section.data;
        using namespace furnishing_flow;
        if (!primitive_models_ || primitive_models_->count != 1 ||
            emitter.primitive != reaction_particles::no_binding || file_.u64(origin + 0x910) != effect.model_id ||
            file_.u32(origin + 0x954) != (shutting_off ? shutoff_program : program))
            throw std::invalid_argument("unexpected furnishing flow particle model");
        for (size_t slot = 0; slot < emitter.textures.size(); ++slot) {
            const auto& texture = emitter.textures[slot];
            const bool tail_mask = shutting_off && slot == 2;
            if (texture.name != (tail_mask ? "gradation" : textures[slot]) ||
                texture.identifier != (tail_mask ? shutoff_mask : texture_ids[slot]) ||
                texture.sampling != (tail_mask ? 0x0202 : sampling[slot]))
                throw std::invalid_argument("unexpected furnishing flow particle texture");
        }
        if (shutting_off && (particle_values<4>(file_, origin + 0x360) != std::array{0.f, -.18f, 0.f, .75f} ||
                             particle_values<4>(file_, origin + 0x390) != std::array{0.f, std::numbers::pi_v<float>, 0.f, 0.f}))
            throw std::invalid_argument("unexpected furnishing shutoff mask transform");
        return embedded_model(effect.model_index, effect.model_id);
    }

    Bytes embedded_model(uint32_t model_index, uint64_t model_id) const {
        if (!primitive_models_ || primitive_models_->count != 1)
            throw std::invalid_argument("missing embedded particle model library");
        const auto& models = *primitive_models_;
        const auto table = section_at(models.offset + models.child, models.end);
        const auto member = models.data;
        if (!file_.is(table.offset, "G3NT") || table.data != table.offset + particle_section_bytes ||
            table.child != no_particle_section || table.end + particle_section_bytes > member ||
            !file_.is(member, "FRES") || file_.size() - member < 0xde)
            throw std::invalid_argument("invalid particle model library");
        const auto size = file_.u32(member + 0x1c);
        const auto model_count = file_.u16(member + 0xdc);
        const auto entry = table.data + static_cast<uint64_t>(model_index) * 24;
        const auto following = model_index + 1 == model_count ? 0u : 24u;
        if (size < 0xde || member + size != models.offset + models.next || model_index >= model_count ||
            table.end + particle_section_bytes - table.data != 24ull * model_count ||
            file_.u64(entry) != model_id || file_.u32(entry + 8) != following || file_.u32(entry + 12) != 8)
            throw std::invalid_argument("embedded particle model does not match its authored binding");
        return file_.bytes(member, size);
    }

    Bytes cheek_model(const ParticleEmitter& emitter, const reaction_particles::AuthoredBillboard& profile) const {
        const auto data = emitter.section.data;
        if (file_.u32(data + 0x954) != profile.program || file_.u64(data + 0x910) != reaction_particles::angry_cheek_model)
            throw std::invalid_argument("unexpected Outraged cheek model binding");
        return embedded_model(reaction_particles::angry_cheek_model_index, reaction_particles::angry_cheek_model);
    }

    void validate_chimney_smoke(const ParticleEmitter& emitter) const {
        using namespace chimney_smoke;
        const auto data = emitter.section.data;
        if (emitter.primitive != reaction_particles::no_binding || file_.u32(data + 0x954) != program ||
            file_.f32(data + 0x5f4) != depth_fade || file_.f32(data + 0x740) != distance_limit ||
            particle_values<4>(file_, data + 0x100) != std::array{.2f, .2f, 0.f, 0.f} ||
            particle_values<4>(file_, data + 0x2e0) != std::array{.3f, .3f, 0.f, 0.f})
            throw std::invalid_argument("unexpected authored chimney smoke material");
        for (size_t i = 0; i < textures.size(); ++i) {
            const auto& binding = emitter.textures[i];
            if (binding.name != textures[i] || binding.identifier != texture_ids[i] || binding.sampling != sampling[i])
                throw std::invalid_argument("unexpected authored chimney smoke texture binding");
        }
    }

    float flame_fade(const ParticleEmitter& emitter, const furnishing_flame::Effect& effect) const {
        const auto data = emitter.section.data;
        const bool outdoor = effect.style != furnishing_flame::Style::fireplace;
        const bool campfire = effect.style == furnishing_flame::Style::campfire;
        const auto fade = file_.f32(data + 0x688);
        if (emitter.primitive != reaction_particles::no_binding || file_.u32(data + 0x954) != effect.program ||
            file_.u32(data + 0x92c) != 100 || file_.u32(data + 0x934) != (campfire ? 20u : 240u) ||
            std::abs(fade - (outdoor ? 4.2887f : 8.f)) > 0.00001f ||
            file_.f32(data + 0x680) != (outdoor ? .29f : .44f) || file_.f32(data + 0x684) != .4424f ||
            particle_values<2>(file_, data + 0x330) != (campfire ? std::array{1.5f, 1.25f} : std::array{1.f, .8f}) ||
            particle_values<4>(file_, data + 0x3c0) != std::array{0.5f, 0.f, 1.f, 0.f} ||
            particle_values<4>(file_, data + 0x4c0) != std::array{.25f, campfire ? 4.f : 0.f, outdoor ? .075f : .825f, 0.f})
            throw std::invalid_argument("unexpected authored flame material for " + std::string(effect.name));
        return fade;
    }

    struct BillboardAtlas {
        uint32_t columns, rows;
        float u_scale, v_scale;
    };

    BillboardAtlas billboard_atlas_grid(const ParticleEmitter& emitter,
                                        const reaction_particles::AuthoredBillboard& profile) const {
        const auto data = emitter.section.data;
        const auto uv_offset = particle_values<4>(file_, data + 0x2c0);
        const auto uv_scale = particle_values<4>(file_, data + 0x2e0);
        const auto& spark = profile.tumbling_spark;
        // Paper places its cutout inside the centered authored UV window.
        const auto direct_uv = profile.tumbling_paper ?
            uv_offset == std::array{0.f, .003f, 0.f, 0.f} && uv_scale == std::array{.39f, .39f, 0.f, 0.f} &&
                particle_values<4>(file_, data + 0x2f0) == std::array{0.f, std::numbers::pi_v<float> * .5f, 0.f, 0.f} :
            uv_offset == std::array{0.f, 0.f, 0.f, 0.f} &&
                uv_scale == std::array{spark ? spark->uv_scale : profile.mirror_u ? -1.f : 1.f,
                                       spark ? spark->uv_scale : 1.f, 0.f, 0.f};
        if (file_.u32(data + 0x954) != profile.program ||
            particle_values<4>(file_, data + 0x2d0) != std::array{0.f, 0.f, 0.f, 0.f} || !direct_uv)
            throw std::invalid_argument("unsupported patterned billboard UV program");
        const auto grid = particle_values<2>(file_, data + 0x308);
        if (grid != std::array{float(profile.columns), float(profile.rows)})
            throw std::invalid_argument("invalid patterned billboard atlas grid");
        if (spark && spark->random_tile) {
            const auto delta = spark->uv_scale - 1.f;
            return {profile.columns, profile.rows, 1.f + delta * grid[0], 1.f + delta * grid[1]};
        }
        return {profile.columns, profile.rows, std::abs(uv_scale[0]), uv_scale[1]};
    }

    SoftDepthMaterial billboard_soft_depth(const ParticleEmitter& emitter, bool unlit_pigment = false) const {
        const auto data = emitter.section.data;
        const auto reference = particle_values<1>(file_, data + 0x5e8).front();
        const auto range = particle_values<1>(file_, data + 0x5f4).front();
        if (reference < 0 || reference > 1 || range < 0 || (!unlit_pigment && range == 0))
            throw std::invalid_argument("invalid soft billboard opacity data");
        return {.fade_range = range, .alpha_reference = reference, .optical_density = !unlit_pigment,
                .unlit_pigment = unlit_pigment};
    }

    template <size_t Size>
    std::array<float, Size> reaction_values(const ParticleEmitter& emitter, uint32_t offset) const {
        return particle_values<Size>(file_, emitter.section.data + offset);
    }

    // The emitter's lighting block (resource + 0xb30) feeds the stock effect programs'
    // c13 bank. The shaders read only its second lane, which floors the sun incidence of
    // lit particles. A value outside the incidence range keeps the unfloored light.
    float incidence_floor(const ParticleEmitter& emitter) const {
        const float floor = reaction_values<2>(emitter, 0xb30)[1];
        return floor >= 0.f && floor <= 1.f ? floor : 0.f;
    }

    SoftDepthMaterial scare_material(const ParticleEmitter& emitter, const reaction_particles::AuthoredBillboard& profile) const {
        using reaction_particles::ScareLayer;
        if (file_.u32(emitter.section.data + 0x954) != profile.program ||
            reaction_values<1>(emitter, 0xdc).front() != profile.depth_offset)
            throw std::invalid_argument("unexpected scare billboard program or depth offset");
        if (profile.scare == ScareLayer::aura) {
            auto material = billboard_soft_depth(emitter, true);
            material.multiply_tint = true;
            return material;
        }
        const auto range = reaction_values<1>(emitter, 0x5e0).front();
        const bool optical = profile.scare == ScareLayer::face_shade;
        if (range <= 0.f || range > 8.f) throw std::invalid_argument("invalid forehead overlay distance");
        return {.fade_range = range, .alpha_reference = 0.f, .optical_density = optical,
                .unlit_pigment = !optical, .near_surface = true, .multiply_tint = !optical};
    }

    bool billboard_glow_uv(const ParticleEmitter& emitter) const {
        const auto data = emitter.section.data;
        return particle_values<4>(file_, data + 0x310) == std::array{0.f, 0.f, 0.f, 0.f} &&
               particle_values<4>(file_, data + 0x320) == std::array{0.f, 0.f, 0.f, 0.f} &&
               particle_values<4>(file_, data + 0x330) == std::array{1.f, 1.f, 0.f, 0.f} &&
               particle_values<4>(file_, data + 0x340) == std::array{0.f, 0.f, 0.f, 0.f} &&
               particle_values<2>(file_, data + 0x358) == std::array{1.f, 1.f};
    }

    struct SmokeMaskControls {
        std::array<float, 2> scale, scroll;
        std::array<float, 4> spin, cutoff_begin, cutoff_end;
        float lifetime;
    };

    SmokeMaskControls smoke_mask_controls(const ParticleEmitter& emitter, uint32_t program) const {
        const auto data = emitter.section.data;
        const auto uv = [&](uint32_t offset) { return particle_values<4>(file_, data + offset); };
        const auto scroll = uv(0x2d0);
        const auto scale = uv(0x2e0);
        const auto spin = uv(0x340);
        const auto begin = uv(0x440), end = uv(0x450);
        const auto lifetime = particle_values<1>(file_, data + 0xe8).front();
        if (file_.u32(data + 0x954) != program || uv(0x2c0) != std::array{0.f, 0.f, 0.f, 0.f} ||
            scroll[0] != 0.f || scroll[1] != 0.f || scale[0] <= 0.f || scale[1] <= 0.f ||
            scale[2] != 0.f || scale[3] != 0.f || uv(0x2f0) != std::array{0.f, 0.f, 0.f, 0.f} ||
            uv(0x310) != std::array{0.f, 0.f, 0.f, 0.f} || uv(0x320) != std::array{0.f, 0.f, 0.f, 0.f} ||
            uv(0x330) != std::array{1.f, 1.f, 0.f, 0.f} || spin[1] != 0.f || spin[3] != 0.f ||
            particle_values<2>(file_, data + 0x308) != std::array{1.f, 1.f} ||
            particle_values<2>(file_, data + 0x358) != std::array{1.f, 1.f} ||
            !(0.f <= begin[3] && begin[3] < end[3] && end[3] <= 1.f) || lifetime <= 0.f)
            throw std::invalid_argument("unsupported layered smoke UV or threshold curves");
        return {{scale[0], scale[1]}, {scroll[2], scroll[3]}, spin, begin, end, lifetime};
    }

    struct TearMaskControls {
        std::array<float, 2> scale, scale_rate, seed_range, noise_offset, mask_offset, distortion;
    };

    TearMaskControls tear_mask_controls(const ParticleEmitter& emitter, uint32_t program) const {
        const auto data = emitter.section.data;
        const auto position = particle_values<4>(file_, data + 0x2c0);
        const auto random = particle_values<4>(file_, data + 0x2d0);
        const auto scale = particle_values<4>(file_, data + 0x2e0);
        const auto mask = particle_values<4>(file_, data + 0x310);
        const auto strength = particle_values<2>(file_, data + 0x100);
        if (file_.u32(data + 0x954) != program || position[0] != 0.f || position[1] != (program == 0x3c7 ? .03f : 0.f) ||
            random[0] != .5f || random[1] != .5f || scale[2] != 0.f || scale[3] != 0.f ||
            mask[0] != 0.f || mask[1] != 0.f || mask[3] != 0.f ||
            particle_values<2>(file_, data + 0x330) != std::array{1.f, 1.f} ||
            strength != std::array{.1f, .1f} || file_.u32(data + 0x74) != 4u)
            throw std::invalid_argument("unsupported animated tear opacity inputs");
        for (size_t key = 0; key < 4; ++key)
            if (particle_values<1>(file_, data + 0x680 + 16 * key).front() != 1.f)
                throw std::invalid_argument("unsupported animated tear warp strength");
        return {{scale[0], scale[1]}, {random[2], random[3]}, {random[0], random[1]},
                {position[0] - position[2], position[1] + position[3]}, {-mask[2], mask[3]}, strength};
    }

    std::array<std::array<float, 3>, 2> palette(const ParticleEmitter& emitter) const {
        return {particle_values<3>(file_, emitter.section.data + 0x9f0),
                particle_values<3>(file_, emitter.section.data + 0xa00)};
    }

    std::pair<std::array<std::array<float, 3>, 2>, float> billboard_palette(
        const ParticleEmitter& emitter, uint32_t keys) const {
        if (!keys) return {palette(emitter), -1.f};
        const auto data = emitter.section.data;
        const auto start_primary = particle_values<4>(file_, data + 0x3c0);
        const auto end_primary = particle_values<4>(file_, data + 0x3d0);
        const auto start_secondary = particle_values<4>(file_, data + 0x4c0);
        const auto end_secondary = particle_values<4>(file_, data + 0x4d0);
        if (keys != 2 || file_.u32(data + 0x68) != keys || start_primary[3] != start_secondary[3] ||
            end_primary != end_secondary || end_primary[3] <= start_primary[3] ||
            end_primary[0] != end_primary[1] || end_primary[0] != end_primary[2] ||
            end_primary[0] < 0.f || end_primary[0] > 1.f)
            throw std::invalid_argument("unsupported billboard palette transition");
        return {{{{start_primary[0], start_primary[1], start_primary[2]},
                  {start_secondary[0], start_secondary[1], start_secondary[2]}}}, end_primary[0]};
    }

    bool simple_billboard(const ParticleEmitter& emitter) const {
        const auto& [primary, secondary, tertiary] = emitter.textures;
        const auto& part = emitter.section;
        const auto zeroes = [&](uint64_t offset, uint64_t count) {
            return std::ranges::all_of(file_.bytes(part.data + offset, count), [](uint8_t byte) { return byte == 0; });
        };
        return emitter.primitive == reaction_particles::no_binding && !primary.name.empty() && secondary.name.empty() &&
               tertiary.name.empty() && (primary.sampling == 0 || primary.sampling == 0x0101 || primary.sampling == 0x0202) &&
               part.data + 0xac4 <= part.attributes && zeroes(0xa50, 16) && zeroes(0xaa0, 0x24);
    }

    Mesh primitive(uint64_t identifier) const {
        if (!primitives_ || !primitives_->count) throw std::invalid_argument("missing particle primitive library");
        const auto& library = *primitives_;
        const auto limit = library.end + particle_section_bytes;
        if (limit > file_.size()) throw std::invalid_argument("particle primitive library exceeds its file");
        for (const auto part : sections(library.offset + library.child, limit, library.count)) {
            const auto end = part.end + particle_section_bytes;
            if (!file_.is(part.offset, "PRIM") || part.data != part.offset + particle_section_bytes ||
                part.data + 0x54 > end || end > limit ||
                (part.next != no_particle_section && end > part.offset + part.next))
                throw std::invalid_argument("invalid particle primitive");
            if (file_.u64(part.data) == identifier) return primitive_mesh(part.data, end);
        }
        throw std::invalid_argument("unknown particle primitive");
    }

private:
    static Bytes member(Bytes archive) {
        Bytes particle;
        for (const auto& entry : archive_members(archive)) {
            if (entry.name != "Particle.Nin_NX_NVN.ptcl") continue;
            if (!particle.empty()) throw std::invalid_argument("duplicate particle archive member");
            particle = entry.data;
        }
        if (particle.empty()) throw std::invalid_argument("missing particle archive member");
        return particle;
    }

    ParticleSection section_at(uint64_t offset, uint64_t limit) const {
        if (offset > limit || particle_section_bytes > limit - offset)
            throw std::invalid_argument("particle section header exceeds its container");
        const auto size = file_.u32(offset + 4);
        if (size > limit - offset) throw std::invalid_argument("particle section exceeds its container");
        return {offset, offset + size, offset + file_.u32(offset + 20), offset + file_.u32(offset + 16),
                file_.u32(offset + 8), file_.u32(offset + 12), file_.u16(offset + 28)};
    }

    std::vector<ParticleSection> sections(uint64_t offset, uint64_t limit, std::optional<size_t> count = {}) const {
        std::vector<ParticleSection> result;
        while (!count || result.size() < *count) {
            const auto section = section_at(offset, limit);
            result.push_back(section);
            if (section.next == no_particle_section) {
                if (count && result.size() != *count) throw std::invalid_argument("incomplete particle section list");
                break;
            }
            if (section.next < particle_section_bytes || section.next > limit - offset)
                throw std::invalid_argument("invalid particle section link");
            offset += section.next;
        }
        return result;
    }

    std::string_view resource_name(uint64_t offset, uint64_t limit) const {
        const auto bytes = file_.bytes(offset, limit - offset);
        const auto end = std::ranges::find(bytes, uint8_t{0});
        const std::string_view name(reinterpret_cast<const char*>(bytes.data()), end - bytes.begin());
        constexpr std::string_view alphabet = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.-";
        if (name.empty() || end == bytes.end() || name.find_first_not_of(alphabet) != std::string_view::npos)
            throw std::invalid_argument("invalid particle resource name");
        return name;
    }

    void texture_names(const ParticleSection& library) {
        const auto table = section_at(library.offset + library.child, library.end);
        const auto limit = table.end + particle_section_bytes;
        if (!file_.is(table.offset, "GTNT") || table.child != no_particle_section ||
            table.data != table.offset + particle_section_bytes || limit > library.end)
            throw std::invalid_argument("invalid particle texture-name table");
        auto cursor = table.data;
        while (cursor + 16 <= limit) {
            const auto id = file_.u64(cursor);
            const auto following = file_.u32(cursor + 8), length = file_.u32(cursor + 12);
            const auto end = following ? cursor + following : limit;
            if (!length || length > 128 || end > limit || cursor + 16 + length > end)
                throw std::invalid_argument("invalid particle texture-name record");
            if (!texture_names_.try_emplace(id, resource_name(cursor + 16, cursor + 16 + length)).second)
                throw std::invalid_argument("duplicate particle texture identifier");
            cursor = end;
        }
        if (cursor != limit || texture_names_.empty()) throw std::invalid_argument("incomplete particle texture names");
    }

    Mesh primitive_mesh(uint64_t data, uint64_t end) const {
        const auto count = file_.u32(data + 8), uv_count = file_.u32(data + 0x28);
        const auto indices = file_.u32(data + 0x38);
        const auto positions = file_.u32(data + 0x3c), uv = file_.u32(data + 0x4c), triangles = file_.u32(data + 0x50);
        if (count < 3 || count > 4096 || count != uv_count || file_.u32(data + 12) != 3 ||
            file_.u32(data + 0x2c) != 2 || indices < 3 || indices > 6 * count || indices % 3 ||
            positions < 0x54 || positions + 16ull * count > uv || uv + 16ull * count > triangles ||
            data + triangles + 4ull * indices > end)
            throw std::invalid_argument("invalid particle primitive buffers");
        Mesh mesh;
        mesh.positions.reserve(count);
        mesh.texcoords.reserve(count);
        mesh.indices.reserve(indices);
        for (uint64_t i = 0; i < count; ++i) {
            mesh.positions.push_back(particle_values<3>(file_, data + positions + 16 * i));
            mesh.texcoords.push_back(particle_values<2>(file_, data + uv + 16 * i));
        }
        for (uint64_t i = 0; i < indices; ++i) {
            const auto index = file_.u32(data + triangles + 4 * i);
            if (index >= count) throw std::invalid_argument("particle primitive index exceeds its vertices");
            mesh.indices.push_back(index);
        }
        return mesh;
    }

    BinaryView file_;
    std::vector<std::pair<std::string_view, ParticleSection>> groups_;
    std::map<uint64_t, std::string_view> texture_names_;
    std::vector<TextureRecord> textures_;
    std::optional<ParticleSection> primitives_;
    std::optional<ParticleSection> primitive_models_;
};

bool particle_opacity_mask(const TextureRecord& texture) {
    return texture.file.u32(texture.info + 0x1c) == 0x1d01 &&
           texture.file.u32(texture.info + 0x58) == 0x02020202;
}

bool particle_gray_alpha(const TextureRecord& texture) {
    return texture.file.u32(texture.info + 0x1c) == 0x1e01 &&
           texture.file.u32(texture.info + 0x58) == 0x03020202;
}

Texture particle_image(const TextureRecord& source, bool white_mask, uint32_t level = 0) {
    auto result = decode_color(source, false, level);
    result.clamp = true;
    const auto encoding = source.file.u32(source.info + 0x1c);
    result.srgb = (encoding & 0xff) == 6;
    const auto mapping = source.file.bytes(source.info + 0x58, 4);
    if (std::ranges::any_of(mapping, [](uint8_t channel) { return channel > 5; }))
        throw std::invalid_argument("invalid particle texture swizzle");
    for (size_t i = 0; i < result.rgba.size(); i += 4) {
        auto* rgba = result.rgba.data() + i;
        const std::array<uint8_t, 6> channels{0, 255, rgba[0], rgba[1], rgba[2], rgba[3]};
        for (size_t channel = 0; channel < mapping.size(); ++channel)
            rgba[channel] = white_mask && channel < 3 ? uint8_t{255} : channels[mapping[channel]];
    }
    return result;
}

Texture particle_mip_image(const TextureRecord& source, bool clamp, bool white_mask = false) {
    auto image = particle_image(source, white_mask);
    const auto levels = source.file.u16(source.info + 0x16);
    if (!levels || levels > std::bit_width(std::max(image.width, image.height)))
        throw std::invalid_argument("unexpected particle mip count");
    for (uint32_t level = 1; level < levels; ++level)
        image.lower_mips.push_back(particle_image(source, white_mask, level).rgba);
    image.clamp = clamp;
    return image;
}

float particle_mask_sample(const Texture& layer, float u, float v, bool repeat = false, uint32_t channel = 3) {
    const auto position = [repeat](float coord, uint32_t dimension) {
        const auto texel = coord * dimension - .5f;
        if (!repeat) return std::clamp(texel, 0.f, float(dimension - 1));
        return texel - std::floor(texel / dimension) * dimension;
    };
    const float x = position(u, layer.width);
    const float y = position(v, layer.height);
    const auto x0 = std::min(uint32_t(x), layer.width - 1);
    const auto y0 = std::min(uint32_t(y), layer.height - 1);
    const auto x1 = repeat ? (x0 + 1) % layer.width : std::min(x0 + 1, layer.width - 1);
    const auto y1 = repeat ? (y0 + 1) % layer.height : std::min(y0 + 1, layer.height - 1);
    const auto opacity = [&](uint32_t a, uint32_t b) { return float(layer.rgba[4 * (size_t(b) * layer.width + a) + channel]); };
    return std::lerp(std::lerp(opacity(x0, y0), opacity(x1, y0), x - x0),
                     std::lerp(opacity(x0, y1), opacity(x1, y1), x - x0), y - y0);
}

Texture particle_star_glow(const Texture& star, const Texture& glow, float uv_scale) {
    auto result = star;
    for (uint32_t y = 0; y < result.height; ++y) {
        for (uint32_t x = 0; x < result.width; ++x) {
            const float u = (float(x) + .5f) / result.width;
            const float v = (float(y) + .5f) / result.height;
            const auto core = particle_mask_sample(star, std::fma(u - .5f, uv_scale, .5f), std::fma(v - .5f, uv_scale, .5f));
            // Both source masks contribute opacity in the stock fragment program.
            result.rgba[4 * (size_t(y) * result.width + x) + 3] =
                uint8_t(std::lround(std::min(255.f, core + particle_mask_sample(glow, u, v))));
        }
    }
    return result;
}

Texture particle_tear_mask(const Texture& noise, const Texture& circle,
                           const ParticleFile::TearMaskControls& controls, uint32_t material) {
    using namespace reaction_particles;
    const float age = (float(material / tear_seed_bands) + .5f) * tear_age_step;
    const float seed = ((float(material % tear_seed_bands) + .5f) / tear_seed_bands - .5f) * 2.f;
    const auto noise_uv = [&](float uv, size_t axis) {
        return (uv - .5f) * std::fma(age, controls.scale_rate[axis], controls.scale[axis]) +
               .5f + seed * controls.seed_range[axis] + controls.noise_offset[axis];
    };
    auto result = circle;
    for (uint32_t y = 0; y < result.height; ++y) {
        const float v = (float(y) + .5f) / result.height;
        for (uint32_t x = 0; x < result.width; ++x) {
            const float u = (float(x) + .5f) / result.width;
            const float displacement = particle_mask_sample(noise, noise_uv(u, 0), noise_uv(v, 1), true) * (2.f / 255.f) - 1.f;
            const float a = particle_mask_sample(circle, u + controls.mask_offset[0] + displacement * controls.distortion[0],
                                                   v + controls.mask_offset[1] + displacement * controls.distortion[1]);
            result.rgba[4 * (size_t(y) * result.width + x) + 3] = uint8_t(std::lround(a));
        }
    }
    return result;
}

Texture particle_smoke_mask(const Texture& smoke, const Texture& circle,
                            const ParticleFile::SmokeMaskControls& controls, uint32_t material) {
    using namespace reaction_particles;
    const float age = (float(material / smoke_seed_bands) + .5f) * smoke_age_step;
    const float seed = (float(material % smoke_seed_bands) + .5f) / smoke_seed_bands;
    // The particle is visible for a small part of its lifetime. Keep the two ROMFS masks at the
    // nearest motion phase and evaluate the final opacity curve continuously in the live producer.
    const float progress = age / controls.lifetime;
    const auto& first = controls.cutoff_begin;
    const auto& last = controls.cutoff_end;
    const float cutoff = std::lerp(first[0], last[0], std::clamp((progress - first[3]) / (last[3] - first[3]), 0.f, 1.f));
    const float angle = -std::fma(age, controls.spin[0], (1.f + seed) * controls.spin[2]);
    const float cosine = std::cos(angle), sine = std::sin(angle);
    constexpr uint32_t extent = 96;
    Texture result{.width = extent, .height = extent, .rgba = std::vector<uint8_t>(extent * extent * 4, 255), .clamp = true};
    for (uint32_t y = 0; y < extent; ++y) {
        const float v = (float(y) + .5f) / extent - .5f;
        for (uint32_t x = 0; x < extent; ++x) {
            const float u = (float(x) + .5f) / extent - .5f;
            const float smoke_u = (seed < .5f ? u : -u) * controls.scale[0] + .5f - age * controls.scroll[0];
            const float smoke_v = v * controls.scale[1] + .5f - age * controls.scroll[1];
            const float body = particle_mask_sample(smoke, smoke_u, smoke_v) / 255.f;
            const float edge = particle_mask_sample(circle, .5f + u * cosine + v * sine,
                                                     .5f - u * sine + v * cosine, false, 0) / 255.f;
            const float alpha = std::clamp((body * edge - cutoff) * 4.f, 0.f, 1.f);
            result.rgba[4 * (size_t(y) * extent + x) + 3] = uint8_t(std::lround(alpha * 255.f));
        }
    }
    return result;
}

template <size_t Size>
auto particle_curve(const ParticleFile& file, const ParticleEmitter& emitter, uint32_t offset,
                    uint32_t keys, float age) {
    const auto evaluate = [&](uint32_t key) { return file.reaction_values<4>(emitter, offset + key * 16); };
    auto before = evaluate(0);
    for (uint32_t key = 1; key < keys && age > before[3]; ++key) {
        const auto after = evaluate(key);
        if (age < after[3]) {
            if (!(after[3] > before[3])) throw std::invalid_argument("invalid scare curve time");
            const float t = (age - before[3]) / (after[3] - before[3]);
            for (size_t channel = 0; channel < Size; ++channel)
                before[channel] = std::lerp(before[channel], after[channel], t);
            break;
        }
        before = after;
    }
    return before;
}

Texture particle_scare_aura(const ParticleFile& file, const ParticleEmitter& emitter, const Texture& smoke,
                            const Texture& splash, const Texture& noise, uint32_t material) {
    using namespace reaction_particles;
    const float progress = (float(material / scare_aura_mirrors) + .5f) / scare_aura_phases;
    const auto mirrors = material % scare_aura_mirrors;
    const bool mirror_u = mirrors & 1u;
    const bool mirror_v = mirrors & 2u;
    const float seed_u = mirror_u ? .75f : .25f;
    auto result = smoke;
    const float first = particle_curve<1>(file, emitter, 0x440, 4, progress)[0];
    const float second = particle_curve<1>(file, emitter, 0x540, 4, progress)[0];
    const float gain = particle_curve<1>(file, emitter, 0x680, 4, progress)[0];
    const auto splash_scale = file.reaction_values<2>(emitter, 0x330);
    const auto splash_scale_rate = file.reaction_values<2>(emitter, 0x328);
    const auto splash_scroll = file.reaction_values<2>(emitter, 0x310);
    const auto splash_spin = file.reaction_values<4>(emitter, 0x340);
    const auto noise_scale = file.reaction_values<2>(emitter, 0x380);
    const auto noise_offset = file.reaction_values<4>(emitter, 0x360);
    const auto noise_range_and_rate = file.reaction_values<4>(emitter, 0x370);
    // The live Scare action overrides the emitter's template lifetime to 65 ticks.
    const float ticks = progress * 65.f;
    const float angle = -std::fma(ticks, splash_spin[0], std::fma(seed_u + 1.f, splash_spin[2], splash_spin[1]));
    const float sine = std::sin(angle), cosine = std::cos(angle);
    const auto splash_u = std::fma(ticks, splash_scale_rate[0], splash_scale[0]);
    const auto splash_v = std::fma(ticks, splash_scale_rate[1], splash_scale[1]);
    const auto noise_u = std::fma(ticks, noise_range_and_rate[2], noise_scale[0]);
    const auto noise_v = std::fma(ticks, noise_range_and_rate[3], noise_scale[1]);
    const float noise_x = .5f - noise_offset[2] - ticks * noise_offset[0];
    const float noise_y = .5f + noise_offset[3] + ticks * noise_offset[1] + (1.f - 2.f * seed_u) * noise_range_and_rate[1];
    for (uint32_t y = 0; y < result.height; ++y) {
        const float v = .5f - (float(y) + .5f) / result.height;
        for (uint32_t x = 0; x < result.width; ++x) {
            const float u = (float(x) + .5f) / result.width - .5f;
            const float outer = particle_mask_sample(splash, .5f + (u * cosine - v * sine) * splash_u - ticks * splash_scroll[0],
                                                     .5f - (u * sine + v * cosine) * splash_v + ticks * splash_scroll[1]) / 255.f;
            const float inner = particle_mask_sample(noise, noise_x + u * noise_u, noise_y - v * noise_v, true) / 255.f;
            const size_t alpha = 4 * (size_t(y) * result.width + x) + 3;
            const float coverage = particle_mask_sample(smoke, .5f + (mirror_u ? -u : u), .5f + (mirror_v ? v : -v)) / 255.f;
            // The original white-base transfer leaves uncovered pixels unchanged. Use its colored
            // contribution as native coverage, preserving the two independently thresholded masks.
            const float shade = coverage - std::clamp((outer - first) * 3.f, 0.f, 1.f) -
                                std::clamp((inner - second) * 3.f, 0.f, 1.f);
            result.rgba[alpha] = uint8_t(std::lround(std::clamp(shade * gain, 0.f, 1.f) * 255.f));
        }
    }
    return result;
}

Texture particle_forehead_strokes(const ParticleFile& file, const ParticleEmitter& emitter,
                                  const Texture& source, float progress) {
    auto image = source;
    const auto color = particle_curve<3>(file, emitter, 0x3c0, 4, progress);
    const float threshold = particle_curve<1>(file, emitter, 0x440, 2, progress)[0];
    const float gain = particle_curve<1>(file, emitter, 0x540, 2, progress)[0];
    for (size_t i = 0; i < image.rgba.size(); i += 4) {
        const float pigment = float(source.rgba[i]) / 255.f;
        const float opacity = std::clamp((float(source.rgba[i + 3]) / 255.f * gain) - threshold, 0.f, 1.f);
        for (size_t channel = 0; channel < 3; ++channel)
            image.rgba[i + channel] = uint8_t(std::lround(std::clamp(std::lerp(1.f, color[channel], pigment), 0.f, 1.f) * 255.f));
        image.rgba[i + 3] = uint8_t(std::lround(opacity * 255.f));
    }
    return image;
}

Texture particle_thought_cloud(const ParticleFile& file, const ParticleEmitter& emitter, const Texture& outline,
                               const Texture& watercolor, const Texture& noise, bool mirror, float progress, float base) {
    const float noise_weight = particle_curve<1>(file, emitter, 0x540, 5, progress)[0];
    const auto watercolor_scale = file.reaction_values<2>(emitter, 0x330);
    const auto noise_scale = file.reaction_values<2>(emitter, 0x380);
    auto result = outline;
    for (uint32_t y = 0; y < outline.height; ++y) {
        const float v = (float(y) + .5f) / outline.height - .5f;
        for (uint32_t x = 0; x < outline.width; ++x) {
            const float u = (float(x) + .5f) / outline.width - .5f;
            const float a = particle_mask_sample(watercolor, .5f + u * watercolor_scale[0],
                                                 .5f + v * watercolor_scale[1], false, 0);
            const float b = particle_mask_sample(noise, .5f + u * noise_scale[0], .5f + v * noise_scale[1], false, 0);
            const float weight = std::lerp(a, b, noise_weight) / 255.f;
            const auto i = (size_t(y) * outline.width + x) * 4;
            // The shader's optical palette transfer mixes around the neutral pigment in linear space.
            std::fill_n(result.rgba.begin() + i, 3, uint8_t(std::lround((base - (1.f - base) * weight) * 255.f)));
            const auto source_x = mirror ? outline.width - x - 1 : x;
            result.rgba[i + 3] = outline.rgba[(size_t(y) * outline.width + source_x) * 4 + 3];
        }
    }
    return result;
}

Texture particle_normal_atlas(const Texture& pigment, const TextureRecord& normal_record) {
    const auto normal = decode_surface_normal(normal_record);
    if (!normal || normal->width != pigment.width * 2 || normal->height != pigment.height * 2)
        throw std::invalid_argument("unexpected steam normal atlas");
    const auto width = normal->width, height = normal->height;
    std::vector<uint8_t> signed_normals(size_t{width} * height * 2);
    nx::nvn::bc_decode(0x4c, normal->rgba.data(), width, height, 1, signed_normals.data());
    Texture atlas{.width = width, .height = height, .rgba = std::vector<uint8_t>(size_t{width} * height * 4), .clamp = true};
    for (uint32_t y = 0; y < height; ++y) {
        for (uint32_t x = 0; x < width; ++x) {
            const auto i = size_t{y} * width + x;
            const float u = (float(x) + .5f) / width, v = (float(y) + .5f) / height;
            atlas.rgba[i * 4] = uint8_t(std::lround(particle_mask_sample(pigment, u, v, false, 0)));
            atlas.rgba[i * 4 + 1] = uint8_t(std::bit_cast<int8_t>(signed_normals[i * 2]) + 128);
            atlas.rgba[i * 4 + 2] = uint8_t(std::bit_cast<int8_t>(signed_normals[i * 2 + 1]) + 128);
            atlas.rgba[i * 4 + 3] = uint8_t(std::lround(particle_mask_sample(pigment, u, v)));
        }
    }
    return atlas;
}

Texture particle_love_glow_atlas(const ParticleFile& file, const ParticleEmitter& emitter,
                                 const TextureRecord& noise_record, const Texture& ring) {
    const auto noise = decode_surface_normal(noise_record);
    if (!noise || noise->width != 256 || noise->height != 256 || ring.width != 128 || ring.height != 128)
        throw std::invalid_argument("unexpected Love glow mask extent");
    constexpr uint32_t noise_extent = 256, ring_extent = 128;
    constexpr uint32_t ring_start = noise_extent + 2, curve_start = noise_extent + 2;
    Texture atlas{.width = ring_start + ring_extent + 2, .height = curve_start + 2,
                  .rgba = std::vector<uint8_t>(4 * (ring_start + ring_extent + 2) * (curve_start + 2)), .clamp = true};
    std::vector<uint8_t> directions(noise_extent * noise_extent * 2);
    nx::nvn::bc_decode(0x4c, noise->rgba.data(), noise_extent, noise_extent, 1, directions.data());
    for (uint32_t y = 0; y < ring_start; ++y) for (uint32_t x = 0; x < ring_start; ++x) {
        const auto index = ((y + noise_extent - 1) % noise_extent * noise_extent + (x + noise_extent - 1) % noise_extent) * 2;
        auto* pixel = atlas.rgba.data() + (y * atlas.width + x) * 4;
        for (size_t axis = 0; axis < 2; ++axis)
            pixel[axis] = uint8_t(std::bit_cast<int8_t>(directions[index + axis]) + 128);
    }
    for (uint32_t y = 0; y < ring_extent + 2; ++y) for (uint32_t x = 0; x < ring_extent + 2; ++x) {
        const auto index = ((std::clamp(y, 1u, ring_extent) - 1) * ring_extent + std::clamp(x, 1u, ring_extent) - 1) * 4;
        std::copy_n(ring.rgba.data() + index, 4, atlas.rgba.data() + (y * atlas.width + ring_start + x) * 4);
    }
    const auto byte = [](float value) {
        if (!(value >= 0.f && value <= 1.f)) throw std::invalid_argument("Love glow curve is out of range");
        return uint8_t(std::lround(value * 255.f));
    };
    for (uint32_t x = 0; x < noise_extent; ++x) {
        const float progress = float(x) / float(noise_extent - 1);
        const auto tint = particle_curve<3>(file, emitter, 0x3c0, 3, progress);
        const float opacity = particle_curve<1>(file, emitter, 0x440, 4, progress)[0];
        const auto shape = particle_curve<3>(file, emitter, 0x680, 4, progress);
        const float gain = particle_curve<1>(file, emitter, 0x540, 4, progress)[0];
        auto* pigment = atlas.rgba.data() + (curve_start * atlas.width + x) * 4;
        for (size_t channel = 0; channel < 3; ++channel) {
            const float density = std::clamp(-std::log(std::max(1.f - tint[channel], std::exp(-5.f))), 0.f, 5.f);
            pigment[channel] = byte(density / 5.f);
        }
        pigment[3] = byte(opacity * 16.f);
        auto* mask = pigment + atlas.width * 4;
        mask[0] = byte(shape[0] * 8.f);
        mask[1] = byte(shape[1]);
        mask[2] = byte(shape[2]);
        mask[3] = byte(gain / 16.f);
    }
    return atlas;
}

bool particle_sprite_edges(const Texture& texture) {
    const auto alpha = [&](size_t x, size_t y) { return texture.rgba[4 * (y * texture.width + x) + 3]; };
    for (size_t x = 0; x < texture.width; ++x)
        if (alpha(x, 0) > 1 || alpha(x, texture.height - 1) > 1) return false;
    for (size_t y = 0; y < texture.height; ++y)
        if (alpha(0, y) > 1 || alpha(texture.width - 1, y) > 1) return false;
    return true;
}

bool particle_sway_fits(const Texture& texture) {
    const float angle = reaction_particles::max_uv_sway_degrees * reaction_particles::radians_per_degree;
    const float cosine = std::cos(angle), sine = std::sin(angle);
    const auto maximum = [&](float x, float y) {
        return y * cosine <= x * sine ? std::hypot(x, y) : x * cosine + y * sine;
    };
    const float step_x = 2.f / texture.width, step_y = 2.f / texture.height;
    for (uint32_t y = 0; y < texture.height; ++y) {
        for (uint32_t x = 0; x < texture.width; ++x) {
            if (!texture.rgba[4 * (y * texture.width + x) + 3]) continue;
            // A texel's bilinear footprint extends one texel beyond its center in each axis.
            const float u = std::abs((float(x) + .5f) * step_x - 1.f) + step_x;
            const float v = std::abs((float(y) + .5f) * step_y - 1.f) + step_y;
            if (maximum(u, v) >= 1.f || maximum(v, u) >= 1.f) return false;
        }
    }
    return true;
}

Mesh particle_quad(std::array<float, 2> origin = {}) {
    const auto [x, y] = origin;
    Mesh mesh;
    mesh.positions = {{x - 1, y + 1, 0}, {x - 1, y - 1, 0}, {x + 1, y - 1, 0}, {x + 1, y + 1, 0}};
    mesh.indices = {0, 1, 2, 0, 2, 3};
    mesh.texcoords = {{0, 0}, {0, 1}, {1, 1}, {1, 0}};
    return mesh;
}

Scene particle_surface(Mesh mesh, Texture texture) {
    mesh.alpha_blend = true;
    return textured_surface(std::move(mesh), std::move(texture));
}

Texture wind_ribbon_masks(const Texture& ribbon, const Texture& mask) {
    const auto height = ribbon.height + 2;
    const auto width = ribbon.width + mask.width + 4;
    Texture combined{.width = width, .height = height,
                     .rgba = std::vector<uint8_t>(size_t(width) * height * 4), .clamp = true};
    size_t start = 0;
    for (const auto* image : {&ribbon, &mask}) {
        for (uint32_t y = 0; y < height; ++y) for (uint32_t x = 0; x < image->width + 2; ++x) {
            const auto row = std::clamp(y, 1u, image->height) - 1;
            const auto column = std::clamp(x, 1u, image->width) - 1;
            combined.rgba[4 * (size_t(y) * width + start + x) + 3] =
                image->rgba[4 * (size_t(row) * image->width + column) + 3];
        }
        start += image->width + 2;
    }
    return combined;
}

Texture sleep_bubble_atlas(const Texture& noise, const Texture& mask) {
    constexpr uint32_t noise_side = 128;
    Texture result{.width = noise_side + mask.width + 4, .height = std::max(noise_side, mask.height) + 2,
                   .clamp = true};
    result.rgba.resize(size_t(result.width) * result.height * 4);
    for (uint32_t y = 0; y < noise.height + 2; ++y) {
        const uint32_t source_y = (y + noise_side - 1) % noise_side;
        for (uint32_t x = 0; x < noise.width + 2; ++x) {
            const uint32_t source_x = (x + noise_side - 1) % noise_side;
            result.rgba[(size_t(y) * result.width + x) * 4 + 3] =
                noise.rgba[(size_t(source_y) * noise_side + source_x) * 4 + 3];
        }
    }
    for (uint32_t y = 0; y < mask.height + 2; ++y) {
        const uint32_t source_y = std::clamp(y, 1u, mask.height) - 1;
        for (uint32_t x = 0; x < mask.width + 2; ++x) {
            const uint32_t source_x = std::clamp(x, 1u, mask.width) - 1;
            result.rgba[(size_t(y) * result.width + noise_side + 2 + x) * 4 + 3] =
                mask.rgba[(size_t(source_y) * mask.width + source_x) * 4 + 3];
        }
    }
    return result;
}

Texture particle_padded_masks(const Texture& mask, const Texture& noise) {
    constexpr uint32_t side = 128;
    if (mask.width != side || mask.height != side || noise.width != side || noise.height != side)
        throw std::invalid_argument("unexpected particle mask extent");
    Texture combined{.width = side + 2, .height = side + 2,
                     .rgba = std::vector<uint8_t>(4 * (side + 2) * (side + 2)), .clamp = true};
    for (uint32_t y = 0; y < combined.height; ++y) for (uint32_t x = 0; x < combined.width; ++x) {
        const auto clamped = side * (std::clamp(y, 1u, side) - 1) + std::clamp(x, 1u, side) - 1;
        const auto repeated = side * ((y + side - 1) % side) + (x + side - 1) % side;
        const auto pixel = 4 * (combined.width * y + x);
        combined.rgba[pixel] = mask.rgba[4 * clamped + 3];
        combined.rgba[pixel + 1] = noise.rgba[4 * repeated + 3];
    }
    return combined;
}

Texture flame_atlas(const TextureRecord& silhouette, const TextureRecord& noise, const TextureRecord& palette) {
    if (silhouette.file.u32(silhouette.info + 0x1c) != 0x1c06 ||
        noise.file.u32(noise.info + 0x1c) != 0x1e02 || noise.file.u32(noise.info + 0x58) != 0x01000302 ||
        palette.file.u32(palette.info + 0x1c) != 0x0b06)
        throw std::invalid_argument("unexpected authored flame texture formats");
    const auto shape = particle_image(silhouette, false);
    const auto colors = particle_image(palette, false);
    const auto [width, height, blocks] = untile_base_level(noise, 4, 16);
    if (shape.width != 128 || shape.height != 128 || width != 256 || height != 256 ||
        colors.width != 5 || colors.height != 5)
        throw std::invalid_argument("unexpected authored flame texture extents");
    std::vector<uint8_t> signed_noise(size_t{width} * height * 2);
    nx::nvn::bc_decode(0x4c, blocks.data(), width, height, 1, signed_noise.data());

    Texture atlas{.width = 394, .height = 258, .rgba = std::vector<uint8_t>(394 * 258 * 4), .clamp = true};
    const auto srgb_to_linear = [](uint8_t value) {
        const float channel = value / 255.f;
        const float linear = channel <= 0.04045f ? channel / 12.92f : std::pow((channel + 0.055f) / 1.055f, 2.4f);
        return static_cast<uint8_t>(std::lround(255.f * linear));
    };
    const auto pixel = [&](int x, int y) { return atlas.rgba.begin() + 4 * (size_t{atlas.width} * y + x); };
    // Keep a wrapped texel on either side of the repeating silhouette and noise regions.
    for (int y = -1; y <= 128; ++y) {
        for (int x = -1; x <= 128; ++x) {
            const auto offset = 4u * (128 * ((y + 128) % 128) + (x + 128) % 128);
            const auto source = std::span(shape.rgba).subspan(offset, 4);
            auto destination = pixel(1 + x, 1 + y);
            for (size_t channel = 0; channel < 3; ++channel) destination[channel] = srgb_to_linear(source[channel]);
            destination[3] = source[3];
        }
    }
    for (int y = -1; y <= 256; ++y) {
        for (int x = -1; x <= 256; ++x) {
            const auto offset = 2u * (256 * ((y + 256) % 256) + (x + 256) % 256);
            auto destination = pixel(131 + x, 1 + y);
            for (size_t channel = 0; channel < 2; ++channel)
                destination[channel] = static_cast<uint8_t>(std::bit_cast<int8_t>(signed_noise[offset + channel]) + 128);
        }
    }
    for (int y = 0; y < 5; ++y) {
        for (int x = 0; x < 5; ++x) {
            auto destination = pixel(389 + x, 1 + y);
            for (size_t channel = 0; channel < 3; ++channel)
                destination[channel] = srgb_to_linear(colors.rgba[4 * (5 * y + x) + channel]);
        }
    }
    return atlas;
}

Texture fountain_jet_atlas(const Texture& pattern, const Texture& detail, const Texture& sphere) {
    if (pattern.width != 128 || pattern.height != 128 || detail.width != detail.height ||
        (detail.width != 128 && detail.width != 256) || sphere.width != 128 || sphere.height != 128 ||
        pattern.srgb || detail.srgb || sphere.srgb)
        throw std::invalid_argument("unexpected fountain texture dimensions or color space");

    const auto width = pattern.width + detail.width + sphere.width + 6;
    const auto height = detail.height + 2;
    Texture atlas{.width = width, .height = height, .rgba = std::vector<uint8_t>(size_t{width} * height * 4), .clamp = true};
    size_t left = 0;
    for (const auto* source : {&pattern, &detail, &sphere}) {
        for (uint32_t y = 0; y < source->height + 2; ++y) {
            for (uint32_t x = 0; x < source->width + 2; ++x) {
                const size_t src = (size_t{(y + source->height - 1) % source->height} * source->width +
                                    (x + source->width - 1) % source->width) * 4;
                const size_t dst = (size_t{y} * width + left + x) * 4;
                std::copy_n(source->rgba.begin() + src, 4, atlas.rgba.begin() + dst);
            }
        }
        left += source->width + 2;
    }
    return atlas;
}

Texture furnishing_stream_atlas(const Texture& sphere, const TextureRecord& normal, const Texture* ramp = nullptr,
                               const Texture* displacement = nullptr) {
    if (normal.file.u32(normal.info + 0x1c) != 0x1e02 || normal.file.u32(normal.info + 0x58) != 0x01000302)
        throw std::invalid_argument("unexpected stream normal encoding");
    const auto [width, height, blocks] = untile_base_level(normal, 4, 16);
    if (sphere.width != 128 || sphere.height != 128 || width != 256 || height != 256)
        throw std::invalid_argument("unexpected furnishing flow texture extents");
    std::vector<uint8_t> signed_normal(size_t{width} * height * 2);
    nx::nvn::bc_decode(0x4c, blocks.data(), width, height, 1, signed_normal.data());
    const uint32_t atlas_height = displacement ? 260 : 258;
    Texture atlas{.width = 388, .height = atlas_height, .rgba = std::vector<uint8_t>(388 * atlas_height * 4), .clamp = true};
    for (unsigned y = 0; y < 130; ++y) for (unsigned x = 0; x < 130; ++x) {
        const auto source = 4u * (128 * ((y + 127) % 128) + (x + 127) % 128);
        const auto dest = 4u * (atlas.width * y + x);
        std::copy_n(sphere.rgba.begin() + source, 4, atlas.rgba.begin() + dest);
    }
    for (unsigned y = 0; y < 258; ++y) for (unsigned x = 0; x < 258; ++x) {
        const auto source = 2u * (256 * ((y + 255) % 256) + (x + 255) % 256);
        const auto dest = 4u * (atlas.width * y + x + 130);
        for (unsigned channel = 0; channel < 2; ++channel)
            atlas.rgba[dest + channel] = static_cast<uint8_t>(128 + std::bit_cast<int8_t>(signed_normal[source + channel]));
    }
    if (ramp) {
        if (ramp->width != 64 || ramp->height != 64)
            throw std::invalid_argument("unexpected furnishing shutoff mask extent");
        for (uint32_t y = 0; y < 66; ++y) for (uint32_t x = 0; x < 66; ++x) {
            const auto source = 64u * (std::clamp(y, 1u, 64u) - 1) + std::clamp(x, 1u, 64u) - 1;
            const auto pixel = (130 + y) * atlas.width + x;
            atlas.rgba[4 * pixel] = ramp->rgba[4 * source + 3];
        }
    } else if (displacement) {
        if (displacement->width != 128 || displacement->height != 128)
            throw std::invalid_argument("unexpected fountain displacement mask extent");
        for (unsigned y = 0; y < 130; ++y) for (unsigned x = 0; x < 130; ++x) {
            const auto source = 4u * (128 * ((y + 127) % 128) + (x + 127) % 128);
            const auto dest = 4u * (atlas.width * (130 + y) + x);
            atlas.rgba[dest] = displacement->rgba[source + 3];
        }
    }
    return atlas;
}

// BFRES stores GPU attributes directly and uses big-endian attribute format
// identifiers even on Switch little-endian resources.
enum class VertexFormat : uint16_t {
    float4 = 0x0519, float3 = 0x0518, float2 = 0x0517, half4 = 0x0515, half2 = 0x0512,
    unorm8x2 = 0x0109, snorm8x2 = 0x0209, unorm16x2 = 0x0112, snorm16x2 = 0x0212,
    uint8 = 0x0302, uint8x2 = 0x0309, uint8x4 = 0x030b, unorm8x4 = 0x010b,
    snorm10x3 = 0x020e, snorm8x4 = 0x020b,
};

uint32_t vertex_width(VertexFormat format) {
    switch (format) {
        case VertexFormat::float4: return 16;
        case VertexFormat::float3: return 12;
        case VertexFormat::half4:
        case VertexFormat::float2: return 8;
        case VertexFormat::half2:
        case VertexFormat::unorm16x2:
        case VertexFormat::snorm16x2:
        case VertexFormat::uint8x4:
        case VertexFormat::unorm8x4:
        case VertexFormat::snorm10x3:
        case VertexFormat::snorm8x4: return 4;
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
        case VertexFormat::float4:
        case VertexFormat::float3:
        case VertexFormat::float2: return file.f32(offset + 4 * channel);
        case VertexFormat::half4:
        case VertexFormat::half2: return half(file.u16(offset + 2 * channel));
        case VertexFormat::unorm8x2:
        case VertexFormat::unorm8x4: return file.u8(offset + channel) / 255.0f;
        case VertexFormat::unorm16x2: return file.u16(offset + 2 * channel) / 65535.0f;
        case VertexFormat::snorm8x2:
        case VertexFormat::snorm8x4:
            return std::max(-1.0f, std::bit_cast<int8_t>(file.u8(offset + channel)) / 127.0f);
        case VertexFormat::snorm10x3: {
            const auto bits = static_cast<int32_t>((file.u32(offset) >> (10 * channel)) & 1023u);
            return std::max(-1.0f, ((bits ^ 512) - 512) / 511.0f);
        }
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
    std::string_view material;
    std::string_view color;
    std::string_view opacity;
    std::optional<float> alpha_cutoff;
    std::optional<std::array<float, 3>> tint;
    bool front_faces_only{};
    bool alpha_blend{};
    uint32_t ordinal{};
    bool anisotropic_cutout{};
    bool embedded_albedo_alpha{};
    bool park_grass{};
};

struct AuthoredTextureSequence {
    std::vector<std::string_view> names;
    std::string_view initial;
};

struct AquariumWater {
    std::array<float, 3> fog_color;
    float fog_start, fog_end, fog_alpha;
};

struct FurnishingWaterSource {
    std::string_view normal, second_normal, fog_ramp;
    FurnishingWaterMaterial material;
};

struct EnclosureGlass {
    std::array<float, 3> diffuse;
    float fresnel_alpha_bias;
};

struct ViewGlassSource {
    std::string_view normal;
    ViewGlassMaterial material;
};

struct FurnishingGradientSource {
    std::string_view grade, normal, mix;
    FurnishingGradientMaterial material;
};

struct SurfaceEmissionSource {
    std::string_view name, normal;
    SurfaceEmission material;
};

struct ParkSurfaceSource {
    std::string_view normal, mix;
    uint32_t roughness_channel;
    bool flip_backface_normal;
};

struct ParkOpaqueSurface {
    ParkSurfaceSource maps;
    ParkSurfaceMaterial material;
    uint64_t fingerprint{};
    std::string_view tint_mask;
};

enum class HomeProbeFinish { embedded, wall, ceiling_and_wall, curtain, stairs };

struct HomeProbeShellSpec {
    std::string_view model, shape, material;
    uint32_t ordinal, bones;
    uint64_t fingerprint;
    HomeRoomProbeShellProfile profile;
    HomeProbeFinish finish;
};

constexpr HomeProbeShellSpec home_probe_shells[]{
    {"RoomMdlCeling", "Celing__mDummyCeling", "mDummyCeling", 0, 1, 0x6cc4fa93a292522eull,
     HomeRoomProbeShellProfile::ceiling, HomeProbeFinish::ceiling_and_wall},
    {"RoomMdlEntranceNml2m", "Celing__mDummyCeling", "mDummyCeling", 0, 1, 0x0b4e96e25e3a48dcull,
     HomeRoomProbeShellProfile::entrance_ceiling, HomeProbeFinish::ceiling_and_wall},
    {"RoomMdlEntranceNml2m", "Landing__mDummyLanding", "mDummyLanding", 1, 1, 0x5ff0574d12dc6db2ull,
     HomeRoomProbeShellProfile::landing, HomeProbeFinish::wall},
    {"RoomMdlEntranceBothCover", "polySurface2__mDummyLanding", "mDummyLanding", 0, 1, 0x5ff0574d12dc6db2ull,
     HomeRoomProbeShellProfile::landing, HomeProbeFinish::embedded},
    {"RoomMdlWindowSquareCrossWood03", "cross00__mFrame", "mFrame", 1, 1, 0x43d08e7b1b96e431ull,
     HomeRoomProbeShellProfile::window_frame, HomeProbeFinish::embedded},
    {"RoomMdlWindowSquareCrossWood03", "Glass__mGlass", "mGlass", 0, 1, 0xf33dfd11c1888547ull,
     HomeRoomProbeShellProfile::window_glass, HomeProbeFinish::embedded},
    {"RoomMdlCurtainNml", "CurtainNml__mDummyCurtain", "mDummyCurtain", 0, 10, 0x82a902aa73d029e4ull,
     HomeRoomProbeShellProfile::curtain, HomeProbeFinish::curtain},
    {"RoomMdlStairsNml", "MatOutside__mDummyStairs", "mDummyStairs", 0, 1, 0x35fd19da9ee9c72bull,
     HomeRoomProbeShellProfile::stairs, HomeProbeFinish::stairs},
};

struct HomeProbeShellSampler {
    std::string_view texture;
    bool clamp_v;
};

struct HomeProbeShellSection {
    uint64_t shape;
    std::array<HomeProbeShellSampler, 3> maps;
    std::optional<HomeProbeShellSampler> auxiliary;
    HomeRoomProbeMaterial material;
    std::array<TextureSrt, 2> tex_srt0_and_1;
    float dielectric_f0, roughness;
};

enum class ParkOpaqueProfile { facade, exterior, plaza, furniture, equipment };
constexpr uint64_t park_opaque_tool = 0x479a9cf462534b5dull;
constexpr uint64_t park_opaque_wearable = 0x85d047a106469680ull;
// Park_UBER_All options for the exterior program with emission (bc449fbb2be39f27).
constexpr uint64_t park_opaque_emissive = 0xf9913864d9db7fc5ull;
// 8fd3c4f2e0249eda: bc449fbb2be39f27 with albedo times mix(const_color1, const_color0, _ex0).
constexpr uint64_t park_opaque_tinted = 0x94117e2585b861ffull;
// 80026a8fbed1b81a: a30679e7f8e12246 with albedo times clamp(mix(const_color1, const_color0, vertex red)).
constexpr uint64_t park_opaque_vertex_tinted = 0xb7dba66cf8e2e460ull;
// c00bdd7202fc831d (airport and museum lobby): bc449fbb2be39f27 with the emission added before the final
// term rather than after it; the two agree when the emission intensity is zero.
constexpr uint64_t park_opaque_lobby = 0x462d07c0eb0f697eull;
// c91d4451a6f97857 (carousel body): the furniture program 9a9f1ce023c5b9cd plus TEV0's emission,
// _e0 x const_color4.a x (1 - edge) x material_emission_intensity. The edge is
// min(pow(1 - N.V, emission_edge_gradation_sharpness), emission_edge_intensity) on the mapped normal.
constexpr uint64_t park_opaque_furniture_emissive = 0x4a49a6804964078eull;
constexpr uint64_t park_masked_wearable = 0x1c448af9a9447fcdull;
// Player hair mHair: the shared character program 8e9a64af7390f043 with enable_hair.
constexpr uint64_t park_masked_hair = 0xf38fea9dedea4cbfull;

struct HairSection {
    Mesh mesh;
    std::string_view albedo;
    uint64_t shape{};
};

struct ParkHairSurface {
    ParkSurfaceMaterial material;
    std::string_view normal, mix;
};

enum class BlendFaces { none, front, back, both };
enum class SectionUse { standard, field, facility, furniture, aquarium, insect_cage };
enum class SamplerAddress : uint8_t { repeat = 0, mirror = 1, clamp = 2, unchecked = 255 };

bool localized_albedo(std::string_view name) {
    constexpr std::string_view slots[]{"mSignBoard_Alb", "mWallSign_Alb", "mSign_Alb", "mBlackfridayDeco2_Alb"};
    return std::ranges::find(slots, name) != std::end(slots);
}

bool field_resource(std::string_view name) {
    constexpr std::string_view families[]{"Strc", "Bridge", "Slope", "Plaza", "Idr"};
    return field_model_visibility(name) || tree_fruit_model(name) || harvested_produce_model(name) ||
           std::ranges::any_of(families, [&](auto prefix) { return name.starts_with(prefix); });
}

bool bulletin_board(std::string_view model) {
    return model == "EvtobjBbs" || model == "EvtobjBbsWood";
}

bool hall_decoration_assembly(std::string_view model) {
    return model == "StrcOfficeA01" || model == "StrcOfficeA01Door0" ||
           model == "EvtobjChristmasDecorations" || model == "EvtobjChristmasGarland";
}

void reverse_blend_faces(std::vector<uint32_t>& indices, bool both) {
    if (!both) {
        for (size_t i = 0; i < indices.size(); i += 3) std::swap(indices[i + 1], indices[i + 2]);
        return;
    }
    std::vector<uint32_t> doubled;
    doubled.reserve(indices.size() * 2);
    for (size_t i = 0; i < indices.size(); i += 3) {
        const auto a = indices[i], b = indices[i + 1], c = indices[i + 2];
        doubled.insert(doubled.end(), {a, b, c, a, c, b});
    }
    indices = std::move(doubled);
}

struct ActorPart {
    uint64_t shape{};
    std::string_view material, color, opacity, mode;
    std::optional<float> cutoff;
    BlendFaces blend{};
    bool mix_alpha{};
    std::optional<SoftDepthMaterial> soft_depth;
};

bool numbered_texture(std::string_view name, std::string_view suffix) {
    if (name.ends_with(suffix)) return true;
    const auto dot = name.rfind('.');
    return dot != std::string_view::npos && name.substr(0, dot).ends_with(suffix) &&
           dot + 1 < name.size() && name.substr(dot + 1).find_first_not_of("0123456789") == std::string_view::npos;
}

constexpr BoneMatrix identity_bind{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};

struct EmissiveSection {
    Mesh mesh;
    std::string_view atlas, mask;
};

enum class DirectionalShadowUse { none, caster, display_fallback };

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

    bool has_uncaptured_animations(bool skeletal_pose_available,
                                   std::optional<std::pair<uint64_t, uint64_t>> section = std::nullopt) const {
        const auto populated = [](Bytes fields) {
            return std::ranges::any_of(fields, [](uint8_t byte) { return byte != 0; });
        };
        // BFRES 9 stores five value/dictionary pointer pairs, then five counts
        // for skeletal, material, bone visibility, shape, and scene animation.
        const auto first = skeletal_pose_available ? 1u : 0u;
        if (!section || !skeletal_pose_available)
            return populated(file_.bytes(0x58 + first * 16, (5 - first) * 16)) ||
                   populated(file_.bytes(0xe2 + first * 2, (5 - first) * 2));
        // A section is unaffected by material animations that target only other materials, such as the
        // carousel's marquee tex_srt0 on mLight. Each 0x70-byte FMAA lists 0x40-byte material entries by name.
        if (populated(file_.bytes(0x58 + 2 * 16, 3 * 16)) || populated(file_.bytes(0xe2 + 2 * 2, 3 * 2))) return true;
        const auto material = material_record(section->first, section->second);
        if (!material) return true;
        const auto own = file_.name(file_.u64(*material + 8));
        const auto animations = file_.u64(0x58 + 16);
        for (uint32_t i = 0; i < file_.u16(0xe2 + 2); ++i) {
            const auto animation = animations + i * 0x70ull;
            if (file_.u32(animation) != 0x41414d46u) return true;  // "FMAA"
            const auto entries = file_.u64(animation + 0x28);
            for (uint32_t entry = 0; entry < file_.u16(animation + 0x62); ++entry) {
                const auto target = file_.name(file_.u64(entries + entry * 0x40ull));
                if (target.empty() || target == own) return true;
            }
        }
        return false;
    }

    std::optional<AuthoredTextureSequence> animated_texture_names(const AnimatedTextureProfile& profile) const {
        const auto model = model_record(profile.model);
        if (file_.u16(model + 106) != profile.section_count || file_.u16(model + 108) != profile.section_count) return {};
        const auto shape = shape_record(model, profile.section);
        if (shape != file_.u64(model + 40) + 96ull * profile.shape) return {};
        const auto material = material_record(model, shape);
        if (file_.u8(shape + 90) || file_.u8(shape + 91) != 1 || !material ||
            file_.name(file_.u64(*material + 8)) != profile.material) return {};
        const auto shader = file_.u64(*material + 32);
        if (!shader || file_.name(file_.u64(shader)) != "Park_UBER" ||
            file_.name(file_.u64(shader + 8)) != "park_uber" ||
            park_shader_fingerprint(shader) != profile.shader ||
            shader_alias(shader, profile.shader_sampler()) != profile.sampler_name()) return {};
        const auto address = profile.emission() ? SamplerAddress::repeat : SamplerAddress::clamp;
        const auto fallback = sampler_texture(*material, shader, profile.shader_sampler(), address);
        if (fallback.empty() || !linear_anisotropic_sampler(*material, shader, profile.shader_sampler(), fallback, address, true))
            return {};

        // The FMAA clip can animate other materials' scalar parameters alongside this texture pattern.
        const auto clip = file_.u64(0x68);
        if (!clip || file_.u16(0xe4) != 1 || !file_.is(clip, "FMAA")) return {};
        const auto tracks = file_.u64(clip + 0x28);
        const auto track_count = file_.u16(clip + 0x62);
        if (!tracks || !track_count || track_count > profile.section_count) return {};
        file_.bytes(tracks, uint64_t{track_count} * 0x40);
        uint64_t binding{};
        for (uint32_t i = 0; i < track_count; ++i) {
            const auto track = tracks + 0x40ull * i;
            if (file_.name(file_.u64(track)) != profile.material) {
                if (file_.u16(track + 0x34)) return {};
                continue;
            }
            if (binding || file_.u16(track + 0x34) != 1) return {};
            binding = track;
        }
        if (!binding) return {};
        const auto pattern = file_.u64(binding + 0x10);
        const auto names = file_.u64(clip + 0x38);
        const uint16_t count = file_.u16(clip + 0x6c);
        if (!pattern || file_.name(file_.u64(pattern)) != profile.sampler_name() || !names || !count || count > 256) return {};
        AuthoredTextureSequence textures{.initial = fallback};
        textures.names.reserve(count);
        for (uint64_t i = 0; i < count; ++i) {
            const auto name = file_.name(file_.u64(names + 8 * i));
            if (name.empty() || std::ranges::find(textures.names, name) != textures.names.end()) return {};
            textures.names.push_back(name);
        }
        return textures;
    }

    Mesh mesh(std::string_view model_name, std::string_view shape_name, bool texcoords,
              bool opacity_stream = false) const {
        const auto model = model_record(model_name);
        const auto shape = shape_record(model, shape_name);
        auto mesh = geometry(model, shape, texcoords);
        if (opacity_stream) {
            const auto color = vertex_stream(file_.u64(shape + 16), "_c0");
            if (color.format != VertexFormat::unorm8x4)
                throw std::invalid_argument("unsupported particle opacity vertex stream");
            const auto colors = attributes<4>(color);
            mesh.vertex_coverage.reserve(colors.size());
            for (const auto& rgba : colors) mesh.vertex_coverage.push_back(rgba[3]);
        }
        return mesh;
    }

    std::optional<Mesh> riverbed(std::string_view model_name, std::string_view shape_name) const {
        const auto model = model_record(model_name);
        const auto shape = shape_record(model, shape_name);
        const auto material = material_record(model, shape);
        if (!material || file_.u8(shape + 90) || file_.u8(shape + 91) != 1 ||
            file_.name(file_.u64(*material + 8)) != "mRiver") return {};

        const auto assignment = file_.u64(*material + 32);
        if (!assignment || file_.name(file_.u64(assignment)) != "Park_UBER" ||
            file_.name(file_.u64(assignment + 8)) != "park_uber" ||
            park_shader_fingerprint(assignment) != 0x71d5ea84cf86f1c4ull) return {};

        constexpr std::pair<std::string_view, std::string_view> state[]{
            {"gsys_render_state_mode", "opaque"}, {"gsys_render_state_display_face", "front"},
            {"gsys_render_state_blend_mode", "none"}, {"gsys_depth_test_enable", "true"},
            {"gsys_depth_test_func", "lequal"}, {"gsys_depth_test_write", "true"},
            {"gsys_alpha_test_enable", "false"},
        };
        for (const auto& [key, value] : state)
            if (render_string(*material, key) != value) return {};

        struct Binding { std::string_view role, texture; SamplerAddress v; };
        constexpr Binding bindings[]{
            {"_a0", "mRiver_Alb", SamplerAddress::mirror}, {"_n0", "mRiver_Nrm", SamplerAddress::mirror},
            {"_s0", "mRiver_Mix", SamplerAddress::mirror}, {"_ex1", "mRiverBed_Alb", SamplerAddress::repeat},
            {"_ex0", "mRiverBed_AlbGry", SamplerAddress::repeat},
        };
        for (const auto& [role, texture, v] : bindings)
            if (!linear_anisotropic_sampler(*material, assignment, role, texture, SamplerAddress::repeat, true, v))
                return {};

        const auto transform = [&](std::string_view key) {
            const auto at = material_parameter(*material, key, 30, sizeof(TextureSrt));
            return vr_moon_texture_transform({file_.u32(at), file_.f32(at + 4), file_.f32(at + 8),
                file_.f32(at + 12), file_.f32(at + 16), file_.f32(at + 20)});
        };
        const auto base = transform("tex_srt0"), gray = transform("tex_srt1"), bed = transform("tex_srt2");
        constexpr VrMoonState::Uv identity{{{1.f, 0.f, 0.f, 0.f}, {0.f, 1.f, 0.f, 0.f}}};
        const auto finite = [](const auto& value) {
            return std::ranges::all_of(value, [](float component) { return std::isfinite(component); });
        };
        if (base != identity || !gray || !bed ||
            !std::ranges::all_of(*gray, finite) || !std::ranges::all_of(*bed, finite)) return {};
        const auto color = material_parameter(*material, "const_color0", 15, 16);
        const std::array tint{file_.f32(color), file_.f32(color + 4), file_.f32(color + 8)};
        const auto roughness = file_.f32(material_parameter(*material, "material_roughness", 12, 4));
        const auto unit = [](float value) { return value >= 0.f && value <= 1.f; };
        if (!std::ranges::all_of(tint, unit) || !unit(roughness) ||
            file_.f32(material_parameter(*material, "material_force_alpha", 12, 4)) != 1.f) return {};

        auto mesh = geometry(model, shape, true);
        attach_surface_basis(mesh, shape);
        mesh.vertex_colors = unorm_vertex_colors(shape, mesh.positions.size());
        mesh.texture = 0;
        mesh.riverbed = RiverbedMaterial{1, 2, 3, 4, *gray, *bed, tint, roughness};
        return mesh;
    }

    std::optional<Mesh> waterfall(std::string_view model_name, std::string_view shape_name) const {
        const auto model = model_record(model_name);
        const auto shape = shape_record(model, shape_name);
        const auto material = material_record(model, shape);
        if (!material || file_.u8(shape + 90) || file_.u8(shape + 91) != 1 ||
            file_.name(file_.u64(*material + 8)) != "mWaterfall" ||
            render_string(*material, "gsys_render_state_mode") != "translucent" ||
            render_string(*material, "gsys_pass") != "xlu_water" || alpha_faces(*material) != BlendFaces::front)
            return {};

        const auto assignment = file_.u64(*material + 32);
        if (!assignment || file_.name(file_.u64(assignment)) != "Park_UBER" ||
            file_.name(file_.u64(assignment + 8)) != "park_uber") return {};
        // The two stock options differ in game-effect and baking controls. Their waterfall inputs are identical.
        if (park_shader_fingerprint(assignment) != 0x432826b0c804a903ull &&
            park_shader_fingerprint(assignment, 396) != 0x99083c629873a678ull) return {};
        constexpr std::pair<std::string_view, std::string_view> bindings[]{
            {"_a0", "mWaterfall_Alb"}, {"_ind", "mWaterfall_Alb"}, {"_n0", "mWaterfall_Nrm"},
            {"_ex0", "mWaterfall_Spc"}, {"_ex1", "mWaterfall_Spc"},
        };
        for (const auto& [role, texture] : bindings)
            if (!linear_anisotropic_sampler(*material, assignment, role, texture, SamplerAddress::repeat, true))
                return {};

        WaterfallMaterial water{.normal = 1, .specular = 2};
        constexpr std::array transforms{"tex_srt0", "tex_srt1", "tex_srt2"};
        for (size_t i = 0; i < transforms.size(); ++i) {
            const auto at = material_parameter(*material, transforms[i], 30, sizeof(TextureSrt));
            const TextureSrt srt{file_.u32(at), file_.f32(at + 4), file_.f32(at + 8), file_.f32(at + 12),
                                 file_.f32(at + 16), file_.f32(at + 20)};
            const auto rows = vr_moon_texture_transform(srt);
            // Lane two is rotated by pi. Its authored cross terms round to zero.
            if (!rows || std::abs((*rows)[0][1]) > 1e-6f || std::abs((*rows)[1][0]) > 1e-6f) return {};
            water.uv[i] = {(*rows)[0][0], (*rows)[1][1], (*rows)[0][2], (*rows)[1][2]};
            if (!std::ranges::all_of(water.uv[i], [](float value) { return std::isfinite(value); })) return {};
        }
        const auto indirect = material_parameter(*material, "indirect_scale", 13, 8);
        const auto scalar = [&](std::string_view name) { return file_.f32(material_parameter(*material, name, 12, 4)); };
        water.optics = {file_.f32(indirect), file_.f32(indirect + 4),
                        scalar("material_roughness"), scalar("material_fresnel_offset")};
        water.tone = {scalar("const_float2"), scalar("const_float3"), scalar("const_float4"), scalar("const_float6")};
        const auto color = [&](std::string_view name) {
            const auto at = material_parameter(*material, name, 15, 16);
            return std::array{file_.f32(at), file_.f32(at + 4), file_.f32(at + 8), file_.f32(at + 12)};
        };
        water.deep_color = color("const_color1");
        water.edge_color = color("const_color0");
        water.foam_color = color("const_color4");
        const auto finite = [](const auto& data) {
            return std::ranges::all_of(data, [](float value) { return std::isfinite(value); });
        };
        if (!finite(water.optics) || !finite(water.tone) || !finite(water.deep_color) ||
            !finite(water.edge_color) || !finite(water.foam_color) ||
            water.optics[2] < 0.f || water.optics[2] > 1.f || water.optics[3] < 0.f || water.optics[3] > 1.f ||
            scalar("material_force_alpha") != 1.f ||
            file_.f32(material_parameter(*material, "gsys_xlu_zprepass_alpha", 15, 16)) != 1.f) return {};

        auto result = geometry(model, shape, true);
        attach_surface_basis(result, shape);
        result.vertex_colors = unorm_vertex_colors(shape, result.positions.size());
        result.waterfall = water;
        result.texture = 0;
        result.alpha_blend = true;
        result.front_faces_only = true;
        result.casts_directional_shadow = false;
        return result;
    }

    uint64_t shape_record(uint64_t model, uint32_t ordinal) const {
        if (ordinal >= file_.u16(model + 106)) throw std::invalid_argument("shape ordinal is outside its model");
        const auto shape = file_.u64(model + 40) + 96 * uint64_t{ordinal};
        if (!file_.is(shape, "FSHP")) throw std::invalid_argument("invalid original shape record");
        return shape;
    }

    RoomProbeSubmeshes room_probe_submeshes(uint64_t model, uint32_t ordinal, uint32_t lod) const {
        const auto shape = shape_record(model, ordinal);
        if (file_.u8(shape + 90) || lod >= file_.u8(shape + 91))
            throw std::invalid_argument("room probe bounds require an original rigid shape and LOD");
        const auto meshes = file_.u64(shape + 24);
        const auto mesh = meshes + 56 * uint64_t{lod};
        if (file_.u32(mesh + 36) != 3) throw std::invalid_argument("room probe mesh must be a triangle list");
        RoomProbeSubmeshes result{.index_count = file_.u32(mesh + 44)};
        const auto encoding = file_.u32(mesh + 40);
        if (encoding > 2 || !result.index_count || result.index_count % 3)
            throw std::invalid_argument("invalid room probe triangle list");
        const auto bytes = uint64_t{result.index_count} * (1u << encoding);
        if (bytes > file_.u32(file_.u64(mesh + 24)) || !indices_.contains(indices_.begin + file_.u32(mesh + 32), bytes))
            throw std::invalid_argument("room probe index stream is outside the original GPU section");

        const auto count = file_.u16(mesh + 52);
        if (!count) return result;
        const auto ranges = triangle_submesh_starts(mesh);
        if (count == 1) {
            result.submeshes.push_back({{}, 0, result.index_count});
            return result;
        }

        const auto table = file_.u64(shape + 56);
        if (!table) throw std::invalid_argument("room probe mesh has no original submesh boxes");
        uint64_t first_box = 0;
        for (uint32_t i = 0; i < lod; ++i)
            first_box += uint64_t{file_.u16(meshes + 56 * uint64_t{i} + 52)} + 1;
        const auto box_start = table + 24 * first_box;
        file_.bytes(box_start, 24 * (uint64_t{count} + 1));
        result.submeshes.reserve(count);
        for (uint32_t i = 0; i < count; ++i) {
            const auto offset = box_start + 24 * uint64_t{i};
            const RoomProbeBounds bounds{{file_.f32(offset), file_.f32(offset + 4), file_.f32(offset + 8)},
                                         {file_.f32(offset + 12), file_.f32(offset + 16), file_.f32(offset + 20)}};
            if (!valid_probe_bounds(bounds)) throw std::invalid_argument("invalid room probe box");
            result.submeshes.push_back({bounds, ranges[i], ranges[i + 1] - ranges[i]});
        }
        return result;
    }

    std::optional<RoomProbeProxySource> room_probe_black_vr() const {
        const auto model = model_record("black_vr");
        const auto shape = shape_record(model, "SkyDaytime__VR_SkyDaytime00");
        if (file_.u16(model + 106) != 1 || !root_surface(shape) || file_.u8(shape + 91) != 1) return {};
        const auto material = material_record(model, shape);
        if (!material || file_.name(file_.u64(*material + 8)) != "VR_SkyDaytime00") return {};
        const auto assignment = file_.u64(*material + 32);
        // Original Park cube program v06459 uses the constant color and output alpha.
        if (!assignment || file_.name(file_.u64(assignment)) != "Park_UBER" ||
            file_.name(file_.u64(assignment + 8)) != "park_uber" ||
            park_shader_fingerprint(assignment) != 0x3896ed4580920f6cull) return {};
        constexpr std::pair<std::string_view, std::string_view> states[]{
            {"gsys_render_state_mode", "opaque"}, {"gsys_render_state_display_face", "front"},
            {"gsys_render_state_blend_mode", "none"}, {"gsys_depth_test_enable", "true"},
            {"gsys_depth_test_func", "lequal"}, {"gsys_depth_test_write", "false"}, {"gsys_alpha_test_enable", "false"},
        };
        if (!std::ranges::all_of(states, [&](auto entry) { return render_string(*material, entry.first) == entry.second; }) ||
            file_.f32(material_parameter(*material, "material_game_fill_ratio", 12, 4)) != 0.f) return {};
        const auto color = material_parameter(*material, "const_color0", 15, 16);
        const auto alpha = material_parameter(*material, "gsys_xlu_zprepass_alpha", 15, 16);
        const std::array radiance{file_.f32(color), file_.f32(color + 4), file_.f32(color + 8), file_.f32(alpha)};
        if (radiance != std::array{0.f, 0.f, 0.f, 1.f}) return {};
        auto mesh = geometry(model, shape, false);
        RoomProbeProxySource result{std::move(mesh.positions), std::move(mesh.indices), radiance};
        return valid_room_probe_source(result) ? std::optional{std::move(result)} : std::nullopt;
    }

    std::optional<RoomProbeProxySource> room_probe_proxy(const RoomProbeProxySpec& proxy) const {
        const auto model = model_record(proxy.model);
        if (proxy.ordinal >= file_.u16(model + 106)) return {};
        const auto shape = shape_record(model, proxy.shape);
        if (shape != file_.u64(model + 40) + proxy.ordinal * 96 || file_.u8(shape + 90) != 0 ||
            file_.u8(shape + 91) != 1 || file_.u16(shape + 84) != 0) return {};
        const auto material = material_record(model, shape);
        if (!material || file_.name(file_.u64(*material + 8)) != "mEnvWall" || file_.u8(*material + 157) != 0)
            return {};
        const auto assignment = file_.u64(*material + 32);
        // The rigid Park program 4944 (v03576) outputs const_color0 when fill and scene scattering are zero.
        if (!assignment || file_.name(file_.u64(assignment)) != "Park_UBER" ||
            file_.name(file_.u64(assignment + 8)) != "park_uber" ||
            park_shader_fingerprint(assignment) != 0xf36867e6aab75841ull) return {};
        constexpr std::pair<std::string_view, std::string_view> state[]{
            {"gsys_cube_map_only", "1"}, {"gsys_render_state_mode", "opaque"},
            {"gsys_render_state_display_face", "front"}, {"gsys_render_state_blend_mode", "none"},
            {"gsys_depth_test_enable", "true"}, {"gsys_depth_test_func", "lequal"},
            {"gsys_depth_test_write", "true"}, {"gsys_alpha_test_enable", "false"},
        };
        if (!std::ranges::all_of(state, [&](auto entry) { return render_string(*material, entry.first) == entry.second; }) ||
            file_.f32(material_parameter(*material, "material_game_fill_ratio", 12, 4)) != 0.f ||
            file_.f32(material_parameter(*material, "gsys_xlu_zprepass_alpha", 15, 16)) != 1.f) return {};
        const auto rgba = material_parameter(*material, "const_color0", 15, 16);
        auto mesh = geometry(model, shape, false);
        RoomProbeProxySource source{std::move(mesh.positions), std::move(mesh.indices),
                                   {file_.f32(rgba), file_.f32(rgba + 4), file_.f32(rgba + 8), file_.f32(rgba + 12)}};
        return valid_room_probe_source(source) ? std::optional{std::move(source)} : std::nullopt;
    }

    ParkCloudGeometry park_cloud_geometry(std::string_view model_name) const {
        const auto model = model_record(model_name);
        const auto shape = shape_record(model, "cloud_vr__ParkVR_m");
        auto base = geometry(model, shape, true);
        const auto vertex = file_.u64(shape + 16);
        const auto uv1 = attributes<2>(vertex, "_u1");
        const auto color = vertex_stream(vertex, "_c0");
        if (color.format != VertexFormat::unorm8x4 || base.positions.size() != color.count ||
            base.positions.size() != uv1.size())
            throw std::invalid_argument("unsupported CloudVR vertex streams");
        const auto coverage = attributes<1>(color);
        ParkCloudGeometry result;
        result.vertices.reserve(base.positions.size());
        for (size_t i = 0; i < base.positions.size(); ++i)
            result.vertices.push_back({base.positions[i], base.texcoords[i], uv1[i], coverage[i][0]});
        result.indices = std::move(base.indices);
        return result;
    }

    ParkCloudWrapV park_cloud_wrap_v(std::string_view model_name) const {
        const auto model = model_record(model_name);
        const auto shape = shape_record(model, "cloud_vr__ParkVR_m");
        const auto material = material_record(model, shape);
        if (!material || file_.u8(*material + 157) != park_cloud_source_slots.size())
            throw std::invalid_argument("unsupported CloudVR sampler bindings");
        const auto textures = file_.u64(*material + 48);
        const auto samplers = file_.u64(*material + 64);
        file_.bytes(textures, park_cloud_source_slots.size() * 8);
        file_.bytes(samplers, park_cloud_source_slots.size() * 32);
        constexpr auto repeat = static_cast<uint8_t>(SamplerAddress::repeat);
        constexpr auto clamp = static_cast<uint8_t>(SamplerAddress::clamp);
        ParkCloudWrapV clamp_v{};
        for (size_t slot = 0; slot < clamp_v.size(); ++slot) {
            const auto source = park_cloud_source_slots[slot];
            const auto sampler = samplers + source * 32;
            const auto v = file_.u8(sampler + 1);
            if (file_.name(file_.u64(textures + source * 8)) != park_cloud_texture_names[slot] ||
                file_.u8(sampler) != repeat || (v != repeat && v != clamp) || file_.u8(sampler + 2) != clamp ||
                file_.u8(sampler + 3) || file_.u8(sampler + 4) ||
                file_.u8(sampler + 5) != park_cloud_anisotropy || file_.u16(sampler + 6) != 0x6a ||
                file_.f32(sampler + 8) != 0.f || file_.f32(sampler + 12) != park_cloud_max_lod ||
                file_.f32(sampler + 16) != 0.f)
                throw std::invalid_argument("unsupported authored CloudVR sampler state");
            clamp_v[slot] = v == clamp;
        }
        return clamp_v;
    }

    Mesh particle_model_mesh(uint32_t ordinal, std::string_view name, std::string_view shape_name, uint32_t indices,
                             bool cylindrical_tangents = false) const {
        const auto model = file_.u64(0x28) + 120ull * ordinal;
        if (model != model_record(name) || file_.u16(model + 106) != 1)
            throw std::invalid_argument("unexpected particle model layout");
        const auto shape = shape_record(model, shape_name);
        auto mesh = geometry(model, shape, true);
        const auto vertex = file_.u64(shape + 16);
        const auto color = vertex_stream(vertex, "_c0");
        const auto normal = vertex_stream(vertex, "_n0");
        if (mesh.indices.size() != indices || color.format != VertexFormat::unorm8x4 || normal.format != VertexFormat::snorm10x3)
            throw std::invalid_argument("unsupported particle model vertex streams");
        mesh.surface_normals = attributes<3>(normal);
        if (cylindrical_tangents) {
            for (const auto& n : mesh.surface_normals) {
                const auto length = std::hypot(n[0], n[2]);
                mesh.surface_tangents.push_back(length > 1e-5f ?
                    std::array{n[2] / length, 0.f, -n[0] / length, 1.f} : std::array{1.f, 0.f, 0.f, 1.f});
            }
        } else {
            const auto tangent = vertex_stream(vertex, "_t0");
            if (tangent.format != VertexFormat::snorm8x4) throw std::invalid_argument("unsupported particle tangent stream");
            mesh.surface_tangents = attributes<4>(tangent);
        }
        const auto colors = attributes<4>(color);
        mesh.vertex_coverage.reserve(colors.size());
        for (const auto& rgba : colors) mesh.vertex_coverage.push_back(rgba[3]);
        return mesh;
    }

    Mesh particle_coverage_mesh(std::string_view model_name, std::string_view shape_name) const {
        const auto model = model_record(model_name);
        const auto shape = shape_record(model, shape_name);
        auto mesh = geometry(model, shape, true);
        const auto coverage = vertex_stream(file_.u64(shape + 16), "_c0");
        if (coverage.format != VertexFormat::unorm8x4)
            throw std::invalid_argument("unsupported particle coverage stream");
        for (const auto& color : attributes<4>(coverage)) mesh.vertex_coverage.push_back(color[3]);
        return mesh;
    }

    std::optional<rigid_bounds::Bounds> mesh_bounds(std::string_view model_name, std::string_view shape_name) const {
        const auto shape = shape_record(model_record(model_name), shape_name);
        if (!root_surface(shape) || !file_.u8(shape + 91)) return std::nullopt;
        const auto stream = attribute_stream<3>(file_.u64(shape + 16), "_p0");
        const auto first = attribute_at<3>(stream, stream.offset);
        rigid_bounds::Bounds bounds{first, first};
        for (uint64_t i = 1; i < stream.count; ++i)
            rigid_bounds::extend_bounds(bounds, attribute_at<3>(stream, stream.offset + i * stream.stride));
        return bounds;
    }

    Mesh geometry(uint64_t model, uint64_t shape, bool texcoords, std::string_view uv_attribute = "_u0") const {
        const auto mesh_record = file_.u64(shape + 24);
        const auto mesh_count = file_.u8(shape + 91);
        if (!mesh_count) throw std::invalid_argument("empty BFRES shape");
        file_.bytes(mesh_record, uint64_t{mesh_count} * 56);
        const auto vertex_record = file_.u64(shape + 16);
        Mesh result;
        result.positions = attributes<3>(vertex_record, "_p0");
        result.indices = triangles(mesh_record, result.positions.size());
        if (texcoords) result.texcoords = attributes<2>(vertex_record, uv_attribute);
        if (const auto material = material_record(model, shape)) {
            const auto use = directional_shadow_use(model, *material);
            result.casts_directional_shadow = use != DirectionalShadowUse::none;
            result.directional_shadow_fallback = use == DirectionalShadowUse::display_fallback;
        }
        return result;
    }

    bool animated_furnishing_uv(uint64_t model, const ModelSection& section) const {
        const auto material = material_record(model, section.shape);
        if (!material) return false;
        const auto assignment = file_.u64(*material + 32);
        if (!assignment || file_.name(file_.u64(assignment)) != "Park_UBER" ||
            file_.name(file_.u64(assignment + 8)) != "park_uber" ||
            !repeat_anisotropic_sampler(*material, assignment, "_a0", section.color)) return false;
        if (section.alpha_cutoff &&
            (*section.alpha_cutoff != .5f || section.tint || shader_option(assignment, "opacity_texcoord") != "0" ||
             shader_option(assignment, "material_alpha") != "10" ||
             !repeat_anisotropic_sampler(*material, assignment, "_op0", section.opacity))) return false;
        constexpr std::array options{"albed_texcoord", "tex_coord0_uv", "tex_coord0_mtx", "tex_coord0_calc",
                                     "enable_tex_coord0_mtx_cancel", "enable_tex_coord0_parallax"};
        return std::ranges::all_of(options, [&](auto option) { return shader_option(assignment, option) == "0"; });
    }

    std::string_view furniture_uv(uint64_t model, const ModelSection& section) const {
        const auto material = material_record(model, section.shape);
        if (!material) return "_u0";
        const auto assignment = file_.u64(*material + 32);
        if (section.color.empty() || !assignment || file_.name(file_.u64(assignment)) != "Park_UBER" ||
            file_.name(file_.u64(assignment + 8)) != "park_uber" ||
            shader_option(assignment, "albed_texcoord") != "1" ||
            sampler_texture(*material, assignment, "_a0", SamplerAddress::repeat) != section.color)
            return "_u0";
        if (!section.opacity.empty() && (shader_option(assignment, "opacity_texcoord") != "1" ||
            sampler_texture(*material, assignment, "_op0", SamplerAddress::repeat) != section.opacity))
            return "_u0";
        constexpr std::pair<std::string_view, std::string_view> uv1[]{
            {"tex_coord1_uv", "1"}, {"tex_coord1_mtx", "1"}, {"tex_coord1_calc", "0"},
            {"enable_tex_coord1_mtx_cancel", "0"}, {"enable_tex_coord1_parallax", "0"},
        };
        if (!std::ranges::all_of(uv1, [&](const auto& option) {
            return shader_option(assignment, option.first) == option.second;
        })) return "_u0";

        // Authored fabric remakes use the second vertex stream through an identity matrix.
        const auto offset = material_parameter(*material, "tex_srt1", 30, sizeof(TextureSrt));
        const TextureSrt srt{file_.u32(offset), file_.f32(offset + 4), file_.f32(offset + 8),
                             file_.f32(offset + 12), file_.f32(offset + 16), file_.f32(offset + 20)};
        return axis_aligned_texture_transform(srt) == std::array{1.f, 1.f, 0.f, 0.f} ? "_u1" : "_u0";
    }

    bool drum_without_wave(uint64_t model, uint64_t shape) const {
        const auto material = material_record(model, shape);
        if (!material) return false;
        const auto assignment = file_.u64(*material + 32);
        return assignment && file_.name(file_.u64(assignment)) == "Park_UBER" &&
               file_.name(file_.u64(assignment + 8)) == "park_uber" &&
               shader_option(assignment, "enable_drum") == "1" &&
               shader_option(assignment, "enable_wave_simulation") == "0";
    }

    std::optional<Mesh> feather_mesh(uint64_t model, uint64_t skeleton) const {
        if (file_.u16(model + 106) != 1) return std::nullopt;
        const auto shape = file_.u64(model + 40);
        const auto material = material_record(model, shape);
        if (!material || !drum_without_wave(model, shape) || file_.name(file_.u64(*material + 8)) != "mFeather" ||
            file_.u8(shape + 90) != 1) return std::nullopt;

        const auto assignment = file_.u64(*material + 32);
        constexpr std::pair<std::string_view, std::string_view> state[]{
            {"gsys_render_state_mode", "opaque"}, {"gsys_render_state_display_face", "front"},
            {"gsys_render_state_blend_mode", "none"}, {"gsys_depth_test_func", "lequal"},
            {"gsys_depth_test_enable", "true"}, {"gsys_depth_test_write", "true"}, {"gsys_alpha_test_enable", "false"},
        };
        constexpr std::pair<std::string_view, std::string_view> options[]{
            {"tev_tev0_texture_output", "4"}, {"tev_tev0_texture_select", "4"},
            {"tev_tev0_texture_u_select", "0"}, {"tev_tev0_texture_u_select_channel", "0"},
            {"tev_tev0_texture_v_select", "151"}, {"tev_tev0_texture_v_select_channel", "0"},
            {"tev_tev0_color_a", "4"}, {"tev_tev0_calc_mode", "2"},
        };
        if (sampler_texture(*material, assignment, "_a0", SamplerAddress::repeat) != "mFeather_AlbGry" ||
            sampler_texture(*material, assignment, "_ex0", SamplerAddress::clamp) != "mFeatherColor_Grd" ||
            !std::ranges::all_of(state, [&](auto entry) { return render_string(*material, entry.first) == entry.second; }) ||
            !std::ranges::all_of(options, [&](auto entry) { return shader_option(assignment, entry.first) == entry.second; }))
            return std::nullopt;

        auto mesh = geometry(model, shape, true);
        const auto binds = matrix_bindings(skeleton, 2);
        const auto weights = vertex_influences(file_.u64(shape + 16), 1, binds.size());
        // The source mesh uses one full-weight slot bound directly to the animated feather bone.
        if (weights.size() != mesh.positions.size() || !std::ranges::all_of(weights, [&](const auto& weight) {
                const auto& binding = binds[weight.joints.front()];
                return weight.weights.front() == 255 && binding.bone == 1 && binding.inverse == identity_bind;
            })) return std::nullopt;
        mesh.foliage = FoliageTextures{0, 1, std::nullopt};
        mesh.front_faces_only = true;
        mesh.rigid_wave = true;
        return mesh;
    }

    std::optional<Mesh> wisp_shell(uint64_t model, uint64_t skeleton, bool inner) const {
        if (file_.u16(model + 106) != 2) return std::nullopt;
        const auto shape = file_.u64(model + 40) + (inner ? 0 : 96);
        const auto material = material_record(model, shape);
        if (!material || file_.u8(shape + 90) != 1 ||
            file_.name(file_.u64(shape + 8)) != (inner ? "Inside__mYutaro" : "Outside__mYutaroOut") ||
            file_.name(file_.u64(*material + 8)) != (inner ? "mYutaro" : "mYutaroOut") ||
            render_string(*material, "gsys_render_state_display_face") != "front" ||
            render_string(*material, "gsys_render_state_mode") != (inner ? "translucent" : "opaque") ||
            render_string(*material, "gsys_depth_test_func") != "lequal" ||
            render_string(*material, "gsys_depth_test_write") != (inner ? "false" : "true") ||
            (inner && alpha_faces(*material) != BlendFaces::front)) return std::nullopt;
        const auto assignment = file_.u64(*material + 32);
        const std::string_view color = inner ? "mYutaro_Alb" : "mYutaroOut_Alb";
        const std::string_view normal = inner ? "mYutaro_Nrm" : "mYutaroOut_Nrm";
        if (!assignment || file_.name(file_.u64(assignment)) != "Park_UBER" ||
            shader_option(assignment, "enable_emission") != "1" ||
            shader_option(assignment, "material_emission_color") != "200" ||
            sampler_texture(*material, assignment, "_a0") != color ||
            sampler_texture(*material, assignment, "_n0") != normal ||
            (!inner && sampler_texture(*material, assignment, "_s0") != "mYutaroOut_Ocl")) return std::nullopt;
        const auto scalar = [&](std::string_view name) { return file_.f32(material_parameter(*material, name, 12, 4)); };
        const auto rgb = [&](std::string_view name) {
            const auto offset = material_parameter(*material, name, 15, 16);
            return std::array{file_.f32(offset), file_.f32(offset + 4), file_.f32(offset + 8)};
        };
        if (inner && (scalar("soft_mesh_far_range") != 1.f || scalar("material_force_alpha") != 1.f))
            return std::nullopt;
        auto mesh = geometry(model, shape, true);
        const auto bindings = matrix_bindings(skeleton, 2);
        const auto weights = vertex_influences(file_.u64(shape + 16), 1, bindings.size());
        // Both shells use the same evaluated bone at full weight. Publish that affine directly.
        if (weights.size() != mesh.positions.size() || !std::ranges::all_of(weights, [&](const auto& weight) {
                const auto& binding = bindings[weight.joints.front()];
                return weight.weights.front() == 255 && binding.bone == 1 && binding.inverse == identity_bind;
            })) return std::nullopt;
        attach_surface_basis(mesh, shape);
        mesh.rigid_wave = drum_without_wave(model, shape);
        mesh.alpha_blend = inner;
        mesh.wisp = WispMaterial{0, std::nullopt, rgb("const_color0"),
                                 inner ? std::array<float, 3>{} : rgb("const_color2"),
                                 scalar("const_float0"), scalar("material_emission_intensity")};
        return mesh;
    }

    std::optional<DecodedGameModel> fish_water_mask(uint64_t model, uint64_t skeleton) const {
        if (file_.u16(model + 106) != 1) return std::nullopt;
        const auto shape = file_.u64(model + 40);
        const auto material = material_record(model, shape);
        if (!material || !drum_without_wave(model, shape) || file_.name(file_.u64(*material + 8)) != "mFishShadow" ||
            shader_option(file_.u64(*material + 32), "enable_water_mask_pass") != "1") return std::nullopt;
        auto mesh = geometry(model, shape, false);
        DecodedGameModel result{};
        size_t authored_bindings = 0;
        attach_skin(mesh, shape, skeleton, result.bindings, authored_bindings);
        if (mesh.skin.empty() || result.bindings.empty()) return std::nullopt;
        mesh.rigid_wave = true;
        mesh.water_mask = true;
        mesh.joint_count = static_cast<uint32_t>(result.bindings.size());
        result.attachment = -1;
        result.scene.meshes.push_back(std::move(mesh));
        return result;
    }

    EmissiveSection countdown_section(uint32_t ordinal) const {
        const auto model = model_record(countdown_board);
        if (!skeleton(model, 1) || file_.u16(model + 106) != countdown_sections || ordinal >= countdown_sections)
            throw std::invalid_argument("invalid countdown board layout");
        const auto shape = file_.u64(model + 40) + 96ull * ordinal;
        const auto material = material_record(model, shape);
        if (!file_.is(shape, "FSHP") || !material || file_.u8(shape + 90) || file_.u8(shape + 91) != 1)
            throw std::invalid_argument("invalid countdown display section");
        constexpr std::pair<std::string_view, std::string_view> state[]{
            {"gsys_render_state_mode", "translucent"}, {"gsys_render_state_display_face", "front"},
            {"gsys_render_state_blend_mode", "color"}, {"gsys_depth_test_enable", "true"},
            {"gsys_depth_test_write", "false"}, {"gsys_depth_test_func", "lequal"},
            {"gsys_color_blend_rgb_op", "add"}, {"gsys_color_blend_rgb_src_func", "src_alpha"},
            {"gsys_color_blend_rgb_dst_func", "one"}, {"gsys_color_blend_alpha_op", "add"},
            {"gsys_color_blend_alpha_src_func", "one"}, {"gsys_color_blend_alpha_dst_func", "zero"},
        };
        if (!std::ranges::all_of(state, [&](const auto& entry) {
            return render_string(*material, entry.first) == entry.second;
        })) throw std::invalid_argument("unsupported countdown blend state");
        const auto assignment = file_.u64(*material + 32);
        const auto atlas = sampler_texture(*material, assignment, "_ex0");
        const auto mask = sampler_texture(*material, assignment, "_e0");
        if (atlas.empty() || mask.empty()) throw std::invalid_argument("missing countdown display textures");
        const bool animated_mask = countdown_animated_mask(ordinal);
        const auto offset = material_parameter(*material, animated_mask ? "tex_srt0" : "tex_srt1", 30, sizeof(TextureSrt));
        const TextureSrt srt{file_.u32(offset), file_.f32(offset + 4), file_.f32(offset + 8),
                             file_.f32(offset + 12), file_.f32(offset + 16), file_.f32(offset + 20)};
        const auto static_uv = axis_aligned_texture_transform(srt);
        if (!static_uv) throw std::invalid_argument("unsupported countdown texture transform");
        const auto tint = material_parameter(*material, "const_color0", 15, 16);
        if (file_.f32(tint + 12) != 1.0f) throw std::invalid_argument("unsupported countdown emission alpha");
        const std::array glow{file_.f32(tint), file_.f32(tint + 4), file_.f32(tint + 8)};
        auto mesh = geometry(model, shape, true);
        mesh.alpha_blend = true;
        mesh.emissive = EmissiveMaterial{1, *static_uv, glow, animated_mask};
        mesh.rigid_wave = true;
        return {std::move(mesh), atlas, mask};
    }

    Mesh resident_mesh(std::string_view material, const std::optional<ResidentFaceMaterial>& face = {}) const {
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
        auto mesh = geometry(model, shape, true);
        mesh.skin = vertex_influences(file_.u64(shape + 16), 4, 30, true);
        mesh.joint_count = 30;
        mesh.texture = 0;
        if (face && resident_face_surface(entry, material)) {
            attach_surface_basis(mesh, shape);
            mesh.resident_face = face;
        }
        return mesh;
    }

    Mesh resident_head_mesh(std::string_view name, uint16_t bone, std::string_view material_name) const {
        const auto model = model_record("PlayerBody");
        const auto shape = shape_record(model, name);
        const auto material = material_record(model, shape);
        const auto head = skeleton(model, 46, false);
        if (!head || !material || file_.name(file_.u64(*material + 8)) != material_name ||
            file_.u16(shape + 84) != bone || file_.u8(shape + 90) != 1 || file_.u8(shape + 91) != 1)
            throw std::invalid_argument("unexpected authored resident head attachment");
        const auto bindings = matrix_bindings(*head, 46);
        auto mesh = geometry(model, shape, true);
        const auto influences = vertex_influences(file_.u64(shape + 16), 1, bindings.size());
        if (bindings.size() != 31 || bindings.back().bone != 31 || bindings.back().inverse != identity_bind ||
            influences.size() != mesh.positions.size() || !std::ranges::all_of(influences, [](const auto& vertex) {
                return vertex.joints[0] == 30;
            }))
            throw std::invalid_argument("unexpected authored resident head weights");

        if (material_name == "mPaint") mesh.alpha_cutoff = resident_paint_cutoff(*material);
        return mesh;
    }

    std::vector<HairSection> hair_sections(uint64_t model, uint64_t skeleton, uint32_t coverage, bool has_scalp_colors,
                                          std::vector<GameSkinBinding>& bindings) const {
        const auto count = file_.u16(model + 106);
        const auto shapes = file_.u64(model + 40);
        file_.bytes(shapes, uint64_t{count} * 96);
        std::vector<HairSection> sections;
        sections.reserve(count);
        bool has_scalp = false;
        size_t authored_bindings = 0;
        for (uint64_t i = 0; i < count; ++i) {
            const auto shape = shapes + 96 * i;
            const auto material = material_record(model, shape);
            if (!material || !file_.is(shape, "FSHP") || file_.u8(shape + 91) != 1)
                throw std::invalid_argument("invalid authored hair section");
            const auto name = file_.name(file_.u64(*material + 8));
            const bool scalp = name == "mHairSkin";
            if (!scalp && name != "mHair") throw std::invalid_argument("unsupported authored hair section");
            has_scalp |= scalp;
            const auto mask = scalp ? coverage >> 4 : coverage & 15;
            if (!mask) continue;
            if (file_.u16(shape + 84) || render_string(*material, "gsys_render_state_display_face") != "front" ||
                render_string(*material, "gsys_render_state_mode") != "mask" ||
                render_string(*material, "gsys_alpha_test_func") != "gequal")
                throw std::invalid_argument("unsupported authored hair coverage or attachment");

            const auto albedo = scalp ? scalp_albedo(*material) : "mHair_AlbGry";
            auto mesh = geometry(model, shape, true);
            mesh.alpha_cutoff = vertex_alpha_cutoff(*material);
            mesh.front_faces_only = true;
            mesh.vertex_coverage = hair_coverage(file_.u64(shape + 16), mask, mesh.positions.size());
            attach_skin(mesh, shape, skeleton, bindings, authored_bindings);
            sections.push_back({std::move(mesh), albedo, shape});
        }
        if (has_scalp != has_scalp_colors || sections.empty())
            throw std::invalid_argument("authored hair sections differ from live hair coverage");
        for (auto& section : sections) {
            if (bindings.empty() != section.mesh.skin.empty())
                throw std::invalid_argument("mixed rigid and skinned hair sections");
            section.mesh.joint_count = static_cast<uint32_t>(bindings.size());
        }
        return sections;
    }

    uint64_t model_record(std::string_view name) const {
        return named_record(file_.u64(0x28), file_.u16(0xdc), 120, "FMDL", name);
    }

    std::optional<RoomProbeGrassXluMaterial> room_probe_grass_xlu_material(uint64_t model, uint64_t shape) const {
        if (file_.name(file_.u64(shape + 8)) != room_probe_grass_xlu_name || file_.u8(shape + 90) ||
            file_.u8(shape + 91) != 1 || file_.u16(shape + 84) != 0) return {};
        const auto mat = material_record(model, shape);
        // The FMAT writes depth in its authored state. The stock cube override does not.
        if (!mat || file_.name(file_.u64(*mat + 8)) != "mGrassXlu" || file_.u8(*mat + 157) != 6 ||
            render_string(*mat, "gsys_render_state_mode") != "translucent" ||
            render_string(*mat, "gsys_cube_map_only") != "0" || alpha_faces(*mat, true) != BlendFaces::front) return {};
        const auto assignment = file_.u64(*mat + 32);
        if (!assignment || file_.name(file_.u64(assignment)) != "Park_UBER" ||
            file_.name(file_.u64(assignment + 8)) != "park_uber" ||
            park_shader_fingerprint(assignment) != 0x163baee6fd8cc6fcull ||
            shader_alias(assignment, "_ex2") != shader_alias(assignment, "_s0") ||
            !linear_anisotropic_sampler(*mat, assignment, "_n0", "mGrass_Nrm", SamplerAddress::repeat, true) ||
            !linear_anisotropic_sampler(*mat, assignment, "_s0", "mGrass_Mix", SamplerAddress::repeat, true) ||
            !linear_anisotropic_sampler(*mat, assignment, "_op0", "mGrassXlu_OP", SamplerAddress::repeat, true) ||
            !linear_anisotropic_sampler(*mat, assignment, "_ex0", "mGrassXlu_Nrm", SamplerAddress::repeat, true) ||
            !linear_anisotropic_sampler(*mat, assignment, "_ex1", "mGrass_Grd", SamplerAddress::clamp, true) ||
            !linear_anisotropic_sampler(*mat, assignment, "_ex3", "mGrass_GrdEdge", SamplerAddress::clamp, true)) return {};
        const auto uv = [&](std::string_view key) {
            const auto p = material_parameter(*mat, key, 30, sizeof(TextureSrt));
            return axis_aligned_texture_transform({file_.u32(p), file_.f32(p + 4), file_.f32(p + 8),
                file_.f32(p + 12), file_.f32(p + 16), file_.f32(p + 20)});
        };
        const auto base = uv("tex_srt0"), detail = uv("tex_srt1"), opacity = uv("tex_srt2");
        const auto scalar = [&](std::string_view key) { return file_.f32(material_parameter(*mat, key, 12, 4)); };
        if (!base || !detail || !opacity || scalar("material_game_fill_ratio") != 0.f) return {};
        RoomProbeGrassXluMaterial result{
            {*base, *detail, *opacity},
            {scalar("material_fresnel_offset"), scalar("material_metalness"),
             scalar("model_env_instance_intensity"), scalar("const_float2")},
            {scalar("material_edge_width"), scalar("material_edge_light_specular_width"),
             scalar("material_edge_light_specular_instensity"), scalar("const_float1")},
            {scalar("material_force_alpha"), file_.f32(material_parameter(*mat, "gsys_xlu_zprepass_alpha", 15, 16)),
             scalar("gsys_normalmap2_intensity"), scalar("gsys_normalmap2_base_intensity")},
        };
        if (!finite_room_probe_values(result.reflection) || !finite_room_probe_values(result.edge) ||
            !finite_room_probe_values(result.coverage) || result.coverage[0] < 0.f || result.coverage[1] < 0.f) return {};
        return result;
    }

    bool room_probe_grass_xlu_geometry(uint64_t model, uint64_t shape, RoomProbeGrassXluSource& out) const {
        out.geometry = geometry(model, shape, true);
        auto& mesh = out.geometry;
        const auto vertex = file_.u64(shape + 16);
        const auto normal = vertex_stream(vertex, "_n0");
        const auto color = vertex_stream(vertex, "_c0");
        if (normal.format != VertexFormat::snorm10x3 || color.format != VertexFormat::unorm8x4 ||
            normal.count != mesh.positions.size() || color.count != mesh.positions.size() ||
            mesh.texcoords.size() != mesh.positions.size()) return false;
        mesh.surface_normals = attributes<3>(normal);
        const auto colors = attributes<4>(color);
        out.vertex_tints.reserve(colors.size());
        for (const auto& rgba : colors) out.vertex_tints.push_back({rgba[0], rgba[1], rgba[2]});
        mesh.front_faces_only = true;
        return true;
    }

    std::optional<RoomProbeCliffFringeMaterial> room_probe_cliff_fringe_material(
        uint64_t model, uint64_t shape, std::string_view expected_name) const {
        if (file_.name(file_.u64(shape + 8)) != expected_name || file_.u8(shape + 90) ||
            file_.u8(shape + 91) != 1 || file_.u16(shape + 84) != 0) return {};
        const auto mat = material_record(model, shape);
        if (!mat || file_.name(file_.u64(*mat + 8)) != "mGrassCliffXlu" || file_.u8(*mat + 157) != 6 ||
            render_string(*mat, "gsys_render_state_mode") != "translucent" ||
            render_string(*mat, "gsys_cube_map_only") != "0" || alpha_faces(*mat) != BlendFaces::front) return {};
        const auto assignment = file_.u64(*mat + 32);
        if (!assignment || file_.name(file_.u64(assignment)) != "Park_UBER" ||
            file_.name(file_.u64(assignment + 8)) != "park_uber" ||
            park_shader_fingerprint(assignment) != 0x3cabd4c1e0eecc02ull) return {};
        struct Sampler { std::string_view role, name; uint8_t wrap_u; };
        constexpr std::array samplers{
            Sampler{"_a0", "mGrassCliffXlu_AlbGry", 0}, Sampler{"_n0", "mGrassCliffXlu_Nrm", 0},
            Sampler{"_s0", "mGrassCliffXlu_Mix", 0}, Sampler{"_op0", "mGrassCliffXlu_OP", 0},
            Sampler{"_ex1", "mGrass_Grd", 2}, Sampler{"_ex2", "mGrass_GrdEdge", 2},
        };
        const auto table = file_.u64(*mat + 64);
        for (const auto& source : samplers) {
            if (!table || sampler_texture(*mat, assignment, source.role) != source.name) return {};
            const auto index = dictionary_index(file_.u64(*mat + 72), shader_alias(assignment, source.role));
            if (!index) return {};
            const auto sampler = table + *index * 32;
            const std::array<uint8_t, 6> modes{source.wrap_u, 2, 2, 0, 0, 4};
            if (!std::ranges::equal(file_.bytes(sampler, modes.size()), modes) || file_.u16(sampler + 6) != 0x6a ||
                file_.f32(sampler + 8) != 0.f || file_.f32(sampler + 12) != 13.f || file_.f32(sampler + 16) != 0.f)
                return {};
        }
        const auto p = material_parameter(*mat, "tex_srt0", 30, sizeof(TextureSrt));
        const auto uv = axis_aligned_texture_transform({file_.u32(p), file_.f32(p + 4), file_.f32(p + 8),
            file_.f32(p + 12), file_.f32(p + 16), file_.f32(p + 20)});
        const auto scalar = [&](std::string_view key) { return file_.f32(material_parameter(*mat, key, 12, 4)); };
        if (uv != std::array{1.f, 1.f, 0.f, 0.f} || scalar("material_game_fill_ratio") != 0.f) return {};
        RoomProbeCliffFringeMaterial result{
            {scalar("material_fresnel_offset"), scalar("material_metalness"),
             scalar("model_env_instance_intensity"), scalar("inside_ao_multiply_intensity")},
            {scalar("material_edge_width"), scalar("material_edge_light_specular_width"),
             scalar("material_edge_light_specular_instensity"), scalar("const_float3")},
            {scalar("material_force_alpha"), file_.f32(material_parameter(*mat, "gsys_xlu_zprepass_alpha", 15, 16)), 0.f, 0.f},
        };
        if (!finite_room_probe_values(result.reflection) || !finite_room_probe_values(result.edge) ||
            !finite_room_probe_values(result.alpha) || result.alpha[0] < 0.f || result.alpha[1] < 0.f) return {};
        return result;
    }

    std::optional<Mesh> room_probe_cliff_fringe_geometry(uint64_t model, uint64_t shape) const {
        auto mesh = geometry(model, shape, true);
        const auto vertex = file_.u64(shape + 16);
        const auto normal = vertex_stream(vertex, "_n0");
        const auto color = vertex_stream(vertex, "_c0");
        if (normal.format != VertexFormat::snorm10x3 || color.format != VertexFormat::unorm8x4 ||
            normal.count != mesh.positions.size() || color.count != mesh.positions.size() ||
            mesh.texcoords.size() != mesh.positions.size()) return {};
        mesh.surface_normals = attributes<3>(normal);
        const auto packed_color = attributes<4>(color);
        mesh.vertex_coverage.reserve(packed_color.size());
        for (const auto& rgba : packed_color) mesh.vertex_coverage.push_back(rgba[3]);
        mesh.front_faces_only = true;
        return mesh;
    }

    std::optional<RoomProbeSoilRoadMaterial> room_probe_soil_road_material(uint64_t model, uint64_t shape) const {
        if (file_.name(file_.u64(shape + 8)) != room_probe_soil_road_shape_name || file_.u8(shape + 90) ||
            file_.u8(shape + 91) != 1 || file_.u16(shape + 84) != 0) return {};
        const auto mat = material_record(model, shape);
        if (!mat || file_.name(file_.u64(*mat + 8)) != "mRoadSoil" || file_.u8(*mat + 157) != 4) return {};
        const auto assignment = file_.u64(*mat + 32);
        if (!assignment || file_.name(file_.u64(assignment)) != "Park_UBER" ||
            file_.name(file_.u64(assignment + 8)) != "park_uber" ||
            park_shader_fingerprint(assignment) != 0x19885ee075b5d69dull) return {};
        constexpr std::pair<std::string_view, std::string_view> states[]{
            {"gsys_cube_map_only", "0"}, {"gsys_render_state_mode", "opaque"},
            {"gsys_render_state_display_face", "front"}, {"gsys_render_state_blend_mode", "none"},
            {"gsys_depth_test_enable", "true"}, {"gsys_depth_test_func", "lequal"},
            {"gsys_depth_test_write", "true"}, {"gsys_alpha_test_enable", "false"},
        };
        if (!std::ranges::all_of(states, [&](const auto& entry) { return render_string(*mat, entry.first) == entry.second; }))
            return {};
        struct Sampler { std::string_view role, name; uint8_t edge; };
        constexpr std::array samplers{
            Sampler{"_n0", "mRoadSoil_Nrm", 0}, Sampler{"_ex0", "mRoadSoil_NrmOry", 0},
            Sampler{"_s0", "mRoadSoil_Mix", 0}, Sampler{"_ex1", "mRoadSoil_Grd", 2},
        };
        const auto table = file_.u64(*mat + 64);
        for (const auto& source : samplers) {
            if (!table || sampler_texture(*mat, assignment, source.role) != source.name) return {};
            const auto index = dictionary_index(file_.u64(*mat + 72), shader_alias(assignment, source.role));
            if (!index) return {};
            const auto sampler = table + *index * 32;
            const std::array<uint8_t, 6> modes{source.edge, source.edge, 2, 0, 0, 4};
            if (!std::ranges::equal(file_.bytes(sampler, modes.size()), modes) || file_.u16(sampler + 6) != 0x6a ||
                file_.f32(sampler + 8) != 0.f || file_.f32(sampler + 12) != 13.f || file_.f32(sampler + 16) != 0.f)
                return {};
        }
        if (shader_alias(assignment, "_a0") != shader_alias(assignment, "_s0")) return {};
        const auto scalar = [&](std::string_view key) { return file_.f32(material_parameter(*mat, key, 12, 4)); };
        const auto color = [&](std::string_view key) {
            const auto offset = material_parameter(*mat, key, 15, 16);
            return RoomProbeOpaqueRow{file_.f32(offset), file_.f32(offset + 4), file_.f32(offset + 8), file_.f32(offset + 12)};
        };
        if (scalar("material_game_fill_ratio") != 0.f || color("gsys_xlu_zprepass_alpha")[0] != 1.f) return {};
        const auto transform = [&](std::string_view key) {
            const auto p = material_parameter(*mat, key, 30, sizeof(TextureSrt));
            return vr_moon_texture_transform({file_.u32(p), file_.f32(p + 4), file_.f32(p + 8),
                                              file_.f32(p + 12), file_.f32(p + 16), file_.f32(p + 20)});
        };
        const auto base_uv = transform("tex_srt0");
        const auto detail_uv = transform("tex_srt1");
        if (!base_uv || !detail_uv) return {};
        RoomProbeSoilRoadMaterial result{
            {(*base_uv)[0], (*base_uv)[1], (*detail_uv)[0], (*detail_uv)[1]},
            color("const_color3"), color("const_color4"),
            {scalar("material_fresnel_offset"), scalar("material_metalness"),
             scalar("model_env_instance_intensity"), scalar("inside_ao_multiply_intensity")},
            {scalar("const_float0"), scalar("const_float1"), scalar("const_float2"), 0.f},
            {scalar("gsys_normalmap2_intensity"), scalar("gsys_normalmap2_base_intensity"), 0.f, 0.f},
        };
        const auto finite_row = [](const auto& row) { return finite_room_probe_values(row); };
        if (!std::ranges::all_of(result.uv_rows, finite_row) || !finite_row(result.dry_edge) ||
            !finite_row(result.wet_edge) || !finite_row(result.reflection) || !finite_row(result.palette) ||
            !finite_row(result.normals)) return {};
        return result;
    }

    std::optional<Mesh> room_probe_soil_road_geometry(uint64_t model, uint64_t shape) const {
        auto mesh = geometry(model, shape, false);
        const auto normal = vertex_stream(file_.u64(shape + 16), "_n0");
        if (normal.format != VertexFormat::snorm10x3 || normal.count != mesh.positions.size()) return {};
        mesh.surface_normals = attributes<3>(normal);
        mesh.front_faces_only = true;
        return mesh;
    }

    std::optional<RoomProbeWindowSection> room_probe_window_section(size_t index) const {
        const auto model = model_record(room_probe_window_model);
        const auto ordinal = index + 1;
        if (ordinal >= file_.u16(model + 106)) return {};
        const auto shape = shape_record(model, room_probe_window_shapes.at(index));
        if (shape != file_.u64(model + 40) + ordinal * 96 || file_.u8(shape + 90) != 0 ||
            file_.u8(shape + 91) != 1 || file_.u16(shape + 84) != 0) return {};
        const auto material = material_record(model, shape);
        const auto material_name = index == 0 ? "mWindowEnvColor" : "mWindowEnvTopColor";
        if (!material || file_.name(file_.u64(*material + 8)) != material_name || file_.u8(*material + 157) != 2)
            return {};
        const auto assignment = file_.u64(*material + 32);
        // The exact rigid material observed in both greenhouse cube writer shapes on 3.0.3.
        if (!assignment || file_.name(file_.u64(assignment)) != "Park_UBER" ||
            file_.name(file_.u64(assignment + 8)) != "park_uber" ||
            park_shader_fingerprint(assignment) != 0xf7424e145de09b47ull) return {};
        constexpr std::pair<std::string_view, std::string_view> state[]{
            {"gsys_cube_map_only", "0"}, {"gsys_render_state_mode", "opaque"},
            {"gsys_render_state_display_face", "front"}, {"gsys_render_state_blend_mode", "none"},
            {"gsys_depth_test_enable", "true"}, {"gsys_depth_test_func", "lequal"},
            {"gsys_depth_test_write", "true"}, {"gsys_alpha_test_enable", "false"},
        };
        if (!std::ranges::all_of(state, [&](const auto& entry) {
                return render_string(*material, entry.first) == entry.second;
            })) return {};
        const auto samplers = file_.u64(*material + 64);
        const auto matches_sampler = [&](std::string_view role, std::string_view texture,
                                         const std::array<uint8_t, 6>& modes) {
            if (sampler_texture(*material, assignment, role) != texture) return false;
            const auto sampler_index = dictionary_index(file_.u64(*material + 72), shader_alias(assignment, role));
            if (!sampler_index || !samplers) return false;
            const auto sampler = samplers + *sampler_index * 32;
            return std::ranges::equal(file_.bytes(sampler, modes.size()), modes) &&
                file_.u16(sampler + 6) == 0x6a && file_.f32(sampler + 8) == 0.f &&
                file_.f32(sampler + 12) == 13.f && file_.f32(sampler + 16) == 0.f;
        };
        if (!matches_sampler("_e0", "mWindowEnv_Emm", {0, 2, 2, 0, 0, 4}) ||
            !matches_sampler("_ex0", "mWindowEnvColor_Grd", {2, 2, 2, 0, 0, 4})) return {};
        const auto scalar = [&](std::string_view key) { return file_.f32(material_parameter(*material, key, 12, 4)); };
        if (scalar("material_game_fill_ratio") != 0.f ||
            file_.f32(material_parameter(*material, "gsys_xlu_zprepass_alpha", 15, 16)) != 1.f) return {};
        const auto offset = material_parameter(*material, "tex_srt0", 30, sizeof(TextureSrt));
        const TextureSrt srt{file_.u32(offset), file_.f32(offset + 4), file_.f32(offset + 8),
                             file_.f32(offset + 12), file_.f32(offset + 16), file_.f32(offset + 20)};
        if (axis_aligned_texture_transform(srt) != std::array{1.f, 1.f, 0.f, 0.f}) return {};
        auto mesh = geometry(model, shape, true);
        RoomProbeWindowSection result{
            .indices = std::move(mesh.indices),
            .gradient_rows = {scalar("const_float0"), scalar("const_float1"),
                              scalar("const_float2"), scalar("const_float3")},
            .emission_intensity = scalar("material_emission_intensity"),
        };
        if (mesh.positions.size() != mesh.texcoords.size() || !finite_room_probe_values(result.gradient_rows) ||
            !std::isfinite(result.emission_intensity) || result.emission_intensity < 0.f) return {};
        result.vertices.reserve(mesh.positions.size());
        for (size_t vertex = 0; vertex < mesh.positions.size(); ++vertex)
            result.vertices.push_back({mesh.positions[vertex], mesh.texcoords[vertex]});
        return result;
    }

    std::optional<RoomProbeOpaqueMaterial> room_probe_opaque_material(
        uint64_t model, uint32_t ordinal, std::optional<RoomProbeOpaqueProfile> requested,
        uint64_t& shape, std::array<std::string_view, 4>& textures) const {
        if (ordinal >= file_.u16(model + 106)) return {};
        shape = file_.u64(model + 40) + uint64_t{ordinal} * 96;
        file_.bytes(shape, 96);
        if (!file_.is(shape, "FSHP") || file_.u16(shape + 84) || file_.u8(shape + 90) || file_.u8(shape + 91) != 1)
            return {};
        const auto material = material_record(model, shape);
        if (!material) return {};
        const auto assignment = file_.u64(*material + 32);
        if (!assignment || file_.name(file_.u64(assignment)) != "Park_UBER" ||
            file_.name(file_.u64(assignment + 8)) != "park_uber") return {};

        RoomProbeOpaqueMaterial result{};
        switch (park_shader_fingerprint(assignment)) {
        case 0x28defde70828d672ull: result.profile = RoomProbeOpaqueProfile::room_surface; break;
        case 0x0bf5b454e03b1e03ull: result.profile = RoomProbeOpaqueProfile::room_detail; break;
        case 0x6c18869470850142ull: result.profile = RoomProbeOpaqueProfile::wall_surface; break;
        case 0x0745f0c51af48803ull: result.profile = RoomProbeOpaqueProfile::cutout_foliage; break;
        case 0x82c98eac165529d0ull: result.profile = RoomProbeOpaqueProfile::wood_fence; break;
        default: return {};
        }
        if (requested ? result.profile != *requested : result.profile > RoomProbeOpaqueProfile::room_detail) return {};
        const bool foliage = result.profile == RoomProbeOpaqueProfile::cutout_foliage;
        const bool fence = result.profile == RoomProbeOpaqueProfile::wood_fence;
        const size_t slots = foliage ? 4 : 3;
        if (file_.u8(*material + 157) != slots) return {};
        constexpr std::pair<std::string_view, std::string_view> state[]{
            {"gsys_cube_map_only", "0"}, {"gsys_render_state_blend_mode", "none"},
            {"gsys_depth_test_enable", "true"}, {"gsys_depth_test_func", "lequal"},
            {"gsys_depth_test_write", "true"},
        };
        for (const auto& [key, expected] : state)
            if (render_string(*material, key) != expected) return {};
        if (render_string(*material, "gsys_render_state_mode") != (foliage ? "mask" : "opaque") ||
            render_string(*material, "gsys_render_state_display_face") != (foliage ? "both" : "front") ||
            render_string(*material, "gsys_alpha_test_enable") != (foliage ? "true" : "false") ||
            (foliage && render_string(*material, "gsys_alpha_test_func") != "gequal")) return {};
        result.cull = foliage ? RoomProbeCubeCull::none : RoomProbeCubeCull::back;

        constexpr std::array<std::string_view, 4> roles{"_a0", "_n0", "_s0", "_op0"};
        const auto samplers = file_.u64(*material + 64);
        if (!samplers) return {};
        for (size_t i = 0; i < slots; ++i) {
            textures[i] = sampler_texture(*material, assignment, roles[i]);
            if (textures[i].empty()) return {};
            const auto sampler_index = dictionary_index(file_.u64(*material + 72), shader_alias(assignment, roles[i]));
            if (!sampler_index) return {};
            const auto sampler = samplers + *sampler_index * 32;
            const auto wrap_v = file_.u8(sampler + 1);
            const bool original_mix = i == 2 && result.profile <= RoomProbeOpaqueProfile::room_detail;
            if (wrap_v > (original_mix ? 1 : 0) ||
                !std::ranges::equal(file_.bytes(sampler, 6), std::array<uint8_t, 6>{0, wrap_v, 2, 0, 0, 4}) ||
                file_.u16(sampler + 6) != 0x6a || file_.f32(sampler + 8) != 0.f ||
                file_.f32(sampler + 12) != 13.f || file_.f32(sampler + 16) != 0.f) return {};
            if (i == 2) result.mirror_mix_v = wrap_v == 1;
        }
        if (fence && (shader_alias(assignment, "_ex0") != shader_alias(assignment, "_s0") ||
                      sampler_texture(*material, assignment, "_ex0") != textures[2])) return {};

        const auto identity_srt = [&](std::string_view key) {
            const auto offset = material_parameter(*material, key, 30, sizeof(TextureSrt));
            const TextureSrt srt{file_.u32(offset), file_.f32(offset + 4), file_.f32(offset + 8),
                                 file_.f32(offset + 12), file_.f32(offset + 16), file_.f32(offset + 20)};
            return axis_aligned_texture_transform(srt) == std::array{1.f, 1.f, 0.f, 0.f};
        };
        if (!identity_srt("tex_srt0") || (fence && !identity_srt("tex_srt1"))) return {};

        const auto scalar = [&](std::string_view key) { return file_.f32(material_parameter(*material, key, 12, 4)); };
        const auto color = [&](std::string_view key) {
            const auto p = material_parameter(*material, key, 15, 16);
            return std::array{file_.f32(p), file_.f32(p + 4), file_.f32(p + 8), file_.f32(p + 12)};
        };
        result.inside_ao_multiply_intensity = scalar("inside_ao_multiply_intensity");
        result.fresnel_offset = scalar("material_fresnel_offset");
        result.metalness = scalar("material_metalness");
        result.force_alpha = scalar("material_force_alpha");
        result.ibl_albedo_brightness = scalar("ibl_const_albedo_brightness");
        result.game_fill_ratio = scalar("material_game_fill_ratio");
        result.environment_intensity = scalar("model_env_instance_intensity");
        result.game_fill_color = color("material_game_fill_color");
        result.zprepass_alpha = color("gsys_xlu_zprepass_alpha");
        if (foliage) {
            result.alpha_cutoff = scalar("gsys_alpha_test_ref_value");
            result.skin_up = scalar("material_skin_up_param");
            if (!std::isfinite(result.alpha_cutoff) || result.alpha_cutoff < 0.f || result.alpha_cutoff > 1.f ||
                !std::isfinite(result.skin_up) || result.skin_up <= 0.f) return {};
        }
        if (!finite_room_probe_values(std::array{result.inside_ao_multiply_intensity, result.fresnel_offset,
                                                result.metalness, result.force_alpha, result.ibl_albedo_brightness,
                                                result.game_fill_ratio, result.environment_intensity}) ||
            !finite_room_probe_values(result.game_fill_color) || !finite_room_probe_values(result.zprepass_alpha))
            return {};
        return result;
    }

    std::vector<std::array<float, 4>> room_probe_wall_colors(uint64_t shape, size_t positions) const {
        const auto stream = vertex_stream(file_.u64(shape + 16), "_c0");
        if (stream.format != VertexFormat::unorm8x4 || stream.count != positions)
            throw std::invalid_argument("Unsupported original greenhouse wall color stream");
        return attributes<4>(stream);
    }

    std::vector<std::array<float, 2>> room_probe_fence_uv1(uint64_t shape, size_t positions) const {
        const auto stream = vertex_stream(file_.u64(shape + 16), "_u1");
        if (stream.format != VertexFormat::unorm16x2 || stream.count != positions)
            throw std::invalid_argument("Unsupported original wood-fence UV1 stream");
        return attributes<2>(stream);
    }

    std::optional<std::vector<float>> procedural_grass_pins(uint64_t vertex, size_t vertices) const {
        const auto stream = vertex_stream(vertex, "_c0");
        if (stream.format != VertexFormat::unorm8x4 || stream.count != vertices) return {};
        const auto colors = attributes<4>(stream);
        std::vector<float> pins;
        pins.reserve(vertices);
        for (const auto& color : colors) pins.push_back(color[3]);
        return pins;
    }

    std::optional<Mesh> field_grass(std::string_view model_name, std::string_view shape_name) const {
        const auto model = model_record(model_name);
        const auto shape = shape_record(model, shape_name);
        const auto material = material_record(model, shape);
        if (!root_surface(shape) || !material || file_.name(file_.u64(*material + 8)) != "mProcGrass") return {};
        const auto assignment = file_.u64(*material + 32);
        if (!assignment || file_.name(file_.u64(assignment)) != "Park_UBER" ||
            file_.name(file_.u64(assignment + 8)) != "park_uber") return {};
        // Main programs v01064 and v01088 share blade pinning. The latter also retracts the blade height.
        constexpr uint64_t border = 0xebf4033af1458a0cull, lawn = 0xdd7d03fd6bbf43abull;
        const auto options = park_shader_fingerprint(assignment);
        if (options != border && options != lawn) return {};
        auto mesh = geometry(model, shape, false);
        auto pins = procedural_grass_pins(file_.u64(shape + 16), mesh.positions.size());
        if (!pins) return {};
        mesh.field_grass = Mesh::FieldGrass{std::move(*pins), options == lawn};
        return mesh;
    }

    std::optional<RoomProbeProcGrassSource> room_probe_proc_grass(uint64_t model, uint64_t shape) const {
        if (!root_surface(shape) || file_.u8(shape + 91) != 1 || shape_name(shape) != "CliffC__mProcGrass") return {};
        const auto material = material_record(model, shape);
        if (!material || file_.name(file_.u64(*material + 8)) != "mProcGrass") return {};
        constexpr std::pair<std::string_view, std::string_view> states[]{
            {"gsys_render_state_mode", "opaque"}, {"gsys_render_state_display_face", "front"},
            {"gsys_render_state_blend_mode", "none"}, {"gsys_depth_test_enable", "true"},
            {"gsys_depth_test_write", "true"}, {"gsys_depth_test_func", "lequal"},
            {"gsys_alpha_test_enable", "false"},
        };
        if (!std::ranges::all_of(states, [&](const auto& state) {
                return render_string(*material, state.first) == state.second;
            })) return {};
        const auto assignment = file_.u64(*material + 32);
        // Park_UBER v03699, cube vertex 2991eee00067670c and fragment 217a7794015f9b66.
        if (!assignment || file_.name(file_.u64(assignment)) != "Park_UBER" ||
            file_.name(file_.u64(assignment + 8)) != "park_uber" ||
            park_shader_fingerprint(assignment) != 0xf98fb87602240e6eull ||
            !linear_anisotropic_sampler(*material, assignment, "_n0", "mGrass_Nrm", SamplerAddress::repeat, true) ||
            !linear_anisotropic_sampler(*material, assignment, "_ex1", "mGrass_Grd", SamplerAddress::clamp, true) ||
            !linear_anisotropic_sampler(*material, assignment, "_ex2", "mGrass_GrdEdge", SamplerAddress::clamp, true))
            return {};

        const auto scalar = [&](std::string_view name) { return file_.f32(material_parameter(*material, name, 12, 4)); };
        if (scalar("const_float0") != 0.f || scalar("material_game_fill_ratio") != 0.f ||
            scalar("material_force_alpha") != 1.f ||
            file_.f32(material_parameter(*material, "gsys_xlu_zprepass_alpha", 15, 16)) != 1.f) return {};
        const auto uv = material_parameter(*material, "tex_srt1", 30, sizeof(TextureSrt));
        const auto transform = axis_aligned_texture_transform(TextureSrt{file_.u32(uv), file_.f32(uv + 4),
            file_.f32(uv + 8), file_.f32(uv + 12), file_.f32(uv + 16), file_.f32(uv + 20)});
        if (!transform) return {};
        RoomProbeProcGrassSource source;
        source.material = {*transform,
            {scalar("material_roughness"), scalar("material_fresnel_offset"), scalar("material_metalness"),
             scalar("material_occlusion")},
            {scalar("const_float1"), scalar("const_float3"), scalar("const_float6"),
             scalar("model_env_instance_intensity")}};
        const auto unit = [](float value) { return value >= 0.f && value <= 1.f; };
        const auto& palette = source.material.palette;
        if (!std::ranges::all_of(source.material.surface, unit) || !unit(palette[0]) ||
            !std::isfinite(palette[1]) || palette[1] <= 0.f || !std::isfinite(palette[2]) ||
            !std::isfinite(palette[3])) return {};

        auto mesh = geometry(model, shape, false);
        const auto vertex_buffer = file_.u64(shape + 16);
        const auto normal = vertex_stream(vertex_buffer, "_n0");
        const auto pins = procedural_grass_pins(vertex_buffer, mesh.positions.size());
        if (normal.format != VertexFormat::snorm10x3 || normal.count != mesh.positions.size() || !pins) return {};
        const auto normals = attributes<3>(normal);
        source.vertices.reserve(mesh.positions.size());
        for (size_t i = 0; i < mesh.positions.size(); ++i)
            source.vertices.push_back({mesh.positions[i], normals[i], (*pins)[i]});
        source.indices = std::move(mesh.indices);
        return source;
    }

    uint64_t shape_record(uint64_t model, std::string_view name) const {
        return named_record(file_.u64(model + 40), file_.u16(model + 106), 96, "FSHP", name);
    }

    uint64_t design_section(uint64_t model, std::string_view name, std::string_view material,
                            std::string_view albedo, bool skinned) const {
        const auto shape = shape_record(model, name);
        const auto part = section(model, shape, skinned, skinned ? SectionUse::field : SectionUse::standard);
        if (!part || part->name != name || part->material != material || part->color != albedo ||
            !part->opacity.empty() || part->alpha_blend || part->alpha_cutoff ||
            file_.u8(shape + 91) != 1 || (file_.u8(shape + 90) != 0) != skinned)
            throw std::invalid_argument("unexpected authored design section");
        return shape;
    }

    void world_skin(Mesh& mesh, uint64_t model, uint64_t shape, std::span<const GameSkinBinding> bindings) const {
        if (bindings.empty()) return;
        mesh.joint_count = static_cast<uint32_t>(bindings.size());
        const auto active = file_.u8(shape + 90);
        if (active) {
            const auto skeleton = file_.u64(model + 24);
            file_.bytes(skeleton, 64);
            const auto bones = file_.u16(skeleton + 56);
            if (!file_.is(skeleton, "FSKL") || !bones || bones > 256 || active > 4)
                throw std::invalid_argument("invalid world model skin skeleton");
            const auto authored = matrix_bindings(skeleton, bones);
            if (authored.empty() || authored.size() > bindings.size() ||
                !std::ranges::equal(authored, bindings.first(authored.size()), [](const auto& a, const auto& b) {
                    return a.bone == b.bone && a.inverse == b.inverse;
                }))
                throw std::invalid_argument("world model matrix bindings differ from the authored section");
            mesh.skin = vertex_influences(file_.u64(shape + 16), active, authored.size());
            if (mesh.skin.size() != mesh.positions.size()) throw std::invalid_argument("invalid world skin vertex count");
        } else {
            const auto bone = file_.u16(shape + 84);
            const auto local = std::ranges::find_if(bindings, [&](const auto& bind) {
                return bind.bone == bone && bind.inverse == identity_bind;
            });
            if (local == bindings.end()) throw std::invalid_argument("missing world model rigid attachment");
            const auto slot = static_cast<uint8_t>(local - bindings.begin());
            mesh.skin.assign(mesh.positions.size(), SkinInfluence{{slot, 0, 0, 0}, {255, 0, 0, 0}});
        }
    }

    struct SurfaceSection {
        uint64_t shape, material;
        std::string_view material_name;
    };

    std::vector<SurfaceSection> material_surfaces(uint64_t model, std::span<const std::string_view> names,
                                                  bool only_shape = false) const {
        const auto count = file_.u16(model + 106);
        const auto shapes = file_.u64(model + 40);
        file_.bytes(shapes, uint64_t{count} * 96);
        std::vector<SurfaceSection> result;
        if (only_shape && count != 1) throw std::invalid_argument("expected one authored surface shape");
        for (uint64_t i = 0; i < count; ++i) {
            const auto shape = shapes + i * 96;
            const auto material = material_record(model, shape);
            if (!file_.is(shape, "FSHP") || !material) throw std::invalid_argument("invalid authored surface shape");
            const auto name = file_.name(file_.u64(*material + 8));
            if (std::ranges::find(names, name) == names.end()) continue;
            if (file_.u8(shape + 91) != 1)
                throw std::invalid_argument("expected one authored mesh for the surface");
            result.push_back({shape, *material, name});
        }
        if (result.empty()) throw std::invalid_argument("missing authored surface material");
        return result;
    }

    SurfaceSection material_surface(uint64_t model, std::span<const std::string_view> names,
                                    bool only_shape = false) const {
        const auto matches = material_surfaces(model, names, only_shape);
        if (matches.size() != 1) throw std::invalid_argument("expected one authored mesh for the surface");
        return matches.front();
    }

    std::string_view shape_name(uint64_t shape) const { return file_.name(file_.u64(shape + 8)); }

    void decode_shoreline_coverage(const SurfaceSection& section, Mesh& mesh) const {
        const auto stream = vertex_stream(file_.u64(section.shape + 16), "_c0");
        if ((mesh.water != WaterSurface::ocean && alpha_faces(section.material) != BlendFaces::front) ||
            stream.format != VertexFormat::unorm8x4 || stream.count != mesh.positions.size())
            throw std::invalid_argument("unsupported authored shoreline coverage");
        mesh.vertex_coverage.reserve(stream.count);
        for (uint64_t i = 0; i < stream.count; ++i)
            mesh.vertex_coverage.push_back(file_.u8(stream.offset + i * stream.stride + 3) / 255.f);
    }

    // The stock water programs read these authored rows from the Park_UBER material block.
    std::optional<StockWaterMaterial> stock_water_material(uint64_t material) const {
        try {
            StockWaterMaterial water{};
            for (size_t i = 0; i < 5; ++i) {
                const auto offset = material_parameter(material, "const_color" + std::to_string(i), 15, 16);
                for (size_t c = 0; c < 4; ++c) water.rows[i][c] = file_.f32(offset + 4 * c);
            }
            const auto scalar = [&](const std::string& name) {
                return file_.f32(material_parameter(material, name, 12, 4));
            };
            for (size_t i = 0; i < 8; ++i) water.rows[5 + i / 4][i % 4] = scalar("const_float" + std::to_string(i));
            water.rows[7] = {scalar("material_roughness"), scalar("material_fresnel_offset"),
                             scalar("water_fog_start_depth"), scalar("water_fog_limit_depth")};
            water.rows[8] = {scalar("water_fog_limit_alpha"), 1.f, 0.f, 0.f};
            const bool finite_rows = std::ranges::all_of(water.rows, [](const auto& row) {
                return std::ranges::all_of(row, [](float value) { return std::isfinite(value); });
            });
            if (!finite_rows || !(water.rows[7][2] < water.rows[7][3])) return std::nullopt;
            return water;
        } catch (const std::invalid_argument&) {
            return std::nullopt;
        }
    }

    // Park shoreline programs 668f14369a81bea2, 82549b79f473ba2f and b990a82ebc37b161 fade submerged
    // rock into the seabed color, clamp(probe * const_color0 + const_color1), by vertex alpha squared.
    // Such sections join the seabed pass with one minus their vertex alpha as coverage.
    bool decode_submerged_blend(const SurfaceSection& section, Mesh& mesh) const {
        constexpr std::array<std::array<float, 3>, 2> seabed{{{0.3f, 0.19f, 0.124f}, {0.f, 0.0155248f, 0.0203023f}}};
        try {
            for (size_t i = 0; i < seabed.size(); ++i) {
                const auto offset = material_parameter(section.material, "const_color" + std::to_string(i), 15, 16);
                for (size_t c = 0; c < 3; ++c)
                    if (std::abs(file_.f32(offset + 4 * c) - seabed[i][c]) > 1e-4f) return false;
            }
            const auto colors = unorm_vertex_colors(section.shape, mesh.positions.size());
            if (colors.size() != mesh.positions.size()) return false;
            mesh.vertex_coverage.resize(colors.size());
            // Coverage 1 is plain seabed, the default for meshes without the stream. Rock carries its
            // coverage offset by 2 so the seabed pass knows not to read its albedo as the island mask.
            for (size_t i = 0; i < colors.size(); ++i) mesh.vertex_coverage[i] = 3.f - colors[i][3] / 255.f;
            return true;
        } catch (const std::invalid_argument&) {
            return false;
        }
    }

    bool decode_ocean_base_wave(const SurfaceSection& section, Mesh& mesh) const {
        const auto shader = file_.u64(section.material + 32);
        if (!shader || file_.name(file_.u64(shader)) != "Park_UBER" ||
            file_.name(file_.u64(shader + 8)) != "park_uber" ||
            shader_option(shader, "normal_texcoord") != "2" || shader_option(shader, "tex_coord2_uv") != "0" ||
            shader_option(shader, "tex_coord2_mtx") != "2" ||
            sampler_texture(section.material, shader, "_n0", SamplerAddress::repeat) != ocean_base_normal ||
            sampler_texture(section.material, shader, "_ind", SamplerAddress::repeat) != wave_foam_textures.normal)
            return false;
        const auto transform = [&](std::string_view name) {
            const auto at = material_parameter(section.material, name, 30, sizeof(TextureSrt));
            return axis_aligned_texture_transform(TextureSrt{file_.u32(at), file_.f32(at + 4), file_.f32(at + 8),
                file_.f32(at + 12), file_.f32(at + 16), file_.f32(at + 20)});
        };
        const auto scale = material_parameter(section.material, "indirect_scale", 13, 8);
        if (transform("tex_srt0") != std::array{1.f, 1.f, 0.f, 0.f} || transform("tex_srt2") != ocean_base_uv ||
            std::array{file_.f32(scale), file_.f32(scale + 4)} != ocean_indirect_scale) return false;
        const auto vertex = file_.u64(section.shape + 16);
        if (!dictionary_index(file_.u64(vertex + 16), "_u0")) return false;
        mesh.texcoords = attributes<2>(vertex, "_u0");
        if (mesh.water == WaterSurface::ocean) decode_shoreline_coverage(section, mesh);
        return true;
    }

    std::array<float, 4> decode_shoreline_foam(const SurfaceSection& section, Mesh& mesh,
                                              std::shared_ptr<const ShorelineFoamClip> clip) const {
        const auto material = section.material;
        const auto shader = file_.u64(material + 32);
        const bool wave = section.material_name == "mWaveFoam";
        const auto& textures = wave ? wave_foam_textures : white_foam_textures;
        constexpr std::pair<std::string_view, std::string_view> options[]{
            {"tex_coord0_uv", "0"}, {"tex_coord0_mtx", "0"}, {"tex_coord0_calc", "0"},
            {"tex_coord1_uv", "1"}, {"tex_coord1_mtx", "1"}, {"tex_coord1_calc", "0"},
            {"material_alpha", "200"}, {"material_alpha_channel", "3"},
        };
        const auto base_v = wave ? SamplerAddress::clamp : SamplerAddress::repeat;
        if (!shader || file_.name(file_.u64(shader)) != "Park_UBER" || file_.name(file_.u64(shader + 8)) != "park_uber" ||
            render_string(material, "gsys_render_state_mode") != "translucent" ||
            !std::ranges::all_of(options, [&](const auto& entry) { return shader_option(shader, entry.first) == entry.second; }) ||
            sampler_texture(material, shader, "_a0", SamplerAddress::repeat, base_v) != textures.base ||
            sampler_texture(material, shader, "_ex0", SamplerAddress::repeat) != textures.indirection ||
            (wave && (sampler_texture(material, shader, "_ex2", SamplerAddress::repeat) != textures.origin ||
                      sampler_texture(material, shader, "_ind", SamplerAddress::repeat) != textures.normal ||
                      shader_option(shader, "tex_coord2_uv") != "0" || shader_option(shader, "tex_coord2_mtx") != "2" ||
                      shader_option(shader, "tex_coord2_calc") != "0")))
            throw std::invalid_argument("unsupported authored shoreline foam " + std::string(section.material_name));

        decode_shoreline_coverage(section, mesh);
        auto& foam = mesh.shoreline_foam.emplace();
        foam.wave = wave;
        foam.clip = std::move(clip);
        constexpr std::array transforms{"tex_srt0", "tex_srt1", "tex_srt2"};
        std::array<std::array<float, 4>, 3> uv{};
        for (size_t lane = 0; lane < (wave ? 3u : 2u); ++lane) {
            const auto at = material_parameter(material, transforms[lane], 30, sizeof(TextureSrt));
            const TextureSrt srt{file_.u32(at), file_.f32(at + 4), file_.f32(at + 8), file_.f32(at + 12),
                                 file_.f32(at + 16), file_.f32(at + 20)};
            foam.translation_base[lane] = srt.translate_v;
            // Wave's first lane has an authored identity in 3DS Max coordinates and no V animation.
            if (srt.mode == 2 && wave && lane == 0 && srt.scale_u == 1.f && srt.scale_v == 1.f &&
                srt.angle == 0.f && srt.translate_u == 0.f && srt.translate_v == 0.f && !foam.clip->translate_v[lane]) {
                uv[lane] = {1.f, 1.f, 0.f, 0.f};
                continue;
            }
            const auto transform = axis_aligned_texture_transform(srt);
            if (!transform) throw std::invalid_argument("unsupported authored shoreline foam texture transform");
            uv[lane] = *transform;
            foam.translation_scale[lane] = srt.scale_v;
        }

        const auto scalar = [&](std::string_view name) { return file_.f32(material_parameter(material, name, 12, 4)); };
        foam.factors = {scalar("const_float0"), scalar("const_float1"), scalar("const_float2"), scalar("const_float3")};
        const auto indirect_scale = material_parameter(material, "indirect_scale", 13, 8);
        const std::array scale{file_.f32(indirect_scale), file_.f32(indirect_scale + 4)};
        const auto alpha = scalar("material_force_alpha") *
            file_.f32(material_parameter(material, "gsys_xlu_zprepass_alpha", 15, 16));
        const auto finite = [](float value) { return std::isfinite(value); };
        if (!std::ranges::all_of(foam.factors, finite) || !std::ranges::all_of(scale, finite) ||
            !(alpha >= 0.f && alpha <= 1.f))
            throw std::invalid_argument("invalid authored shoreline foam controls");

        const auto vertex = file_.u64(section.shape + 16);
        const auto color = vertex_stream(vertex, "_c0");
        std::vector<std::array<float, 2>> secondary_uv;
        if (dictionary_index(file_.u64(vertex + 16), "_u1")) secondary_uv = attributes<2>(vertex, "_u1");
        if (wave && secondary_uv.empty()) throw std::invalid_argument("missing wave foam secondary UV");
        const auto transform = [&](const std::array<float, 2>& value, size_t lane) {
            return std::array{value[0] * uv[lane][0] + uv[lane][2], value[1] * uv[lane][1] + uv[lane][3]};
        };
        mesh.shoreline_foam_vertices.reserve(mesh.positions.size());
        for (size_t i = 0; i < mesh.positions.size(); ++i) {
            // Some white foam shapes leave UV1 unbound. The stock generic attribute evaluates to zero.
            const auto indirect = transform(secondary_uv.empty() ? std::array{0.f, 0.f} : secondary_uv[i], 1);
            const auto origin = transform(mesh.texcoords[i], 2);
            const auto blend = file_.u8(color.offset + i * color.stride) / 255.f;
            mesh.shoreline_foam_vertices.push_back({{indirect[0], indirect[1], blend},
                                                     {origin[0], origin[1], scale[0], scale[1]}});
            mesh.texcoords[i] = transform(mesh.texcoords[i], 0);
            mesh.vertex_coverage[i] *= alpha;
        }
        mesh.alpha_blend = true;
        mesh.front_faces_only = true;
        mesh.casts_directional_shadow = false;
        mesh.rigid_wave = shader_option(shader, "enable_field") == "0";
        const auto tint = material_parameter(material, "const_color0", 15, 16);
        return {file_.f32(tint), file_.f32(tint + 4), file_.f32(tint + 8), 1.f};
    }

    std::vector<std::string_view> surface_textures(const SurfaceSection& surface) const {
        const auto count = file_.u8(surface.material + 157);
        const auto textures = file_.u64(surface.material + 48);
        file_.bytes(textures, uint64_t{count} * 8);
        std::vector<std::string_view> result;
        result.reserve(count);
        for (uint64_t i = 0; i < count; ++i)
            result.push_back(file_.name(file_.u64(textures + i * 8)));
        return result;
    }

    std::vector<SurfaceSection> single_mesh_surfaces(uint64_t model) const {
        const auto count = file_.u16(model + 106);
        const auto shapes = file_.u64(model + 40);
        file_.bytes(shapes, uint64_t{count} * 96);
        std::vector<SurfaceSection> result;
        for (uint64_t i = 0; i < count; ++i) {
            const auto shape = shapes + i * 96;
            if (!file_.is(shape, "FSHP")) throw std::invalid_argument("invalid authored surface shape");
            if (file_.u8(shape + 91) != 1) continue;
            const auto material = material_record(model, shape);
            if (!material) throw std::invalid_argument("invalid authored surface material");
            result.push_back({shape, *material, file_.name(file_.u64(*material + 8))});
        }
        return result;
    }

    bool house_root_attached(uint64_t model, uint64_t shape, size_t vertices) const {
        const auto source = file_.u64(model + 24);
        file_.bytes(source, 64);
        const auto bones = file_.u16(source + 56);
        if (!skeleton(model, bones) || file_.name(file_.u64(file_.u64(source + 16))) != "Root" ||
            file_.u16(shape + 84)) return false;
        const auto influences = file_.u8(shape + 90);
        if (!influences) return true;
        if (influences != 1) return false;
        // Some walls use the root skin matrix alongside animated fixtures in the same archive.
        const auto bindings = matrix_bindings(source, bones);
        const auto weights = vertex_influences(file_.u64(shape + 16), influences, bindings.size());
        return weights.size() == vertices && std::ranges::all_of(weights, [&](const auto& vertex) {
            const auto& bind = bindings[vertex.joints[0]];
            return bind.bone == 0 && bind.inverse == identity_bind;
        });
    }

    Mesh rigid_house_shell(uint64_t model, const SurfaceSection& surface) const {
        auto mesh = geometry(model, surface.shape, true);
        if (!house_root_attached(model, surface.shape, mesh.positions.size()))
            throw std::invalid_argument("expected a rigid house surface on the identity root");
        return mesh;
    }

    Texture winter_snow_color(const SurfaceSection& surface, std::string_view diffuse) const {
        const auto assignment = file_.u64(surface.material + 32);
        if (!assignment || shader_option(assignment, "material_diffuse_color") != diffuse ||
            render_string(surface.material, "gsys_render_state_mode") != "opaque" ||
            render_string(surface.material, "gsys_depth_test_write") != "true")
            throw std::invalid_argument("unexpected authored snow material");
        const auto pigment = material_parameter(surface.material, "const_color0", 15, 16);
        Texture color{1, 1, {0, 0, 0, 255}};
        for (size_t i = 0; i < 3; ++i) {
            const float linear = file_.f32(pigment + i * 4);
            if (!(linear >= 0.f && linear <= 1.f)) throw std::invalid_argument("invalid snow pigment");
            const float display = linear <= .0031308f ? 12.92f * linear : 1.055f * std::pow(linear, 1.f / 2.4f) - .055f;
            color.rgba[i] = static_cast<uint8_t>(std::lround(display * 255.f));
        }
        return color;
    }

    Texture construction_snow_color(uint64_t model, uint64_t shape) const {
        const auto material = material_record(model, shape);
        if (!material || file_.name(file_.u64(*material + 8)) != "mWinterSnow")
            throw std::invalid_argument("missing authored construction snow material");
        return winter_snow_color({shape, *material, "mWinterSnow"}, "200");
    }

    bool rigid_plant_root(uint64_t model) const {
        const auto source = file_.u64(model + 24);
        file_.bytes(source, 64);
        return skeleton(model, file_.u16(source + 56)).has_value();
    }

    bool root_surface(uint64_t shape) const {
        return file_.u16(shape + 84) == 0 && file_.u8(shape + 90) == 0;
    }

    std::optional<PlantWindMesh> field_plant_wind(uint64_t model, uint64_t shape, size_t vertices) const {
        const auto material = material_record(model, shape);
        if (!material || !root_surface(shape) || !skeleton(model, 1)) return {};
        const auto assignment = file_.u64(*material + 32);
        if (!assignment || file_.name(file_.u64(assignment)) != "Park_UBER" ||
            file_.name(file_.u64(assignment + 8)) != "park_uber" ||
            shader_option(assignment, "enable_tree_wave") != "1" ||
            shader_option(assignment, "enable_soft_mesh") != "0") return {};
        const auto stream = vertex_stream(file_.u64(shape + 16), "_c0");
        if (stream.format != VertexFormat::half4 || stream.count != vertices) return {};
        const auto scalar = [&](std::string_view name) { return file_.f32(material_parameter(*material, name, 12, 4)); };
        const PlantWindMaterial wind{scalar("tree_wave_anim_speed"), scalar("tree_wave_anim_distance"),
                                     scalar("tree_wave_anim_rotate_x"), scalar("tree_wave_anim_rotate_z")};
        if (wind.distance == 0.f || (wind.rotate_x == 0.f && wind.rotate_z == 0.f)) return {};
        return PlantWindMesh{wind, attributes<4>(stream)};
    }

    std::vector<Mesh> oak_shadow_companions(uint64_t model, uint64_t anchor) const {
        constexpr std::string_view trunks[]{
            "mPltTreeOakTrunk", "mTreeOakSakuraTrunk", "mTreeOakTrunkSakura", "mPltTreeOakWinterTrunk",
        };
        const auto trunk = material_record(model, anchor);
        if (!trunk || !skeleton(model, 1) || !root_surface(anchor) ||
            std::ranges::find(trunks, file_.name(file_.u64(*trunk + 8))) == std::end(trunks)) return {};

        const auto surfaces = single_mesh_surfaces(model);
        if (surfaces.size() != file_.u16(model + 106)) return {};
        constexpr std::pair<std::string_view, std::string_view> raster[]{
            {"gsys_render_state_mode", "opaque"}, {"gsys_render_state_display_face", "both"},
            {"gsys_render_state_blend_mode", "none"}, {"gsys_depth_test_enable", "true"},
            {"gsys_depth_test_func", "lequal"}, {"gsys_depth_test_write", "true"},
            {"gsys_alpha_test_enable", "false"}, {"gsys_dynamic_depth_shadow", "0"},
            {"gsys_static_depth_shadow", "0"}, {"gsys_dynamic_depth_shadow_only", "1"},
            {"gsys_static_depth_shadow_only", "0"},
        };
        std::vector<Mesh> result;
        bool rigid_proxy = false;
        bool shake_proxy = false;
        for (const auto& surface : surfaces) {
            if (!shadow_only_material(surface.material)) continue;
            const bool shake = surface.material_name == "mShadowShake";
            const auto assignment = file_.u64(surface.material + 32);
            if ((!shake && (surface.material_name != "mShadow" || rigid_proxy)) ||
                !root_surface(surface.shape) || !drum_without_wave(model, surface.shape) ||
                shader_option(assignment, "enable_tree_wave") != (shake ? "1" : "0") ||
                shader_option(assignment, "enable_soft_mesh") != "0" ||
                file_.u8(surface.material + 156) || !surface_textures(surface).empty() ||
                !std::ranges::all_of(raster, [&](const auto& entry) {
                    return render_string(surface.material, entry.first) == entry.second;
                })) return {};
            if (shake && vertex_stream(file_.u64(surface.shape + 16), "_c0").format != VertexFormat::half4)
                return {};

            // Use the authored bind shape until evaluated tree wind is available.
            auto mesh = geometry(model, surface.shape, false);
            mesh.rigid_wave = true;
            mesh.casts_directional_shadow = true;
            mesh.directional_shadow_only = true;
            mesh.directional_shadow_fallback = false;
            result.push_back(std::move(mesh));
            rigid_proxy |= !shake;
            shake_proxy |= shake;
        }
        if (!rigid_proxy || !shake_proxy) return {};
        return result;
    }

    Scene fence_snow(uint64_t model) const {
        constexpr std::array<std::string_view, 1> materials{"mWinterSnow"};
        const auto surfaces = material_surfaces(model, materials);
        const auto root = skeleton(model, 1);
        if (!root || surfaces.size() != 1)
            throw std::invalid_argument("expected one authored fence snow surface on a rigid root");
        const auto& surface = surfaces.front();
        const auto bone = file_.u64(*root + 16);
        constexpr std::array transform{1.f, 1.f, 1.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f};
        for (size_t i = 0; i < transform.size(); ++i)
            if (file_.f32(bone + 56 + i * 4) != transform[i])
                throw std::invalid_argument("unexpected fence snow root transform");
        if (file_.u16(bone + 48) != 0xffffu || file_.u16(surface.shape + 84) || file_.u8(surface.shape + 90))
            throw std::invalid_argument("unexpected authored fence snow attachment");
        auto mesh = geometry(model, surface.shape, true);
        mesh.rigid_wave = drum_without_wave(model, surface.shape);
        return textured_surface(std::move(mesh), winter_snow_color(surface, "200"));
    }

    std::vector<ModelSection> house_wall_fixtures(uint64_t model) const {
        std::vector<ModelSection> result;
        const auto shapes = file_.u64(model + 40);
        for (const auto& surface : single_mesh_surfaces(model)) {
            const auto name = surface.material_name;
            if (name != "mSignboard" && name != "mLamp") continue;
            const auto assignment = file_.u64(surface.material + 32);
            if (!assignment || file_.name(file_.u64(assignment)) != "Park_UBER" ||
                file_.name(file_.u64(assignment + 8)) != "park_uber" ||
                render_string(surface.material, "gsys_render_state_mode") != "opaque" ||
                render_string(surface.material, "gsys_alpha_test_enable") != "false" ||
                shader_option(assignment, "material_diffuse_color") != "0" ||
                shader_option(assignment, "albed_texcoord") != "0" ||
                shader_option(assignment, "tex_coord0_uv") != "0" ||
                shader_option(assignment, "tex_coord0_mtx") != "0" ||
                shader_option(assignment, "tex_coord0_calc") != "0") continue;
            auto part = section(model, surface.shape, true);
            if (!part || part->alpha_blend || part->alpha_cutoff ||
                part->color != (name == "mLamp" ? "mLamp_Alb" : "mSignboard_Alb") ||
                sampler_texture(surface.material, assignment, "_a0") != part->color) continue;
            part->ordinal = static_cast<uint32_t>((surface.shape - shapes) / 96);
            result.push_back(*part);
        }
        return result;
    }

    std::optional<ModelSection> house_curtain(uint64_t model) const {
        const auto surfaces = single_mesh_surfaces(model);
        const auto curtain = std::ranges::find(surfaces, "mCurtain", &SurfaceSection::material_name);
        if (curtain == surfaces.end() ||
            std::ranges::count(surfaces, "mCurtain", &SurfaceSection::material_name) != 1) return std::nullopt;
        const auto assignment = file_.u64(curtain->material + 32);
        if (!assignment || file_.name(file_.u64(assignment)) != "Park_UBER" ||
            file_.name(file_.u64(assignment + 8)) != "park_uber" ||
            render_string(curtain->material, "gsys_render_state_mode") != "opaque" ||
            render_string(curtain->material, "gsys_alpha_test_enable") != "false" ||
            sampler_texture(curtain->material, assignment, "_a0") != "mCurtain_Alb") return std::nullopt;
        constexpr std::pair<std::string_view, std::string_view> options[]{
            {"material_diffuse_color", "0"}, {"albed_texcoord", "0"}, {"tex_coord0_uv", "0"},
            {"tex_coord0_mtx", "0"}, {"tex_coord0_calc", "0"}, {"enable_curtain_trans", "0"},
            {"enable_drum", "1"}, {"enable_wave_simulation", "0"}
        };
        if (!std::ranges::all_of(options, [&](const auto& option) {
                return shader_option(assignment, option.first) == option.second;
            })) return std::nullopt;
        const auto influences = file_.u8(curtain->shape + 90);
        if (file_.u16(curtain->shape + 84) || influences < 2 || influences > 3) return std::nullopt;
        return section(model, curtain->shape, true);
    }

    std::optional<Mesh> house_entrance(uint64_t model) const {
        const auto surfaces = single_mesh_surfaces(model);
        const auto panel = std::ranges::find(surfaces, "mSoftMesh", &SurfaceSection::material_name);
        if (panel == surfaces.end() ||
            std::ranges::count(surfaces, "mSoftMesh", &SurfaceSection::material_name) != 1)
            return std::nullopt;

        const auto material = panel->material;
        const auto assignment = file_.u64(material + 32);
        if (!assignment || file_.name(file_.u64(assignment)) != "Park_UBER" ||
            file_.name(file_.u64(assignment + 8)) != "park_uber" ||
            !surface_textures(*panel).empty() || alpha_faces(material) != BlendFaces::front)
            return std::nullopt;
        constexpr std::pair<std::string_view, std::string_view> options[]{
            {"material_diffuse_color", "100"}, {"material_emission_color", "3"}, {"material_alpha", "100"},
            {"enable_fog", "1"}, {"enable_drum", "1"}, {"enable_soft_mesh", "1"}, {"enable_game_fill_color", "1"},
            {"enable_tev0_color", "1"}, {"tev_tev0_calc_mode", "12"}, {"tev_tev0_color_a", "101"},
            {"tev_tev0_color_b", "102"}, {"tev_tev0_color_c", "300"}, {"tev_tev0_color_c_channel", "3"},
            {"enable_tev1_color", "1"}, {"tev_tev1_calc_mode", "12"}, {"tev_tev1_color_a", "103"},
            {"tev_tev1_color_b", "104"}, {"tev_tev1_color_c", "300"}, {"tev_tev1_color_c_channel", "3"},
            {"enable_tev2_color", "1"}, {"tev_tev2_calc_mode", "12"}, {"tev_tev2_color_a", "200"},
            {"tev_tev2_color_b", "201"}, {"tev_tev2_color_c", "406"}
        };
        if (!std::ranges::all_of(options, [&](const auto& option) {
                return shader_option(assignment, option.first) == option.second;
            })) return std::nullopt;

        auto mesh = geometry(model, panel->shape, false);
        if (!house_root_attached(model, panel->shape, mesh.positions.size())) return std::nullopt;
        const auto stream = vertex_stream(file_.u64(panel->shape + 16), "_c0");
        if (stream.format != VertexFormat::unorm8x4 || stream.count != mesh.positions.size())
            return std::nullopt;
        const auto color = [&](std::string_view name) {
            const auto offset = material_parameter(material, name, 15, 16);
            return std::array{file_.f32(offset), file_.f32(offset + 4), file_.f32(offset + 8), file_.f32(offset + 12)};
        };
        const auto scalar = [&](std::string_view name) {
            return file_.f32(material_parameter(material, name, 12, 4));
        };
        const HouseEntranceMaterial entrance{
            {color("const_color0"), color("const_color1"), color("const_color2"), color("const_color3"), color("const_color4")},
            color("material_game_fill_color"), scalar("material_game_fill_ratio"), scalar("material_emission_intensity"),
            scalar("material_force_alpha"), color("gsys_xlu_zprepass_alpha")[0]};
        const auto range = scalar("soft_mesh_far_range");
        const auto valid_color = [](const auto& values) {
            return std::ranges::all_of(values, [](float v) { return v >= 0.f && v <= 1.f; });
        };
        if (!std::ranges::all_of(entrance.colors, valid_color) || !valid_color(entrance.fill_color) ||
            !valid_color(std::array{entrance.fill_ratio, entrance.force_alpha, entrance.prepass_alpha}) ||
            !std::isfinite(range) || range <= 0.f || !std::isfinite(entrance.emission) || entrance.emission < 0.f)
            return std::nullopt;
        mesh.texcoords.reserve(stream.count);
        for (uint64_t index = 0; index < stream.count; ++index)
            mesh.texcoords.push_back({file_.u8(stream.offset + index * stream.stride) / 255.f, 0.f});
        mesh.alpha_blend = true;
        mesh.rigid_wave = drum_without_wave(model, panel->shape);
        mesh.soft_depth = SoftDepthMaterial{range, 0.f, false, entrance};
        return mesh;
    }

    std::optional<Mesh> house_window(uint64_t model, uint32_t bones) const {
        constexpr std::string_view name = "mWindowGlass", mix = "mWindowGlass_Mix";
        const auto surfaces = single_mesh_surfaces(model);
        const auto pane = std::ranges::find(surfaces, name, &SurfaceSection::material_name);
        if (pane == surfaces.end() || std::ranges::count(surfaces, name, &SurfaceSection::material_name) != 1)
            return std::nullopt;
        const auto material = pane->material;
        const auto assignment = file_.u64(material + 32);
        const auto sampler = file_.u64(material + 64);
        if (!assignment || file_.name(file_.u64(assignment)) != "Park_UBER" ||
            file_.name(file_.u64(assignment + 8)) != "park_uber" ||
            !std::ranges::equal(surface_textures(*pane), std::array{mix}) ||
            sampler_texture(material, assignment, "_e0") != mix || !sampler ||
            file_.u8(sampler) != static_cast<uint8_t>(SamplerAddress::repeat) ||
            file_.u8(sampler + 1) != static_cast<uint8_t>(SamplerAddress::clamp) ||
            file_.u8(sampler + 2) != static_cast<uint8_t>(SamplerAddress::clamp) ||
            file_.u8(sampler + 5) != 4 || file_.u16(sampler + 6) != 0x6a ||
            file_.f32(sampler + 8) != 0.f || file_.f32(sampler + 12) < 13.f ||
            file_.f32(sampler + 16) != 0.f)
            return std::nullopt;
        constexpr std::pair<std::string_view, std::string_view> state[]{
            {"gsys_render_state_mode", "opaque"}, {"gsys_render_state_display_face", "front"},
            {"gsys_render_state_blend_mode", "none"}, {"gsys_depth_test_func", "lequal"},
            {"gsys_depth_test_enable", "true"}, {"gsys_depth_test_write", "true"}, {"gsys_alpha_test_enable", "false"},
        };
        constexpr std::pair<std::string_view, std::string_view> options[]{
            {"enable_drum", "1"}, {"enable_emission_fog_ignore", "1"}, {"material_emission_color", "3"},
            {"emission_texcoord", "2"}, {"tex_coord2_uv", "0"}, {"tex_coord2_mtx", "2"},
            {"enable_tex_coord2_parallax", "1"}, {"tev_tev3_calc_mode", "12"}, {"tev_tev4_calc_mode", "12"},
            {"tev_tev3_color_a", "100"}, {"tev_tev3_color_b", "101"}, {"tev_tev3_color_c_channel", "4"},
            {"tev_tev4_color_a", "102"}, {"tev_tev4_color_b", "103"}, {"tev_tev4_color_c_channel", "4"},
            {"tev_tev5_color_c", "406"}, {"tev_tev7_color_c", "406"},
        };
        if (!std::ranges::all_of(state, [&](const auto& field) { return render_string(material, field.first) == field.second; }) ||
            !std::ranges::all_of(options, [&](const auto& opt) { return shader_option(assignment, opt.first) == opt.second; }) ||
            file_.u8(pane->shape + 90) != 1) return std::nullopt;

        auto mesh = geometry(model, pane->shape, true);
        const auto binds = matrix_bindings(file_.u64(model + 24), bones);
        const auto weights = vertex_influences(file_.u64(pane->shape + 16), 1, binds.size());
        if (weights.size() != mesh.positions.size() || !std::ranges::all_of(weights, [&](const auto& weight) {
                return binds[weight.joints[0]].bone == 1 && binds[weight.joints[0]].inverse == identity_bind;
            })) return std::nullopt;

        const auto srt = material_parameter(material, "tex_srt2", 30, sizeof(TextureSrt));
        const auto transform = axis_aligned_texture_transform(TextureSrt{file_.u32(srt), file_.f32(srt + 4),
            file_.f32(srt + 8), file_.f32(srt + 12), file_.f32(srt + 16), file_.f32(srt + 20)});
        if (!transform) return std::nullopt;
        const auto scalar = [&](std::string_view key) { return file_.f32(material_parameter(material, key, 12, 4)); };
        const auto color = [&](std::string_view key) {
            const auto at = material_parameter(material, key, 15, 16);
            return std::array{file_.f32(at), file_.f32(at + 4), file_.f32(at + 8), file_.f32(at + 12)};
        };
        mesh.house_window = HouseWindowMaterial{{color("const_color0"), color("const_color1"),
            color("const_color2"), color("const_color3")}, *transform,
            {scalar("material_emission_intensity"), scalar("tex_coord2_parallax_shift_value"),
             scalar("material_fresnel_offset"), 0.f}};
        mesh.rigid_wave = drum_without_wave(model, pane->shape);
        mesh.house_window_shape = static_cast<uint32_t>((pane->shape - file_.u64(model + 40)) / 96);
        return mesh;
    }

    Mesh environment_backdrop(std::string_view name) const {
        const auto model = model_record(name);
        const auto surfaces = single_mesh_surfaces(model);
        if (!skeleton(model, 1) || surfaces.size() != 1 || surfaces[0].material_name != "mEnv" ||
            file_.name(file_.u64(surfaces[0].shape + 8)) != "Env__mEnv")
            throw std::invalid_argument("unsupported room environment geometry");
        const auto [shape, material, label] = surfaces[0];
        const auto assignment = file_.u64(material + 32);
        if (!assignment || file_.name(file_.u64(assignment)) != "Park_UBER" ||
            render_string(material, "gsys_render_state_mode") != "opaque" ||
            render_string(material, "gsys_render_state_display_face") != "front" ||
            render_string(material, "gsys_depth_test_write") != "true" ||
            render_string(material, "gsys_alpha_test_enable") != "false")
            throw std::invalid_argument("unsupported room environment render state");
        constexpr std::pair<std::string_view, std::string_view> options[]{
            {"material_diffuse_color", "500"}, {"material_emission_color", "3"}, {"material_light_cancel", "1"},
            {"enable_tev0_color", "1"}, {"tev_tev0_calc_mode", "12"}, {"tev_tev0_color_a", "4"},
            {"tev_tev0_color_b", "5"}, {"tev_tev0_color_c", "150"},
            {"enable_tev1_color", "1"}, {"tev_tev1_calc_mode", "12"}, {"tev_tev1_color_a", "6"},
            {"tev_tev1_color_b", "7"}, {"tev_tev1_color_c", "151"},
            {"enable_tev2_color", "1"}, {"tev_tev2_calc_mode", "12"}, {"tev_tev2_color_a", "200"},
            {"tev_tev2_color_b", "201"}, {"tev_tev2_color_c", "152"},
        };
        if (!std::ranges::all_of(options, [&](const auto& entry) {
                return shader_option(assignment, entry.first) == entry.second;
            })) throw std::invalid_argument("unsupported room environment texture blend");

        const bool studio = name == room_environment::studio;
        auto mesh = geometry(model, shape, !studio);
        if (studio) {
            // The studio's projected picture has no vertex UV stream. Recover
            // planar coordinates from its four authored window-backdrop vertices.
            if (shader_option(assignment, "tex_coord0_calc") != "1" || mesh.positions.size() != 4)
                throw std::invalid_argument("unsupported projected room environment geometry");
            const auto x = [](const auto& point) { return point[0]; };
            const auto y = [](const auto& point) { return point[1]; };
            const auto [left, right] = std::ranges::minmax(mesh.positions, {}, x);
            const auto [bottom, top] = std::ranges::minmax(mesh.positions, {}, y);
            if (!(right[0] > left[0] && top[1] > bottom[1]) || !std::ranges::all_of(mesh.positions, [&](const auto& p) {
                    return p[2] == left[2];
                })) throw std::invalid_argument("nonplanar room environment backdrop");
            for (const auto& p : mesh.positions)
                mesh.texcoords.push_back({(p[0] - left[0]) / (right[0] - left[0]), (top[1] - p[1]) / (top[1] - bottom[1])});
        } else {
            // Retain the authored UVs while folding the repeated V tile into the atlas.
            const auto top = std::ranges::min(mesh.texcoords, {}, [](const auto& uv) { return uv[1]; });
            for (auto& uv : mesh.texcoords) uv[1] -= std::floor(top[1]);
        }
        mesh.room_environment = true;
        return mesh;
    }

    Mesh home_probe_environment() const {
        auto mesh = environment_backdrop(room_environment::archive);
        const auto model = model_record(room_environment::archive);
        const auto shape = file_.u64(model + 40);
        const auto material = material_record(model, shape);
        if (!material) throw std::invalid_argument("Missing original Home backdrop material");
        const auto assignment = file_.u64(*material + 32);
        if (park_shader_fingerprint(assignment) != 0x523d22381a09d967ull ||
            render_string(*material, "gsys_depth_test_enable") != "true" ||
            render_string(*material, "gsys_depth_test_func") != "lequal" ||
            render_string(*material, "gsys_render_state_blend_mode") != "none" ||
            render_string(*material, "gsys_cube_map_only") != "0" ||
            mesh.positions.size() != 4 || mesh.indices.size() != 6)
            throw std::invalid_argument("Unsupported original Home backdrop profile");
        for (uint8_t slot = 0; slot < 4; ++slot) {
            const auto role = "_ex" + std::to_string(slot);
            const auto address = slot == 0 ? SamplerAddress::repeat : SamplerAddress::clamp;
            if (!linear_anisotropic_sampler(*material, assignment, role, room_environment::texture_name(slot), address, true))
                throw std::invalid_argument("Unsupported original Home backdrop sampler");
        }
        const auto normal = vertex_stream(file_.u64(shape + 16), "_n0");
        if (normal.count != mesh.positions.size() || normal.format != VertexFormat::snorm10x3)
            throw std::invalid_argument("Unsupported original Home backdrop normals");
        mesh.surface_normals = attributes<3>(normal);
        mesh.front_faces_only = true;
        return mesh;
    }

    Mesh house_door_attachment(uint64_t model, const SurfaceSection& surface, uint32_t bones,
                               uint32_t attachment) const {
        const auto source = file_.u64(model + 24);
        file_.bytes(source, 64);
        if (!file_.is(source, "FSKL") || file_.u16(source + 56) != bones || file_.u16(source + 58) ||
            file_.u16(source + 60) != bones - 1 || file_.u8(surface.shape + 90) != 1)
            throw std::invalid_argument("expected a rigid door skeleton");
        constexpr std::array<std::string_view, 3> names{"Root", "Door", "Knob"};
        constexpr std::array<uint16_t, 3> parents{0xffff, 0, 1};
        const auto start = file_.u64(source + 16);
        file_.bytes(start, uint64_t{bones} * 96);
        const auto bindings = matrix_bindings(source, bones);
        for (uint32_t i = 0; i < bones; ++i) {
            const auto bone = start + uint64_t{i} * 96;
            if (file_.name(file_.u64(bone)) != names[i] || file_.u16(bone + 42) != parents[i] ||
                (i > 0 && bindings[i - 1].bone != i))
                throw std::invalid_argument("unexpected door bone remap");
        }
        const auto shape = geometry(model, surface.shape, true);
        const auto influences = vertex_influences(file_.u64(surface.shape + 16), 1, bindings.size());
        if (influences.size() != shape.positions.size() || shape.texcoords.size() != shape.positions.size())
            throw std::invalid_argument("door vertex streams have different lengths");
        // Live instances already carry each attachment's world transform.
        Mesh selected;
        selected.casts_directional_shadow = shape.casts_directional_shadow;
        selected.directional_shadow_fallback = shape.directional_shadow_fallback;
        std::vector<uint32_t> remap(shape.positions.size(), UINT32_MAX);
        std::array<bool, 3> seen{};
        for (size_t i = 0; i < shape.indices.size(); i += 3) {
            const auto triangle = std::span(shape.indices).subspan(i, 3);
            const auto bone = bindings[influences[triangle.front()].joints[0]].bone;
            if (!std::ranges::all_of(triangle, [&](auto vertex) {
                    return bindings[influences[vertex].joints[0]].bone == bone;
                }))
                throw std::invalid_argument("door triangle spans multiple rigid attachments");
            seen[bone] = true;
            if (bone != attachment) continue;
            for (const auto vertex : triangle) {
                if (remap[vertex] == UINT32_MAX) {
                    remap[vertex] = static_cast<uint32_t>(selected.positions.size());
                    selected.positions.push_back(shape.positions[vertex]);
                    selected.texcoords.push_back(shape.texcoords[vertex]);
                }
                selected.indices.push_back(remap[vertex]);
            }
        }
        if (!std::ranges::all_of(std::span(seen).subspan(1, bones - 1), [](bool present) { return present; }))
            throw std::invalid_argument("empty rigid door attachment");
        return selected;
    }

    bool tool_assembly(std::string_view resource, std::string_view model, bool masked) const {
        constexpr uint32_t record_size = 120;
        const auto count = file_.u16(0xdc);
        const auto start = file_.u64(0x28);
        if (!count || count > 2) return false;
        file_.bytes(start, uint64_t{count} * record_size);
        const auto name = [&](uint32_t index) {
            const auto record = start + index * record_size;
            if (!file_.is(record, "FMDL")) throw std::invalid_argument("invalid held-tool model table");
            return file_.name(file_.u64(record + 8));
        };
        const auto first = name(0);
        if (count == 1) return first == model && (first == resource || first == "Main");
        const auto second = name(1);
        return (model == "Main" || (masked && model == "Sub")) &&
               ((first == "Main" && second == "Sub") || (first == "Sub" && second == "Main"));
    }

    std::optional<uint64_t> skeleton(uint64_t model, uint32_t bones, bool require_identity_root = true) const {
        const auto skeleton = file_.u64(model + 24);
        file_.bytes(skeleton, 64);
        if (!bones || bones > 256 || !file_.is(skeleton, "FSKL") || file_.u16(skeleton + 56) != bones)
            return std::nullopt;
        const auto bone = file_.u64(skeleton + 16);
        file_.bytes(bone, 96);
        constexpr std::array<float, 10> identity{1, 1, 1, 0, 0, 0, 1, 0, 0, 0};
        if (file_.u16(bone + 48) != 0xffff || (require_identity_root && !std::ranges::all_of(
            std::views::iota(size_t{0}, identity.size()), [&](size_t i) {
                return file_.f32(bone + 56 + 4 * i) == identity[i];
            })))
            return std::nullopt;
        return skeleton;
    }

    bool vr_moon_screen_billboard() const {
        const auto root = skeleton(model_record(vr_moon_model), 1);
        return root && (file_.u32(file_.u64(*root + 16) + 52) & 0x00070000u) == 0x00020000u;
    }

    int32_t named_bone(uint64_t skeleton, std::string_view name) const {
        constexpr uint64_t stride = 96;
        const auto first = file_.u64(skeleton + 16);
        const auto count = file_.u16(skeleton + 56);
        file_.bytes(first, stride * count);
        for (uint16_t index = 0; index < count; ++index) {
            if (file_.name(file_.u64(first + index * stride)) == name) return index;
        }
        return -1;
    }

    std::optional<GameSkinnedPoint> fishing_rod_tip(uint64_t skeleton, const DecodedGameModel& model) const {
        const auto end = named_bone(skeleton, "Z_Pole");
        if (end < 0) return std::nullopt;
        const auto bone = file_.u64(skeleton + 16) + 96 * uint64_t(end);
        const auto parent = file_.u16(bone + 42);
        const auto smooth = std::span(model.bindings).first(std::min<size_t>(model.bindings.size(), file_.u16(skeleton + 58)));
        const auto bind = std::ranges::find(smooth, parent, &GameSkinBinding::bone);
        if (bind == smooth.end()) return std::nullopt;
        const std::array target{file_.f32(bone + 84), file_.f32(bone + 88), file_.f32(bone + 92)};
        // Z_Pole provides the authored end direction. The visible rod can end short of its origin.
        std::optional<GameSkinnedPoint> tip;
        float best = std::numeric_limits<float>::infinity();
        for (const auto& mesh : model.scene.meshes) {
            if (mesh.skin.empty()) continue;
            for (const auto vertex : mesh.indices) {
                const auto& position = mesh.positions[vertex];
                float distance = 0.f;
                for (size_t axis = 0; axis < 3; ++axis) {
                    const auto row = bind->inverse.data() + 4 * axis;
                    const float delta = row[0] * position[0] + row[1] * position[1] +
                                        row[2] * position[2] + row[3] - target[axis];
                    distance += delta * delta;
                }
                if (distance < best) {
                    best = distance;
                    tip = GameSkinnedPoint{position, mesh.skin[vertex]};
                }
            }
        }
        return tip;
    }

    std::vector<std::optional<ModelSection>> sections(uint64_t model, bool animated, uint32_t mask,
                                                       std::string_view embedded_alpha = {},
                                                       SectionUse use = SectionUse::standard) const {
        const auto count = file_.u16(model + 106);
        if (count < 32 && (mask >> count)) throw std::invalid_argument("shape mask exceeds the model");
        const auto shapes = file_.u64(model + 40);
        file_.bytes(shapes, uint64_t{count} * 96);
        std::vector<std::optional<ModelSection>> sections;
        sections.reserve(count);
        for (uint64_t i = 0; i < count; ++i) {
            if (mask && (i >= 32 || !(mask & (1u << i)))) continue;
            auto part = section(model, shapes + i * 96, animated, use, {}, embedded_alpha);
            if (part) part->ordinal = static_cast<uint32_t>(i);
            sections.push_back(std::move(part));
        }
        return sections;
    }

    void decode_inland_river_material(InlandRiverSurface& surface) const {
        const auto model = model_record("WaterModel");
        const auto shape = shape_record(model, "pPlane1__material");
        const auto material = material_record(model, shape);
        if (!material) throw std::invalid_argument("missing authored inland river surface material");
        const auto assignment = file_.u64(*material + 32);
        if (!assignment || file_.name(file_.u64(assignment)) != "Park_UBER" ||
            file_.name(file_.u64(assignment + 8)) != "park_uber" ||
            sampler_texture(*material, assignment, "_ex1") != "mWater_Nrm" ||
            sampler_texture(*material, assignment, "_ex2") != "mWater_NrmOry" ||
            shader_option(assignment, "enable_water_indirect") != "1" ||
            shader_option(assignment, "enable_water_depth_fog") != "1" ||
            shader_option(assignment, "water_depth_fog_color") != "200" ||
            shader_option(assignment, "enable_water_color_buff_add") != "1" ||
            shader_option(assignment, "water_color_buff_add") != "104")
            throw std::invalid_argument("unsupported authored inland river transmission");
        const auto rgb = [&](std::string_view name) {
            const auto offset = material_parameter(*material, name, 15, 16);
            return std::array{file_.f32(offset), file_.f32(offset + 4), file_.f32(offset + 8)};
        };
        const auto scalar = [&](std::string_view name) { return file_.f32(material_parameter(*material, name, 12, 4)); };
        surface.transmission = rgb("const_color4");
        surface.day_fog = rgb("const_color2");
        surface.night_fog = rgb("const_color3");
        surface.fog_start = scalar("water_fog_start_depth");
        surface.fog_end = scalar("water_fog_limit_depth");
        surface.fog_alpha = scalar("water_fog_limit_alpha");
        surface.stock_water = stock_water_material(*material);
        const auto unit = [](float value) { return value >= 0.f && value <= 1.f; };
        if (!std::ranges::all_of(surface.transmission, unit) || !std::ranges::all_of(surface.day_fog, unit) ||
            !std::ranges::all_of(surface.night_fog, unit) || !unit(surface.fog_alpha) ||
            !std::isfinite(surface.fog_end) || !(surface.fog_start >= 0.f && surface.fog_start < surface.fog_end))
            throw std::invalid_argument("invalid authored inland river transmission");
    }

    std::optional<AquariumWater> aquarium_water(uint64_t model, uint64_t shape) const {
        const auto material = material_record(model, shape);
        if (!material || file_.name(file_.u64(*material + 8)) != "mWater") return {};
        const auto assignment = file_.u64(*material + 32);
        if (!assignment || file_.name(file_.u64(assignment)) != "Park_UBER" ||
            file_.name(file_.u64(assignment + 8)) != "park_uber" ||
            render_string(*material, "gsys_render_state_mode") != "custom" ||
            render_string(*material, "gsys_render_state_display_face") != "front" ||
            sampler_texture(*material, assignment, "_n0") != "Water_Nrm" ||
            sampler_texture(*material, assignment, "_ex2") != "Water_Nrm2" ||
            shader_option(assignment, "enable_water_depth_fog") != "1" ||
            shader_option(assignment, "water_depth_fog_color") != "201") return {};
        const auto fog_color = material_parameter(*material, "const_color1", 15, 16);
        const auto scalar = [&](std::string_view name) { return file_.f32(material_parameter(*material, name, 12, 4)); };
        const AquariumWater result{{file_.f32(fog_color), file_.f32(fog_color + 4), file_.f32(fog_color + 8)},
                                   scalar("water_fog_start_depth"), scalar("water_fog_limit_depth"),
                                   scalar("water_fog_limit_alpha")};
        const auto unit = [](float value) { return value >= 0.f && value <= 1.f; };
        if (!std::ranges::all_of(result.fog_color, unit) || !unit(result.fog_alpha) ||
            !std::isfinite(result.fog_end) || !(result.fog_start >= 0.f && result.fog_start < result.fog_end)) return {};
        return result;
    }

    std::optional<FurnishingWaterSource> furnishing_water(uint64_t model, uint64_t shape) const {
        const auto material = material_record(model, shape);
        if (!material || file_.name(file_.u64(*material + 8)) != "mWater") return {};
        const auto assignment = file_.u64(*material + 32);
        if (!assignment || file_.name(file_.u64(assignment)) != "Park_UBER" ||
            file_.name(file_.u64(assignment + 8)) != "park_uber" ||
            render_string(*material, "gsys_render_state_mode") != "custom" ||
            render_string(*material, "gsys_render_state_display_face") != "front" ||
            render_string(*material, "gsys_depth_test_write") != "true" ||
            shader_option(assignment, "water_depth_fog_color") != "201" ||
            shader_option(assignment, "enable_water_depth_fog") != "1" ||
            shader_option(assignment, "enable_water_indirect") != "1" ||
            shader_option(assignment, "tex_coord0_calc") != "9" ||
            shader_option(assignment, "tex_coord1_calc") != "10") return {};
        const auto normal = sampler_texture(*material, assignment, "_ex1");
        const auto second = sampler_texture(*material, assignment, "_ex2");
        if (normal != "mWater_Nrm" || second != "mWater_NrmOry") return {};
        const bool ramp_enabled = shader_option(assignment, "enable_tev4_texture") == "1";
        const auto ramp = ramp_enabled ? sampler_texture(*material, assignment, "_a0") : std::string_view{};
        if (ramp_enabled && ramp != "mWater_Alb") return {};
        for (const auto name : {"tex_srt0", "tex_srt1"}) {
            const auto uv = material_parameter(*material, name, 30, 24);
            constexpr std::array identity{0.f, 1.f, 1.f, 0.f, 0.f, 0.f};
            for (size_t i = 0; i < identity.size(); ++i)
                if (file_.f32(uv + 4 * i) != identity[i]) return {};
        }
        const auto rgb = [&](std::string_view name) {
            const auto offset = material_parameter(*material, name, 15, 16);
            return std::array{file_.f32(offset), file_.f32(offset + 4), file_.f32(offset + 8)};
        };
        const auto scalar = [&](std::string_view name) { return file_.f32(material_parameter(*material, name, 12, 4)); };
        FurnishingWaterMaterial params{.transmission = rgb("const_color0"), .fog_color = rgb("const_color1"),
            .fog_start = scalar("water_fog_start_depth"), .fog_end = scalar("water_fog_limit_depth"),
            .fog_alpha = scalar("water_fog_limit_alpha"), .fog_ramp_position = scalar("const_float0")};
        const auto unit = [](float value) { return value >= 0.f && value <= 1.f; };
        if (!std::ranges::all_of(params.transmission, unit) || !std::ranges::all_of(params.fog_color, unit) ||
            !std::isfinite(params.fog_start) || !std::isfinite(params.fog_end) || params.fog_start >= params.fog_end ||
            !unit(params.fog_alpha) || !unit(params.fog_ramp_position)) return {};
        return FurnishingWaterSource{normal, second, ramp, params};
    }

    std::optional<Mesh> museum_water(uint64_t model, uint32_t ordinal) const {
        if (ordinal >= file_.u16(model + 106)) return {};
        const auto shape = file_.u64(model + 40) + uint64_t{ordinal} * 96;
        if (!file_.is(shape, "FSHP") || file_.u8(shape + 90) || file_.u16(shape + 84)) return {};
        const auto material = material_record(model, shape);
        if (!material) return {};
        constexpr std::pair<std::string_view, std::string_view> state[]{
            {"gsys_pass", "xlu_water"}, {"gsys_render_state_mode", "custom"},
            {"gsys_render_state_display_face", "front"}, {"gsys_render_state_blend_mode", "none"},
            {"gsys_depth_test_enable", "true"}, {"gsys_depth_test_func", "lequal"},
            {"gsys_depth_test_write", "false"}, {"gsys_alpha_test_enable", "false"},
        };
        if (!std::ranges::all_of(state, [&](const auto& entry) {
                return render_string(*material, entry.first) == entry.second;
            })) return {};
        const auto assignment = file_.u64(*material + 32);
        // The four authored sections use Park_UBER_All rigid v03400 (7c28eea2bc2c12fa).
        if (!assignment || file_.name(file_.u64(assignment)) != "Park_UBER" ||
            file_.name(file_.u64(assignment + 8)) != "park_uber" ||
            park_shader_fingerprint(assignment) != 0xd5c61ad968d166f9ull ||
            sampler_texture(*material, assignment, "_n0", SamplerAddress::repeat) != "mWater_Nrm" ||
            sampler_texture(*material, assignment, "_ex0", SamplerAddress::repeat) != "mWater_NrmOry") return {};

        const auto texture_transform = [&](std::string_view name) -> std::optional<std::array<float, 6>> {
            const auto offset = material_parameter(*material, name, 30, sizeof(TextureSrt));
            const auto uv = axis_aligned_texture_transform(TextureSrt{file_.u32(offset), file_.f32(offset + 4),
                file_.f32(offset + 8), file_.f32(offset + 12), file_.f32(offset + 16), file_.f32(offset + 20)});
            if (!uv) return {};
            return std::array{(*uv)[0], 0.f, (*uv)[2], 0.f, (*uv)[1], (*uv)[3]};
        };
        const auto uv0 = texture_transform("tex_srt0"), uv1 = texture_transform("tex_srt1");
        if (!uv0 || !uv1) return {};
        const auto rgba = [&](std::string_view name) {
            const auto offset = material_parameter(*material, name, 15, 16);
            return std::array{file_.f32(offset), file_.f32(offset + 4), file_.f32(offset + 8), file_.f32(offset + 12)};
        };
        const auto scalar = [&](std::string_view name) { return file_.f32(material_parameter(*material, name, 12, 4)); };
        // Park material vector 18 supplies the Fresnel exponent, scale and reflection mip.
        const auto coverage = scalar("material_force_alpha") * rgba("gsys_xlu_zprepass_alpha")[0];
        const MuseumWaterMaterial water{.second_normal = 1, .color0 = rgba("const_color0"), .color1 = rgba("const_color1"),
            .uv0 = *uv0, .uv1 = *uv1, .refraction = scalar("material_indirect_scale"),
            .normal_base_gain = scalar("gsys_normalmap2_base_intensity"),
            .normal_second_gain = scalar("gsys_normalmap2_intensity"), .fog_start = scalar("water_fog_start_depth"),
            .fog_end = scalar("water_fog_limit_depth"), .fog_alpha = scalar("water_fog_limit_alpha"),
            .roughness = scalar("material_roughness"), .fresnel_power = scalar("const_float0"),
            .fresnel_scale = scalar("const_float1"), .specular_lod = 3.f * scalar("const_float2"),
            .coverage_multiplier = coverage};
        const auto unit = [](float value) { return value >= 0.f && value <= 1.f; };
        const auto gain = [](float value) { return std::isfinite(value) && value >= 0.f; };
        if (!std::ranges::all_of(water.color0, unit) || !std::ranges::all_of(water.color1, unit) ||
            !unit(water.refraction) || !gain(water.normal_base_gain) || !gain(water.normal_second_gain) ||
            !unit(water.roughness) || !unit(water.fog_alpha) || !gain(water.fresnel_power) ||
            !unit(water.fresnel_scale) || !gain(water.specular_lod) || !unit(water.coverage_multiplier) ||
            !std::isfinite(water.fog_start) || !std::isfinite(water.fog_end) || water.fog_end <= water.fog_start) return {};

        auto mesh = geometry(model, shape, true);
        attach_surface_basis(mesh, shape);
        mesh.texture = 0;
        mesh.front_faces_only = true;
        mesh.museum_water = water;
        mesh.casts_directional_shadow = false;
        return mesh;
    }

    std::optional<EnclosureGlass> enclosure_glass(uint64_t model, const ModelSection& section,
                                                   std::string_view pane) const {
        if (section.material != pane || !section.alpha_blend || section.opacity.empty()) return {};
        const auto material = material_record(model, section.shape);
        if (!material) return {};
        const auto assignment = file_.u64(*material + 32);
        if (!assignment || file_.name(file_.u64(assignment)) != "Park_UBER" ||
            file_.name(file_.u64(assignment + 8)) != "park_uber" ||
            shader_option(assignment, "material_diffuse_color") != "201" ||
            shader_option(assignment, "material_alpha") != "200" ||
            shader_option(assignment, "tev_tev0_calc_mode") != "11" ||
            sampler_texture(*material, assignment, "_op0") != section.opacity)
            return {};
        const auto color0 = material_parameter(*material, "const_color0", 15, 16);
        const auto color1 = material_parameter(*material, "const_color1", 15, 16);
        const EnclosureGlass result{{file_.f32(color1), file_.f32(color1 + 4), file_.f32(color1 + 8)}, file_.f32(color0 + 12)};
        const auto unit = [](float value) { return value >= 0.f && value <= 1.f; };
        if (!std::ranges::all_of(result.diffuse, unit) || !unit(result.fresnel_alpha_bias) ||
            file_.f32(color1 + 12) != 1.f || file_.f32(material_parameter(*material, "material_force_alpha", 12, 4)) != 1.f)
            return {};
        return result;
    }

    std::optional<ViewGlassSource> view_glass(uint64_t model, const ModelSection& section) const {
        if (!section.alpha_blend || section.color.empty() || section.opacity.empty()) return {};
        const auto material = material_record(model, section.shape);
        if (!material) return {};
        const auto assignment = file_.u64(*material + 32);
        // This Park UBER mode adds view-dependent opacity to the UV0 mask.
        // section.alpha_blend has already checked the authored front-face blend and depth state.
        if (!assignment || file_.name(file_.u64(assignment)) != "Park_UBER" ||
            file_.name(file_.u64(assignment + 8)) != "park_uber" ||
            park_shader_fingerprint(assignment) != 0x579df864850496a4ull ||
            !repeat_anisotropic_sampler(*material, assignment, "_a0", section.color) ||
            !repeat_anisotropic_sampler(*material, assignment, "_op0", section.opacity))
            return {};
        const auto normal = sampler_texture(*material, assignment, "_n0");
        if (normal.empty() || !repeat_anisotropic_sampler(*material, assignment, "_n0", normal)) return {};
        const auto scalar = [&](std::string_view name) {
            return file_.f32(material_parameter(*material, name, 12, 4));
        };
        const float exponent = scalar("const_float2"), gain = scalar("const_float3");
        const float force = scalar("material_force_alpha");
        const float prepass = file_.f32(material_parameter(*material, "gsys_xlu_zprepass_alpha", 15, 16));
        const auto unit = [](float value) { return value >= 0.f && value <= 1.f; };
        if (!std::isfinite(exponent) || exponent < 0.f || !std::isfinite(gain) || !unit(force) || !unit(prepass))
            return {};
        return ViewGlassSource{normal, {.exponent = exponent, .gain = gain, .alpha_scale = force * prepass}};
    }

    std::optional<FurnishingGradientSource> furnishing_gradient(uint64_t model, const ModelSection& section) const {
        const auto material = material_record(model, section.shape);
        if (!material) return {};
        return furnishing_gradient_material(*material, file_.u64(*material + 32));
    }

    std::optional<FurnishingGradientSource> furnishing_gradient_material(uint64_t material, uint64_t assignment) const {
        if (!assignment || file_.name(file_.u64(assignment)) != "Park_UBER" ||
            file_.name(file_.u64(assignment + 8)) != "park_uber" || shader_alias(assignment, "_ex0") != "_grd0" ||
            shader_alias(assignment, "_a0") != "_s0" || shader_alias(assignment, "_ind") != "_s0" ||
            park_shader_fingerprint(assignment) != 0x1faff00703675d0full)
            return {};
        constexpr std::pair<std::string_view, std::string_view> state[]{
            {"gsys_render_state_mode", "opaque"}, {"gsys_render_state_display_face", "front"},
            {"gsys_render_state_blend_mode", "none"}, {"gsys_depth_test_enable", "true"},
            {"gsys_depth_test_func", "lequal"}, {"gsys_depth_test_write", "true"}, {"gsys_alpha_test_enable", "false"},
        };
        if (!std::ranges::all_of(state, [&](const auto& entry) {
                return render_string(material, entry.first) == entry.second;
            })) return {};
        const auto grade = sampler_texture(material, assignment, "_ex0");
        const auto normal = sampler_texture(material, assignment, "_n0");
        const auto mix = sampler_texture(material, assignment, "_s0");
        if (grade.empty() || normal.empty() || mix.empty() ||
            !linear_anisotropic_sampler(material, assignment, "_ex0", grade, SamplerAddress::clamp, true) ||
            !linear_anisotropic_sampler(material, assignment, "_n0", normal, SamplerAddress::repeat, true) ||
            !linear_anisotropic_sampler(material, assignment, "_s0", mix, SamplerAddress::repeat, true))
            return {};
        constexpr std::array identity{0.f, 1.f, 1.f, 0.f, 0.f, 0.f};
        for (const auto name : {"tex_srt0", "tex_srt1"}) {
            const auto uv = material_parameter(material, name, 30, sizeof(TextureSrt));
            for (size_t i = 0; i < identity.size(); ++i)
                if (file_.f32(uv + 4 * i) != identity[i]) return {};
        }
        const auto scalar = [&](std::string_view name) {
            return file_.f32(material_parameter(material, name, 12, 4));
        };
        const auto indirect = material_parameter(material, "indirect_scale", 13, 8);
        const FurnishingGradientMaterial params{.indirect_scale = {file_.f32(indirect), file_.f32(indirect + 4)},
            .row = scalar("const_float0"), .mix_blue_scale = scalar("const_float2"),
            .emission_u_scale = scalar("const_float3"), .emission_exponent = scalar("const_float4"),
            .diffuse_probe_gain = scalar("const_float5"), .emission_intensity = scalar("material_emission_intensity")};
        const std::array controls{params.indirect_scale[0], params.indirect_scale[1], params.row, params.mix_blue_scale,
                                  params.emission_u_scale, params.emission_exponent, params.diffuse_probe_gain,
                                  params.emission_intensity};
        if (!std::ranges::all_of(controls, [](float value) { return std::isfinite(value); }) ||
            params.emission_exponent < 0.f || scalar("material_force_alpha") != 1.f)
            return {};
        return FurnishingGradientSource{grade, normal, mix, params};
    }

    std::string_view aquarium_back_mix(uint64_t model, const ModelSection& section) const {
        if (section.material != "mGlassBack" || section.alpha_blend || section.color != "mGlassBack_Alb") return {};
        const auto material = material_record(model, section.shape);
        if (!material) return {};
        const auto assignment = file_.u64(*material + 32);
        if (!assignment || file_.name(file_.u64(assignment)) != "Park_UBER" ||
            file_.name(file_.u64(assignment + 8)) != "park_uber" ||
            shader_option(assignment, "material_select_metalness") != "2" ||
            shader_option(assignment, "enable_ibl_specular") != "1") return {};
        const auto mix = sampler_texture(*material, assignment, "_s0");
        return mix == "mGlassBack_Mix" ? mix : std::string_view{};
    }

    std::optional<std::array<float, 4>> insect_cage_pigment(uint64_t model, const ModelSection& section) const {
        if (section.material != "mBody" || section.color != "mBody_Alb" || section.opacity != "mBody_OP") return {};
        const auto material = material_record(model, section.shape);
        if (!material || render_string(*material, "gsys_render_state_mode") != "opaque") return {};
        const auto assignment = file_.u64(*material + 32);
        const auto uses_first_texcoord = [&](std::string_view name) {
            const auto option = shader_option(assignment, name);
            return option.empty() || option == "0";
        };
        if (!assignment || file_.name(file_.u64(assignment)) != "Park_UBER" ||
            file_.name(file_.u64(assignment + 8)) != "park_uber" ||
            shader_option(assignment, "material_diffuse_color") != "200" ||
            shader_option(assignment, "tev_tev0_calc_mode") != "17" ||
            shader_option(assignment, "tev_tev1_calc_mode") != "7" ||
            !uses_first_texcoord("albed_texcoord") || !uses_first_texcoord("opacity_texcoord") ||
            sampler_texture(*material, assignment, "_a0") != section.color ||
            sampler_texture(*material, assignment, "_op0") != section.opacity) return {};
        // This TEV program selects clear or tinted albedo with the opacity map and emits opaque alpha.
        const auto offset = material_parameter(*material, "const_color0", 15, 16);
        const std::array pigment{file_.f32(offset), file_.f32(offset + 4), file_.f32(offset + 8), file_.f32(offset + 12)};
        return std::ranges::all_of(pigment, [](float value) { return value >= 0.f && value <= 1.f; }) ?
            std::optional{pigment} : std::nullopt;
    }

    std::optional<ModelSection> room_section(uint64_t model, uint32_t ordinal, bool animated) const {
        const auto count = file_.u16(model + 106);
        if (ordinal >= count) return std::nullopt;
        const auto shapes = file_.u64(model + 40);
        file_.bytes(shapes, uint64_t{count} * 96);
        return section(model, shapes + uint64_t{ordinal} * 96, animated);
    }

    std::optional<SamplerAddress> room_finish_address_v(uint64_t model, const ModelSection& section) const {
        if (section.alpha_blend || section.alpha_cutoff || !section.opacity.empty()) return std::nullopt;
        const auto material = material_record(model, section.shape);
        if (!material) return std::nullopt;
        const auto assignment = file_.u64(*material + 32);
        if (!assignment) return std::nullopt;
        if (linear_anisotropic_sampler(*material, assignment, "_a0", section.color, SamplerAddress::repeat, true,
                                       SamplerAddress::clamp)) return SamplerAddress::clamp;
        if (linear_anisotropic_sampler(*material, assignment, "_a0", section.color, SamplerAddress::repeat, true))
            return SamplerAddress::repeat;
        return std::nullopt;
    }

    std::vector<ModelSection> field_sections(uint64_t model, bool animated, bool facility,
                                             std::optional<uint32_t> ordinal, std::string_view albedo, uint32_t mask,
                                             bool include_snow = false) const {
        const auto count = file_.u16(model + 106);
        if (mask && (count > 32 || (count < 32 && (mask >> count))))
            throw std::invalid_argument("active field shape mask exceeds the authored sections");
        const auto shapes = file_.u64(model + 40);
        file_.bytes(shapes, uint64_t{count} * 96);
        std::vector<ModelSection> result;
        const auto use = facility ? SectionUse::facility : SectionUse::field;
        for (uint32_t i = 0; i < count; ++i) {
            if ((ordinal && i != *ordinal) || (mask && !(mask & (1u << i)))) continue;
            if (auto part = section(model, shapes + uint64_t{i} * 96, animated, use, albedo, {}, include_snow);
                part && !part->name.empty()) {
                part->ordinal = i;
                result.push_back(*part);
            }
        }
        return result;
    }

    std::string_view field_gradient(uint64_t model, const ModelSection& part, std::string_view ordinate_channel) const {
        const auto material = material_record(model, part.shape);
        if (!material) return {};
        const auto shader = file_.u64(*material + 32);
        if (!shader || file_.name(file_.u64(shader)) != "Park_UBER" ||
            shader_option(shader, "albed_texcoord") != "0" || shader_option(shader, "tex_coord0_uv") != "0" ||
            shader_option(shader, "tev_tev0_texture_select") != "4" ||
            shader_option(shader, "tev_tev0_texture_v_select") != "305" ||
            shader_option(shader, "tev_tev0_texture_v_select_channel") != ordinate_channel ||
            sampler_texture(*material, shader, "_a0") != part.color ||
            (!part.opacity.empty() && sampler_texture(*material, shader, "_op0") != part.opacity)) return {};
        return sampler_texture(*material, shader, "_ex0");
    }

    std::vector<ModelSection> interactive_tree_sections(uint64_t model, uint32_t mask) const {
        const auto count = file_.u16(model + 106);
        if (!count || count > 32 || (count < 32 && (mask >> count))) return {};
        const auto shapes = file_.u64(model + 40);
        file_.bytes(shapes, uint64_t{count} * 96);
        std::vector<ModelSection> result;
        for (uint32_t i = 0; i < count; ++i) {
            if (mask && !(mask & (1u << i))) continue;
            const auto shape = shapes + uint64_t{i} * 96;
            const auto material = material_record(model, shape);
            if (!material || shadow_only_material(*material)) continue;
            const auto shader = file_.u64(*material + 32);
            if (!shader) continue;
            const auto color = sampler_texture(*material, shader, "_a0");
            const bool constant_alpha = shader_option(shader, "material_alpha") == "1000" &&
                                        sampler_texture(*material, shader, "_op0").empty();
            auto part = section(model, shape, true, SectionUse::field, color, constant_alpha ? color : std::string_view{});
            if (!part || part->name.empty()) continue;
            if (constant_alpha) part->alpha_cutoff.reset();
            result.push_back(*part);
        }
        return result;
    }

    std::optional<SurfaceEmissionSource> surface_emission(uint64_t model, const ModelSection& part,
                                                         bool furniture = false) const {
        if (part.alpha_blend || (part.alpha_cutoff && !furniture)) return std::nullopt;
        const auto material = material_record(model, part.shape);
        if (!material) return std::nullopt;
        const auto assignment = file_.u64(*material + 32);
        if (file_.name(file_.u64(assignment)) != "Park_UBER") return std::nullopt;
        const auto choices = file_.u64(assignment + 48), keys = file_.u64(assignment + 56);
        const auto option = [&](std::string_view name) { return shader_entry(choices, keys, name); };
        const auto emission_color = option("material_emission_color");
        const auto emission_edge = option("enable_emission_edge");
        // Park f73aa31f45463d65 samples RGB emission and the original cutout on the same TexCoord0.
        const bool cutout = part.alpha_cutoff == .5f && !part.opacity.empty() &&
            sampler_texture(*material, assignment, "_op0", SamplerAddress::repeat) == part.opacity &&
            park_shader_fingerprint(assignment) == 0x05d5961687fb90fbull;
        if (part.alpha_cutoff && !cutout) return std::nullopt;
        const bool edge = furniture && emission_color == "200" && emission_edge == "1";
        const bool alpha_mask = furniture && part.material == "mReBody" && emission_color == "200" &&
            emission_edge == "0" && park_shader_fingerprint(assignment) == 0xa619d73e243bc4bbull;
        if (!edge && !alpha_mask && (emission_color != "3" || emission_edge != "0")) return std::nullopt;
        constexpr std::pair<std::string_view, std::string_view> options[]{
            {"enable_emission", "1"}, {"enable_emission_albed", "0"}, {"emission_texcoord", "0"}, {"tex_coord0_uv", "0"},
            {"tex_coord0_mtx", "0"}, {"tex_coord0_calc", "0"},
        };
        if (!std::ranges::all_of(options, [&](const auto& entry) {
                return option(entry.first) == entry.second;
            })) return std::nullopt;
        constexpr std::pair<std::string_view, std::string_view> state[]{
            {"gsys_render_state_blend_mode", "none"},
            {"gsys_depth_test_enable", "true"}, {"gsys_depth_test_write", "true"},
            {"gsys_depth_test_func", "lequal"},
        };
        if (render_string(*material, "gsys_render_state_mode") != (cutout ? "mask" : "opaque") ||
            render_string(*material, "gsys_alpha_test_enable") != (cutout ? "true" : "false") ||
            (cutout && render_string(*material, "gsys_alpha_test_func") != "gequal") ||
            !std::ranges::all_of(state, [&](const auto& entry) {
                return render_string(*material, entry.first) == entry.second;
            })) return std::nullopt;
        const auto image = sampler_texture(*material, assignment, "_e0",
                                           furniture ? SamplerAddress::repeat : SamplerAddress::unchecked);
        const auto fog_ignore = option("enable_emission_fog_ignore");
        if (image.empty() || (fog_ignore != "0" && fog_ignore != "1")) return std::nullopt;
        const auto offset = material_parameter(*material, "tex_srt0", 30, sizeof(TextureSrt));
        const TextureSrt srt{file_.u32(offset), file_.f32(offset + 4), file_.f32(offset + 8),
                             file_.f32(offset + 12), file_.f32(offset + 16), file_.f32(offset + 20)};
        const auto uv = axis_aligned_texture_transform(srt);
        const auto intensity = file_.f32(material_parameter(*material, "material_emission_intensity", 12, 4));
        if (!uv || !std::isfinite(intensity) || intensity < 0) return std::nullopt;
        SurfaceEmissionSource source{image, {}, {0, *uv, intensity, fog_ignore == "1", part.ordinal}};
        if (!furniture) return source;

        const auto matches = [&](const auto& entries) {
            return std::ranges::all_of(entries, [&](const auto& entry) { return option(entry.first) == entry.second; });
        };
        if (file_.name(file_.u64(assignment + 8)) != "park_uber" || fog_ignore != "0" ||
            render_string(*material, "gsys_render_state_display_face") != "front" ||
            sampler_texture(*material, assignment, "_a0") != part.color) return std::nullopt;
        if (alpha_mask) {
            // Park ecf4cdb7c78bd251 uses the linear _e0 alpha, multiplied by
            // const_color0.rgb, const_color0.a and material_emission_intensity.
            const auto color = material_parameter(*material, "const_color0", 15, 16);
            const std::array rgba{file_.f32(color), file_.f32(color + 4),
                                  file_.f32(color + 8), file_.f32(color + 12)};
            if (!std::ranges::all_of(rgba, [](float value) { return std::isfinite(value) && value >= 0.f; }))
                return std::nullopt;
            source.material.alpha_mask_color = {rgba[0], rgba[1], rgba[2]};
            source.material.intensity *= rgba[3];
            return source;
        }
        if (!edge) {
            // This TEV program multiplies the authored RGB map by const_color0.a.
            constexpr std::pair<std::string_view, std::string_view> rgb_options[]{
                {"material_diffuse_color", "0"}, {"albed_texcoord", "0"},
                {"enable_tev0_color", "1"}, {"enable_tev0_texture", "0"}, {"tev_tev0_output", "3"},
                {"tev_tev0_post_effect", "1"}, {"tev_tev0_mode", "0"}, {"tev_tev0_calc_mode", "7"},
                {"tev_tev0_color_a", "100"}, {"tev_tev0_color_a_channel", "6"},
                {"tev_tev0_color_b", "3"}, {"tev_tev0_color_b_channel", "0"},
                {"tev_tev0_color_c", "500"}, {"tev_tev0_color_d", "500"},
                {"enable_tev1_color", "0"}, {"enable_tev1_texture", "0"}, {"enable_tev2_color", "0"},
                {"enable_tev2_texture", "0"}, {"enable_tev3_color", "0"}, {"enable_tev3_texture", "0"},
                {"enable_tev4_color", "1"}, {"enable_tev4_texture", "0"}, {"tev_tev4_output", "201"},
                {"enable_tev5_color", "0"}, {"enable_tev5_texture", "0"}, {"enable_tev6_color", "0"},
                {"enable_tev6_texture", "0"}, {"enable_tev7_color", "0"}, {"enable_tev7_texture", "0"},
            };
            if (std::ranges::find(furnishing_rgb_emission_materials, part.material) == furnishing_rgb_emission_materials.end() ||
                !matches(rgb_options)) return std::nullopt;
            const auto color = material_parameter(*material, "const_color0", 15, 16);
            const auto weight = file_.f32(color + 12);
            if (!(weight >= 0 && weight <= 1)) return std::nullopt;
            source.material.intensity *= weight;
            return source;
        }

        // The stock furniture program emits TEV0's RGB texture times const_color4.a,
        // with a view-angle attenuation from the UV0 tangent-space normal.
        constexpr std::pair<std::string_view, std::string_view> edge_options[]{
            {"material_diffuse_color", "0"}, {"albed_texcoord", "0"},
            {"material_select_normal", "1"}, {"enable_normal_map", "1"}, {"normal_texcoord", "0"},
            {"enable_normal_both", "0"}, {"enable_normal_map2", "0"}, {"enable_normal_scale", "0"},
            {"enable_normal_scale_mask", "0"}, {"enable_materialblend_normal", "0"},
            {"enable_tev0_color", "1"}, {"enable_tev0_texture", "0"}, {"tev_tev0_output", "200"},
            {"tev_tev0_post_effect", "0"}, {"tev_tev0_mode", "0"}, {"tev_tev0_calc_mode", "7"},
            {"tev_tev0_color_a", "104"}, {"tev_tev0_color_a_channel", "6"},
            {"tev_tev0_color_b", "3"}, {"tev_tev0_color_b_channel", "0"},
            {"tev_tev0_color_c", "500"}, {"tev_tev0_color_d", "500"},
            {"enable_tev1_color", "0"}, {"enable_tev1_texture", "0"}, {"enable_tev2_color", "0"},
            {"enable_tev2_texture", "0"}, {"enable_tev3_color", "0"}, {"enable_tev3_texture", "0"},
            {"enable_tev4_color", "1"}, {"enable_tev4_texture", "0"}, {"tev_tev4_output", "201"},
            {"enable_tev5_color", "0"}, {"enable_tev5_texture", "0"}, {"enable_tev6_color", "0"},
            {"enable_tev6_texture", "0"}, {"enable_tev7_color", "0"}, {"enable_tev7_texture", "0"},
        };
        if (!matches(edge_options)) return std::nullopt;
        source.normal = sampler_texture(*material, assignment, "_n0", SamplerAddress::repeat);
        if (source.normal.empty()) return std::nullopt;
        const auto color = material_parameter(*material, "const_color4", 15, 16);
        const auto weight = file_.f32(color + 12);
        const auto sharpness = file_.f32(material_parameter(*material, "emission_edge_gradation_sharpness", 12, 4));
        const auto edge_intensity = file_.f32(material_parameter(*material, "emission_edge_intensity", 12, 4));
        if (!(weight >= 0 && weight <= 1) || !std::isfinite(sharpness) || sharpness <= 0 ||
            !std::isfinite(edge_intensity) || edge_intensity < 0) return std::nullopt;
        source.material.intensity *= weight;
        source.material.edge = SurfaceEmissionEdge{0, sharpness, edge_intensity};
        return source;
    }

    std::optional<ParkSurfaceSource> park_surface_source(uint64_t model, uint64_t shape,
                                                        std::string_view diffuse_mode = "0",
                                                        SamplerAddress address = SamplerAddress::repeat) const {
        const auto material = material_record(model, shape);
        if (!material) return std::nullopt;
        const auto assignment = file_.u64(*material + 32);
        if (!assignment || file_.name(file_.u64(assignment)) != "Park_UBER" ||
            file_.name(file_.u64(assignment + 8)) != "park_uber") return std::nullopt;
        constexpr std::pair<std::string_view, std::string_view> options[]{
            {"albed_texcoord", "0"},
            {"material_select_normal", "1"}, {"enable_normal_map", "1"}, {"normal_texcoord", "0"},
            {"enable_normal_map2", "0"}, {"enable_normal_scale", "0"}, {"enable_normal_scale_mask", "0"},
            {"enable_materialblend_normal", "0"}, {"material_select_roughness", "2"},
            {"material_select_occlusion", "2"}, {"material_select_occlusion_channel", "1"},
            {"spec_texcoord", "0"}, {"tex_coord0_uv", "0"}, {"tex_coord0_mtx", "0"}, {"tex_coord0_calc", "0"},
            {"enable_ambient_occlusion", "1"}, {"enable_ibl", "1"}, {"enable_ibl_diffuse", "1"},
            {"enable_ibl_specular", "1"},
        };
        if (shader_option(assignment, "material_diffuse_color") != diffuse_mode) return std::nullopt;
        for (const auto& [name, value] : options)
            if (shader_option(assignment, name) != value) return std::nullopt;
        const auto roughness = shader_option(assignment, "material_select_roughness_channel");
        const auto two_sided = shader_option(assignment, "enable_normal_both");
        if ((roughness != "2" && roughness != "3") || (two_sided != "0" && two_sided != "1"))
            return std::nullopt;
        const auto normal = sampler_texture(*material, assignment, "_n0", address);
        const auto mix = sampler_texture(*material, assignment, "_s0", address);
        if (normal.empty() || mix.empty() || sampler_texture(*material, assignment, "_a0").empty() ||
            !linear_anisotropic_sampler(*material, assignment, "_n0", normal, address) ||
            !linear_anisotropic_sampler(*material, assignment, "_s0", mix, address))
            return std::nullopt;
        return ParkSurfaceSource{normal, mix, roughness == "2" ? 2u : 3u, two_sided == "1"};
    }

    std::optional<ParkOpaqueSurface> park_opaque_surface(uint64_t model, uint64_t shape, std::string_view albedo,
                                                        ParkOpaqueProfile profile, bool posed) const {
        const auto material = material_record(model, shape);
        const auto influences = file_.u8(shape + 90);
        const bool facade = profile == ParkOpaqueProfile::facade;
        const bool plaza = profile == ParkOpaqueProfile::plaza;
        const bool furniture = profile == ParkOpaqueProfile::furniture;
        const bool equipment = profile == ParkOpaqueProfile::equipment;
        const bool rigid = plaza || (furniture && !posed);
        const auto max_influences = equipment || (furniture && posed) ? 4u : 1u;
        if (!material || file_.u8(shape + 91) != 1 || influences > max_influences || (rigid && influences))
            return std::nullopt;
        const auto assignment = file_.u64(*material + 32);
        if (!assignment) return std::nullopt;
        const auto address = equipment ? SamplerAddress::clamp : SamplerAddress::repeat;
        const auto surface = park_surface_source(model, shape, plaza ? "200" : "0", address);
        if (!surface || surface->flip_backface_normal) return std::nullopt;
        const auto fingerprint = park_shader_fingerprint(assignment);
        const bool wearable = equipment && fingerprint == park_opaque_wearable;
        if (surface->roughness_channel != (furniture || wearable ? 3u : 2u) ||
            !park_opaque_shader_options(fingerprint, profile))
            return std::nullopt;

        constexpr std::pair<std::string_view, std::string_view> render_states[]{
            {"gsys_render_state_mode", "opaque"}, {"gsys_render_state_display_face", "front"},
            {"gsys_render_state_blend_mode", "none"}, {"gsys_depth_test_enable", "true"},
            {"gsys_depth_test_func", "lequal"}, {"gsys_depth_test_write", "true"},
            {"gsys_alpha_test_enable", "false"},
        };
        if (!std::ranges::all_of(render_states, [&](const auto& entry) {
                return render_string(*material, entry.first) == entry.second;
            })) return std::nullopt;
        if (!linear_anisotropic_sampler(*material, assignment, "_a0", albedo, address, true) ||
            !linear_anisotropic_sampler(*material, assignment, "_n0", surface->normal, address, true) ||
            !linear_anisotropic_sampler(*material, assignment, "_s0", surface->mix, address, true))
            return std::nullopt;

        if (facade) {
            if (file_.name(file_.u64(*material + 8)) != "mWall" || influences != 1 ||
                albedo != "mWall_Alb" || surface->normal != "mWall_Nrm" || surface->mix != "mWall_Mix")
                return std::nullopt;
            const auto joints = vertex_stream(file_.u64(shape + 16), "_i0");
            if (joints.format != VertexFormat::uint8 || joints.count != 2018) return std::nullopt;
            for (uint64_t i = 0; i < joints.count; ++i)
                if (file_.u8(joints.offset + i * joints.stride) != 9) return std::nullopt;
        } else {
            if ((!sampler_texture(*material, assignment, "_e0").empty() && fingerprint != park_opaque_emissive &&
                 fingerprint != park_opaque_tinted && fingerprint != park_opaque_lobby &&
                 fingerprint != park_opaque_furniture_emissive) ||
                !sampler_texture(*material, assignment, "_op0").empty())
                return std::nullopt;
            if (influences && !posed &&
                !house_root_attached(model, shape, vertex_stream(file_.u64(shape + 16), "_p0").count))
                return std::nullopt;
        }

        const auto transform = material_parameter(*material, "tex_srt0", 30, sizeof(TextureSrt));
        const TextureSrt srt{file_.u32(transform), file_.f32(transform + 4), file_.f32(transform + 8),
                             file_.f32(transform + 12), file_.f32(transform + 16), file_.f32(transform + 20)};
        if (axis_aligned_texture_transform(srt) != std::array{1.f, 1.f, 0.f, 0.f}) return std::nullopt;
        const auto scalar = [&](std::string_view key) { return file_.f32(material_parameter(*material, key, 12, 4)); };
        const float f0 = scalar("material_fresnel_offset"), ambient = scalar("material_tc_ambient");
        const auto output_alpha = material_parameter(*material, "gsys_xlu_zprepass_alpha", 15, 16);
        if (!(f0 >= 0.f && f0 <= 1.f) || !(ambient > 0.f && ambient <= 16.f) ||
            ((facade || fingerprint == park_opaque_lobby) && scalar("material_emission_intensity") != 0.f) || scalar("material_game_fill_ratio") != 0.f ||
            scalar("model_env_instance_intensity") != 1.f || scalar("material_force_alpha") != 1.f ||
            file_.f32(output_alpha) != 1.f)
            return std::nullopt;
        // The furniture's authored BC1 view copies blue into alpha. The packed
        // texture still exposes the same roughness value through blue.
        ParkSurfaceMaterial result{.roughness_channel = wearable ? 3u : 2u, .dielectric_f0 = f0, .ambient = ambient};
        if (equipment) {
            result.equipment = park_equipment_controls(*material, wearable ? ParkEquipmentProfile::opaque_wearable :
                                                                                 ParkEquipmentProfile::opaque_tool);
            if (!result.equipment) return std::nullopt;
        }
        if (furniture) {
            const auto floor = scalar("const_float6");
            if (!(floor >= 0.f && floor <= 1.f)) return std::nullopt;
            result.probe_roughness_floor = floor;
        }
        if (plaza) {
            const auto rgb = [&](std::string_view name) {
                const auto parameter = material_parameter(*material, name, 15, 16);
                return std::array{file_.f32(parameter), file_.f32(parameter + 4), file_.f32(parameter + 8)};
            };
            const ParkGrazingDiffuse grazing{rgb("const_color0"), rgb("const_color1"),
                                            scalar("const_float0"), scalar("const_float7")};
            if (!grazing.valid()) return std::nullopt;
            result.grazing_diffuse = grazing;
        }
        std::string_view tint_mask;
        const auto authored_rgb = [&](std::string_view name) -> std::optional<std::array<float, 3>> {
            const auto parameter = material_parameter(*material, name, 15, 16);
            const std::array color{file_.f32(parameter), file_.f32(parameter + 4), file_.f32(parameter + 8)};
            if (!std::ranges::all_of(color, [](float value) { return value >= 0.f && value <= 1.f; })) return {};
            return color;
        };
        if (fingerprint == park_opaque_vertex_tinted) {
            const auto fixed = authored_rgb("const_color1");
            if (!fixed || vertex_stream(file_.u64(shape + 16), "_c0").format != VertexFormat::unorm8x4) return std::nullopt;
            result.tint = ParkSurfaceMaterial::Tint{std::nullopt, *fixed, true};
        }
        if (fingerprint == park_opaque_tinted) {
            tint_mask = sampler_texture(*material, assignment, "_ex0");  // Material sampler _albgry0.
            const auto fixed = material_parameter(*material, "const_color0", 15, 16);
            const std::array color{file_.f32(fixed), file_.f32(fixed + 4), file_.f32(fixed + 8)};
            if (tint_mask.empty() || !linear_anisotropic_sampler(*material, assignment, "_ex0", tint_mask, address, true) ||
                !std::ranges::all_of(color, [](float value) { return value >= 0.f && value <= 1.f; }))
                return std::nullopt;
            result.tint = ParkSurfaceMaterial::Tint{0u, color, false};
        }
        return ParkOpaqueSurface{*surface, result, fingerprint, tint_mask};
    }

    // Hair shades like a masked wearable without edge light: roughness in mix alpha, occlusion in green.
    std::optional<ParkHairSurface> park_hair_surface(uint64_t model, uint64_t shape) const {
        const auto material = material_record(model, shape);
        if (!material) return std::nullopt;
        const auto assignment = file_.u64(*material + 32);
        if (!assignment || park_shader_fingerprint(assignment) != park_masked_hair ||
            sampler_texture(*material, assignment, "_a0") != "mHair_AlbGry")
            return std::nullopt;
        const auto normal = sampler_texture(*material, assignment, "_n0");
        const auto mix = sampler_texture(*material, assignment, "_s0");
        if (normal.empty() || mix.empty()) return std::nullopt;
        const auto scalar = [&](std::string_view key) { return file_.f32(material_parameter(*material, key, 12, 4)); };
        const float f0 = scalar("material_fresnel_offset"), ambient = scalar("material_tc_ambient");
        if (!(f0 >= 0.f && f0 <= 1.f) || !(ambient > 0.f && ambient <= 16.f)) return std::nullopt;
        return ParkHairSurface{ParkSurfaceMaterial{.roughness_channel = 3u, .dielectric_f0 = f0, .ambient = ambient,
                                                   .equipment = ParkEquipmentMaterial{ParkEquipmentProfile::masked_hair}},
                               normal, mix};
    }

    std::optional<ParkOpaqueSurface> park_masked_garment_surface(uint64_t model, const ModelSection& part) const {
        const auto material = material_record(model, part.shape);
        if (!material || file_.u8(part.shape + 90) > 4 || !masked_garment_material(*material, part, false))
            return std::nullopt;
        const auto assignment = file_.u64(*material + 32);
        if (!assignment || park_shader_fingerprint(assignment) != park_masked_wearable ||
            !sampler_texture(*material, assignment, "_e0").empty())
            return std::nullopt;

        constexpr auto address = SamplerAddress::clamp;
        const auto maps = park_surface_source(model, part.shape, "0", address);
        if (!maps || !maps->flip_backface_normal || maps->roughness_channel != 3 ||
            !linear_anisotropic_sampler(*material, assignment, "_a0", part.color, address, true) ||
            !linear_anisotropic_sampler(*material, assignment, "_n0", maps->normal, address, true) ||
            !linear_anisotropic_sampler(*material, assignment, "_s0", maps->mix, address, true) ||
            !linear_anisotropic_sampler(*material, assignment, "_op0", part.opacity, address, true, std::nullopt, 3.f))
            return std::nullopt;

        const auto transform = material_parameter(*material, "tex_srt0", 30, sizeof(TextureSrt));
        const TextureSrt srt{file_.u32(transform), file_.f32(transform + 4), file_.f32(transform + 8),
                             file_.f32(transform + 12), file_.f32(transform + 16), file_.f32(transform + 20)};
        const auto scalar = [&](std::string_view key) { return file_.f32(material_parameter(*material, key, 12, 4)); };
        const auto output_alpha = material_parameter(*material, "gsys_xlu_zprepass_alpha", 15, 16);
        const float f0 = scalar("material_fresnel_offset"), ambient = scalar("material_tc_ambient");
        if (axis_aligned_texture_transform(srt) != std::array{1.f, 1.f, 0.f, 0.f} ||
            !(f0 >= 0.f && f0 <= 1.f) || !(ambient > 0.f && ambient <= 16.f) ||
            scalar("material_game_fill_ratio") != 0.f || scalar("model_env_instance_intensity") != 1.f ||
            scalar("material_force_alpha") != 1.f || file_.f32(output_alpha) != 1.f)
            return std::nullopt;
        ParkSurfaceMaterial result{.roughness_channel = maps->roughness_channel, .dielectric_f0 = f0, .ambient = ambient,
                                   .equipment = park_equipment_controls(*material, ParkEquipmentProfile::masked_wearable)};
        if (!result.equipment) return std::nullopt;
        return ParkOpaqueSurface{*maps, result};
    }

    std::optional<ParkSurfaceMaterial> park_room_surface(uint64_t model, const ModelSection& section,
                                                        bool museum_lobby = false) const {
        const bool floor = section.color == "mDummyFloor_Alb";
        const bool lobby_wood = museum_lobby && section.material == "mWainscot";
        const bool lobby_fixture = museum_lobby && (section.material == "mBench" || section.material == "mStair");
        const bool lobby_masonry = museum_lobby && (section.material == "mBrick" || section.material == "mBrickAccessory");
        const bool lobby_floor = museum_lobby && (section.material == "mEntranceInterior" ||
            section.material == "mEntranceInteriorEnt3" || section.material == "mTileMedallion");
        const bool opaque_facing = museum_lobby && section.front_faces_only && section.alpha_cutoff == 0.f;
        if ((museum_lobby ? !lobby_wood && !lobby_fixture && !lobby_floor && !lobby_masonry :
                            !floor && section.color != "mDummyWall_Alb") ||
            (section.alpha_cutoff && !opaque_facing) || section.alpha_blend || section.tint || !section.opacity.empty() ||
            file_.u8(section.shape + 90) || file_.u8(section.shape + 91) != 1)
            return std::nullopt;
        const auto material = material_record(model, section.shape);
        if (!material) return std::nullopt;
        const auto assignment = file_.u64(*material + 32);
        // Park v05072 (floor) and v05064 (wall) share the normal and mix-map layout.
        // The museum wood and rigid fixture profiles use the lobby's directional lighting input.
        // Museum v03408 adds vertex-modulated albedo and the authored world-projected skylight.
        const auto fingerprint = lobby_wood ? 0x6c18869470850142ull : lobby_fixture ? 0x0bf5b454e03b1e03ull :
                                 lobby_floor ? 0x6d10741b8602eb17ull :
                                 lobby_masonry ? 0x84846f1d3723d8b3ull :
                                 floor ? 0xde4c7406e6e81a51ull : 0xfb97778e040e3763ull;
        if (!assignment || file_.name(file_.u64(assignment)) != "Park_UBER" ||
            file_.name(file_.u64(assignment + 8)) != "park_uber" || park_shader_fingerprint(assignment) != fingerprint)
            return std::nullopt;

        constexpr std::pair<std::string_view, std::string_view> render_states[]{
            {"gsys_render_state_mode", "opaque"}, {"gsys_render_state_display_face", "front"},
            {"gsys_render_state_blend_mode", "none"}, {"gsys_depth_test_enable", "true"},
            {"gsys_depth_test_func", "lequal"}, {"gsys_depth_test_write", "true"},
            {"gsys_alpha_test_enable", "false"},
        };
        if (!std::ranges::all_of(render_states, [&](const auto& entry) {
                return render_string(*material, entry.first) == entry.second;
            })) return std::nullopt;

        const auto address_v = floor || museum_lobby ? SamplerAddress::repeat : SamplerAddress::clamp;
        const std::string_view map_prefix = museum_lobby ? section.material : floor ? "mDummyFloor" : "mDummyWall";
        constexpr std::pair<std::string_view, std::string_view> bindings[]{
            {"_a0", "_Alb"}, {"_n0", "_Nrm"}, {"_s0", "_Mix"},
        };
        for (const auto& [role, suffix] : bindings)
            if (!linear_anisotropic_sampler(*material, assignment, role, std::string(map_prefix).append(suffix),
                                            SamplerAddress::repeat, true, address_v))
                return std::nullopt;

        const auto uv = [&](std::string_view key) {
            const auto at = material_parameter(*material, key, 30, sizeof(TextureSrt));
            return axis_aligned_texture_transform({file_.u32(at), file_.f32(at + 4), file_.f32(at + 8),
                                                   file_.f32(at + 12), file_.f32(at + 16), file_.f32(at + 20)});
        };
        if (uv("tex_srt0") != std::array{1.f, 1.f, 0.f, 0.f}) return std::nullopt;
        const auto scalar = [&](std::string_view name) { return file_.f32(material_parameter(*material, name, 12, 4)); };
        const auto f0 = scalar("material_fresnel_offset"), roughness = scalar("material_roughness");
        const auto ambient = scalar("material_tc_ambient"), environment = scalar("model_env_instance_intensity");
        const auto unit = [](float value) { return value >= 0.f && value <= 1.f; };
        const auto output_alpha = material_parameter(*material, "gsys_xlu_zprepass_alpha", 15, 16);
        if (!unit(f0) || !unit(roughness) || !(ambient > 0.f && ambient <= 16.f) ||
            scalar("material_game_fill_ratio") != 0.f ||
            (museum_lobby ? !(environment >= 0.f && environment <= 16.f) : environment != 1.f) ||
            scalar("material_force_alpha") != 1.f || file_.f32(output_alpha) != 1.f)
            return std::nullopt;
        ParkSurfaceMaterial result{.roughness_channel = 2, .dielectric_f0 = f0, .ambient = ambient,
                                   .indoor_roughness_scale = roughness, .indoor_probe_required = !floor && !lobby_floor,
                                   .indoor_environment_intensity = museum_lobby ? std::optional{environment} : std::nullopt};
        if (lobby_floor) {
            const auto skylight_uv = uv("tex_srt1");
            const auto address = section.material == "mEntranceInteriorEnt3" ? SamplerAddress::repeat : SamplerAddress::clamp;
            if (!root_surface(section.shape) || !skylight_uv || (*skylight_uv)[0] <= 0.f || (*skylight_uv)[1] <= 0.f ||
                !linear_anisotropic_sampler(*material, assignment, "_ex0", "mSkylight_Alb", address, true))
                return std::nullopt;
            result.indoor_skylight = ParkSurfaceMaterial::IndoorSkylight{UINT32_MAX, *skylight_uv};
        }
        if (lobby_masonry) {
            if (!linear_anisotropic_sampler(*material, assignment, "_ex0", std::string(map_prefix).append("_Mix"),
                                            SamplerAddress::repeat, true) ||
                vertex_stream(file_.u64(section.shape + 16), "_u2").format != VertexFormat::half2)
                return std::nullopt;
            result.indoor_light_mask = true;
        }
        return result;
    }

    std::vector<std::array<uint8_t, 4>> unorm_vertex_colors(uint64_t shape, size_t vertices) const {
        const auto color = vertex_stream(file_.u64(shape + 16), "_c0");
        if (color.count != vertices || color.format != VertexFormat::unorm8x4)
            throw std::invalid_argument("unsupported UNORM8 BFRES vertex colors");
        std::vector<std::array<uint8_t, 4>> colors(vertices);
        auto at = color.offset;
        for (auto& vertex : colors) {
            std::ranges::copy(file_.bytes(at, vertex.size()), vertex.begin());
            at += color.stride;
        }
        return colors;
    }

    std::vector<std::array<uint16_t, 2>> lobby_light_mask_uv(uint64_t shape, size_t vertices) const {
        const auto uv = vertex_stream(file_.u64(shape + 16), "_u2");
        if (uv.count != vertices || uv.format != VertexFormat::half2)
            throw std::invalid_argument("unsupported original lobby mask UVs");
        std::vector<std::array<uint16_t, 2>> result(vertices);
        auto at = uv.offset;
        for (auto& value : result) {
            value = {file_.u16(at), file_.u16(at + 2)};
            for (const auto component : value) (void)half(component);
            at += uv.stride;
        }
        return result;
    }

    std::optional<HomeRoomProbeMaterial> park_room_probe_material(uint64_t model, const ModelSection& section) const {
        const auto material = material_record(model, section.shape);
        if (!material || render_string(*material, "gsys_cube_map_only") != "0") return {};
        const auto assignment = file_.u64(*material + 32);
        const bool floor = section.color == "mDummyFloor_Alb";
        const auto address_v = floor ? SamplerAddress::repeat : SamplerAddress::clamp;
        const auto sampler = [&](std::string_view role, std::string_view texture) {
            return linear_anisotropic_sampler(*material, assignment, role, texture, SamplerAddress::repeat, true, address_v);
        };
        if (floor ? !sampler("_ex0", "mDummyFloor_OclMlp") || !sampler("_ex1", "mDummyFloor_FlrGrd") :
                    !sampler("_ex0", "mDummyWall_OclMlp") || !sampler("_ind", "mDummyWall_Hgt"))
            return {};
        return home_probe_material_values(*material);
    }

    std::optional<HomeRoomProbeMaterial> home_probe_material_values(uint64_t material) const {
        const auto scalar = [&](std::string_view key) { return file_.f32(material_parameter(material, key, 12, 4)); };
        const auto color = [&](std::string_view key) {
            const auto offset = material_parameter(material, key, 15, 16);
            return std::array{file_.f32(offset), file_.f32(offset + 4), file_.f32(offset + 8), file_.f32(offset + 12)};
        };
        const auto indirect = material_parameter(material, "indirect_scale", 13, 8);
        const auto srt = material_parameter(material, "tex_srt2", 30, sizeof(TextureSrt));
        const HomeRoomProbeMaterial response{
            scalar("inside_ao_multiply_intensity"), scalar("ibl_const_albedo_brightness"), scalar("material_indirect_scale"),
            scalar("const_float0"), scalar("const_float1"), {file_.f32(indirect), file_.f32(indirect + 4)},
            color("const_color0"), color("const_color1"),
            {file_.u32(srt), file_.f32(srt + 4), file_.f32(srt + 8), file_.f32(srt + 12), file_.f32(srt + 16), file_.f32(srt + 20)},
        };
        const auto finite = [](float value) { return std::isfinite(value); };
        if (!std::ranges::all_of(std::array{response.inside_ao_multiply_intensity, response.ibl_const_albedo_brightness,
                                           response.material_indirect_scale, response.const_float0, response.const_float1}, finite) ||
            !std::ranges::all_of(response.indirect_scale, finite) || !std::ranges::all_of(response.const_color0, finite) ||
            !std::ranges::all_of(response.const_color1, finite) || !axis_aligned_texture_transform(response.tex_srt2))
            return {};
        return response;
    }

    std::optional<HomeProbeShellSection> home_probe_shell_section(uint64_t model, const HomeProbeShellSpec& spec) const {
        const auto shape = shape_record(model, spec.shape);
        const bool curtain = spec.profile == HomeRoomProbeShellProfile::curtain;
        if (shape != file_.u64(model + 40) + 96ull * spec.ordinal || file_.u8(shape + 91) != 1 ||
            file_.u16(shape + 84) != 0 || file_.u8(shape + 90) != (curtain ? 3 : 0)) return {};
        const auto material = material_record(model, shape);
        if (!material || file_.name(file_.u64(*material + 8)) != spec.material) return {};
        const auto assignment = file_.u64(*material + 32);
        if (!assignment || file_.name(file_.u64(assignment)) != "Park_UBER" ||
            file_.name(file_.u64(assignment + 8)) != "park_uber" || park_shader_fingerprint(assignment) != spec.fingerprint)
            return {};
        constexpr std::pair<std::string_view, std::string_view> states[]{
            {"gsys_cube_map_only", "0"}, {"gsys_render_state_display_face", "front"}, {"gsys_depth_test_enable", "true"},
            {"gsys_depth_test_func", "lequal"}, {"gsys_alpha_test_enable", "false"},
        };
        if (!std::ranges::all_of(states, [&](const auto& state) { return render_string(*material, state.first) == state.second; }))
            return {};
        const bool glass = spec.profile == HomeRoomProbeShellProfile::window_glass;
        if (render_string(*material, "gsys_render_state_mode") != (glass ? "translucent" : "opaque") ||
            render_string(*material, "gsys_render_state_blend_mode") != (glass ? "color" : "none") ||
            render_string(*material, "gsys_depth_test_write") != (glass ? "false" : "true")) return {};

        const auto sampler = [&](std::string_view role) -> std::optional<HomeProbeShellSampler> {
            const auto name = sampler_texture(*material, assignment, role);
            if (name.empty()) return {};
            if (linear_anisotropic_sampler(*material, assignment, role, name, SamplerAddress::repeat, true))
                return HomeProbeShellSampler{name, false};
            if (linear_anisotropic_sampler(*material, assignment, role, name, SamplerAddress::repeat, true, SamplerAddress::clamp))
                return HomeProbeShellSampler{name, true};
            return {};
        };
        const auto albedo = sampler("_a0"), normal = sampler("_n0"), mix = sampler("_s0");
        if (!albedo || !normal || !mix) return {};
        std::optional<HomeProbeShellSampler> auxiliary;
        const bool ceiling = spec.finish == HomeProbeFinish::ceiling_and_wall;
        if (ceiling || spec.profile == HomeRoomProbeShellProfile::landing || glass) {
            auxiliary = sampler(glass ? "_op0" : "_ex0");
            if (!auxiliary || auxiliary->texture != (ceiling ? "mDummyFloor_OclMlp" : glass ? "mGlass_OP" : "mDummyWall_OclMlp"))
                return {};
        }

        const auto response = home_probe_material_values(*material);
        const auto scalar = [&](std::string_view key) { return file_.f32(material_parameter(*material, key, 12, 4)); };
        const float f0 = scalar("material_fresnel_offset"), roughness = scalar("material_roughness");
        const auto unit = [](float value) { return value >= 0.f && value <= 1.f; };
        const auto alpha = material_parameter(*material, "gsys_xlu_zprepass_alpha", 15, 16);
        if (!response || !unit(f0) || !unit(roughness) || file_.f32(alpha) != 1.f || scalar("material_force_alpha") != 1.f)
            return {};
        const auto texture_srt = [&](std::string_view key) {
            const auto p = material_parameter(*material, key, 30, sizeof(TextureSrt));
            return TextureSrt{file_.u32(p), file_.f32(p + 4), file_.f32(p + 8), file_.f32(p + 12), file_.f32(p + 16), file_.f32(p + 20)};
        };
        const std::array srt{texture_srt("tex_srt0"), texture_srt("tex_srt1")};
        for (const auto& value : srt) {
            if (value.mode != 0 || !std::ranges::all_of(std::array{value.scale_u, value.scale_v, value.angle,
                                                                  value.translate_u, value.translate_v},
                                                        [](float lane) { return std::isfinite(lane); })) return {};
        }
        return HomeProbeShellSection{shape, {*albedo, *normal, *mix}, auxiliary, *response, srt, f0, roughness};
    }

    std::vector<std::array<float, 2>> home_probe_shell_uv1(uint64_t shape, size_t positions) const {
        const auto uv = vertex_stream(file_.u64(shape + 16), "_u1");
        if (uv.count != positions || (uv.format != VertexFormat::unorm8x2 && uv.format != VertexFormat::float2 &&
                                      uv.format != VertexFormat::half2))
            throw std::invalid_argument("unsupported room probe secondary coordinates");
        return attributes<2>(uv);
    }

    std::vector<std::array<float, 4>> home_probe_shell_colors(uint64_t shape, size_t positions) const {
        const auto color = vertex_stream(file_.u64(shape + 16), "_c0");
        if (color.count != positions || (color.format != VertexFormat::unorm8x4 && color.format != VertexFormat::float4))
            throw std::invalid_argument("unsupported room probe vertex colors");
        return attributes<4>(color);
    }

    std::optional<Mesh> park_grass(uint64_t model, uint64_t shape) const {
        if (!root_surface(shape) || file_.u8(shape + 91) != 1) return {};
        const auto material = material_record(model, shape);
        if (!material || file_.name(file_.u64(*material + 8)) != "mGrass") return {};
        constexpr std::pair<std::string_view, std::string_view> states[]{
            {"gsys_render_state_mode", "opaque"}, {"gsys_render_state_display_face", "front"},
            {"gsys_render_state_blend_mode", "none"}, {"gsys_depth_test_enable", "true"},
            {"gsys_depth_test_write", "true"}, {"gsys_depth_test_func", "lequal"},
            {"gsys_alpha_test_enable", "false"},
        };
        if (!std::ranges::all_of(states, [&](const auto& state) {
                return render_string(*material, state.first) == state.second;
            })) return {};
        const auto assignment = file_.u64(*material + 32);
        // This original Park program is v03664 (fragment 3662133d0b1b7523).
        if (!assignment || file_.name(file_.u64(assignment)) != "Park_UBER" ||
            file_.name(file_.u64(assignment + 8)) != "park_uber" ||
            park_shader_fingerprint(assignment) != 0x26e025e207bea736ull ||
            !sampler_texture(*material, assignment, "_a0").empty() ||
            !linear_anisotropic_sampler(*material, assignment, "_n0", "mGrass_Nrm", SamplerAddress::repeat, true) ||
            !linear_anisotropic_sampler(*material, assignment, "_s0", "mGrass_Mix", SamplerAddress::repeat, true) ||
            !linear_anisotropic_sampler(*material, assignment, "_ex0", "mGrass_Mix", SamplerAddress::repeat, true) ||
            !linear_anisotropic_sampler(*material, assignment, "_ex1", "mGrass_Grd", SamplerAddress::clamp, true) ||
            !linear_anisotropic_sampler(*material, assignment, "_ex2", "mGrass_GrdEdge", SamplerAddress::clamp, true)) return {};

        const auto uv_transform = [&](std::string_view name) {
            const auto p = material_parameter(*material, name, 30, sizeof(TextureSrt));
            return axis_aligned_texture_transform(TextureSrt{file_.u32(p), file_.f32(p + 4),
                file_.f32(p + 8), file_.f32(p + 12), file_.f32(p + 16), file_.f32(p + 20)});
        };
        const auto uv0 = uv_transform("tex_srt0"), uv1 = uv_transform("tex_srt1");
        if (!uv0 || !uv1) return {};
        const auto scalar = [&](std::string_view name) { return file_.f32(material_parameter(*material, name, 12, 4)); };
        if (scalar("material_game_fill_ratio") != 0.f ||
            file_.f32(material_parameter(*material, "gsys_xlu_zprepass_alpha", 15, 16)) != 1.f) return {};
        const ParkGrassMaterial grass{.normal = 0, .mix = 1, .gradation = 2, .edge_gradation = 3,
            .uv_transform = {*uv0, *uv1}, .edge_exponent = scalar("const_float1"), .normal_bias = scalar("const_float2"),
            .dielectric_f0 = scalar("material_fresnel_offset"), .metalness = scalar("material_metalness"),
            .environment_response = scalar("model_env_instance_intensity"),
            .inside_ao_multiply = scalar("inside_ao_multiply_intensity"), .edge_width = scalar("material_edge_width"),
            .edge_specular_width = scalar("material_edge_light_specular_width"),
            .edge_specular_intensity = scalar("material_edge_light_specular_instensity")};
        const auto unit = [](float value) { return value >= 0.f && value <= 1.f; };
        const auto exponent = [](float value) { return value > 0.f && value <= 16.f; };
        if (!exponent(grass.edge_exponent) || !exponent(grass.edge_width) || !exponent(grass.edge_specular_width) ||
            !unit(grass.normal_bias) || !unit(grass.dielectric_f0) || !unit(grass.metalness) ||
            !std::isfinite(grass.environment_response) || !unit(grass.inside_ao_multiply) ||
            !unit(grass.edge_specular_intensity)) return {};

        auto mesh = geometry(model, shape, false);
        const auto normal = vertex_stream(file_.u64(shape + 16), "_n0");
        if (normal.format != VertexFormat::snorm10x3 || normal.count != mesh.positions.size()) return {};
        mesh.surface_normals = attributes<3>(normal);
        mesh.surface_tangents.assign(mesh.positions.size(), {1, 0, 0, 1});
        mesh.front_faces_only = true;
        mesh.casts_directional_shadow = false;
        mesh.park_grass = grass;
        return mesh;
    }

    ProbeTerrainAsset probe_terrain_geometry() const {
        const auto model = model_record("FldEnvMap");
        if (file_.u16(model + 106) != 2) throw std::invalid_argument("unexpected FldEnvMap sections");
        const auto cliff_shape = shape_record(model, "pCylinder2__mCliff");
        const auto grass_shape = shape_record(model, "pCylinder2__mGrass");
        const auto section = [&](uint64_t shape, std::string_view label) {
            const auto material = material_record(model, shape);
            if (!material || file_.name(file_.u64(*material + 8)) != label || file_.u8(shape + 90) ||
                file_.u8(shape + 91) != 1)
                throw std::invalid_argument("unexpected FldEnvMap material or mesh layout");
            constexpr std::pair<std::string_view, std::string_view> states[]{
                {"gsys_render_state_mode", "opaque"}, {"gsys_render_state_display_face", "front"},
                {"gsys_render_state_blend_mode", "none"}, {"gsys_depth_test_enable", "true"},
                {"gsys_depth_test_write", "true"}, {"gsys_depth_test_func", "lequal"},
                {"gsys_alpha_test_enable", "false"},
            };
            if (!std::ranges::all_of(states, [&](const auto& state) {
                    return render_string(*material, state.first) == state.second;
                })) throw std::invalid_argument("unsupported FldEnvMap raster state");
            const auto assignment = file_.u64(*material + 32);
            constexpr std::pair<std::string_view, std::string_view> common[]{
                {"material_select_normal", "1"}, {"enable_normal_map", "1"}, {"enable_normal_map2", "0"},
                {"gsys_normalmap_BC1", "0"}, {"enable_normal_both", "0"}, {"enable_normal_scale", "0"},
                {"material_select_roughness", "2"}, {"material_select_metalness", "1000"},
                {"material_select_occlusion", "2"}, {"material_select_occlusion_channel", "1"},
                {"spec_texcoord", "0"}, {"enable_ibl", "1"}, {"enable_ibl_diffuse", "1"},
                {"enable_ibl_specular", "1"}, {"enable_ambient_occlusion", "1"},
            };
            if (!assignment || file_.name(file_.u64(assignment)) != "Park_UBER" ||
                file_.name(file_.u64(assignment + 8)) != "park_uber" ||
                !std::ranges::all_of(common, [&](const auto& option) {
                    return shader_option(assignment, option.first) == option.second;
                })) throw std::invalid_argument("unsupported FldEnvMap shading model");
            return std::pair{*material, assignment};
        };
        const auto [cliff_mat, cliff_assignment] = section(cliff_shape, "mCliff");
        const auto [grass_mat, grass_assignment] = section(grass_shape, "mGrass");
        constexpr std::pair<std::string_view, std::string_view> cliff_options[]{
            {"material_diffuse_color", "0"}, {"normal_texcoord", "0"}, {"albed_texcoord", "0"},
            {"material_select_roughness_channel", "3"}, {"tex_coord0_calc", "0"}, {"tex_coord0_mtx", "0"},
        };
        constexpr std::pair<std::string_view, std::string_view> grass_options[]{
            {"material_diffuse_color", "200"}, {"normal_texcoord", "1"}, {"material_select_roughness_channel", "2"},
            {"tex_coord0_calc", "5"}, {"tex_coord0_mtx", "0"}, {"tex_coord1_calc", "5"}, {"tex_coord1_mtx", "1"},
            {"tev_tev0_calc_mode", "7"}, {"tev_tev1_calc_mode", "8"},
            {"tev_tev0_color_a", "2"}, {"tev_tev0_color_b", "4"},
        };
        const auto matches = [&](uint64_t assignment, const auto& options) {
            return std::ranges::all_of(options, [&](const auto& option) {
                return shader_option(assignment, option.first) == option.second;
            });
        };
        if (!matches(cliff_assignment, cliff_options) || !matches(grass_assignment, grass_options) ||
            !sampler_texture(grass_mat, grass_assignment, "_a0").empty() ||
            !linear_anisotropic_sampler(cliff_mat, cliff_assignment, "_a0", "mCliff_Alb", SamplerAddress::repeat, true) ||
            !linear_anisotropic_sampler(cliff_mat, cliff_assignment, "_n0", "mCliff_Nrm", SamplerAddress::repeat, true) ||
            !linear_anisotropic_sampler(cliff_mat, cliff_assignment, "_s0", "mCliff_Mix", SamplerAddress::repeat, true) ||
            !linear_anisotropic_sampler(grass_mat, grass_assignment, "_n0", "mGrass_Nrm", SamplerAddress::repeat, true) ||
            !linear_anisotropic_sampler(grass_mat, grass_assignment, "_s0", "mGrass_Mix", SamplerAddress::repeat, true) ||
            !linear_anisotropic_sampler(grass_mat, grass_assignment, "_ex0", "mGrass_Mix", SamplerAddress::repeat, true) ||
            !linear_anisotropic_sampler(grass_mat, grass_assignment, "_ex1", "mGrass_Grd", SamplerAddress::clamp, true) ||
            !linear_anisotropic_sampler(grass_mat, grass_assignment, "_ex2", "mGrass_GrdEdge", SamplerAddress::clamp, true))
            throw std::invalid_argument("unsupported FldEnvMap material selectors or bindings");

        const auto scalar = [&](uint64_t mat, std::string_view name) {
            return file_.f32(material_parameter(mat, name, 12, 4));
        };
        const auto coefficients = [&](uint64_t mat) {
            const float f0 = scalar(mat, "material_fresnel_offset"), metalness = scalar(mat, "material_metalness");
            const float ambient = scalar(mat, "material_tc_ambient");
            if (!(f0 >= 0.f && f0 <= 1.f) || !(metalness >= 0.f && metalness <= 1.f) ||
                !(ambient > 0.f && ambient <= 16.f)) throw std::invalid_argument("invalid FldEnvMap lighting parameters");
            return ProbeTerrainMaterial{f0, metalness, ambient};
        };
        const auto transform = [&](uint64_t mat, std::string_view name) {
            const auto p = material_parameter(mat, name, 30, sizeof(TextureSrt));
            const auto uv = axis_aligned_texture_transform(TextureSrt{file_.u32(p), file_.f32(p + 4),
                file_.f32(p + 8), file_.f32(p + 12), file_.f32(p + 16), file_.f32(p + 20)});
            if (!uv) throw std::invalid_argument("invalid FldEnvMap UV transform");
            return *uv;
        };
        ProbeTerrainAsset proxy{};
        proxy.cliff.mesh = geometry(model, cliff_shape, true);
        proxy.grass.mesh = geometry(model, grass_shape, true);
        attach_surface_basis(proxy.cliff.mesh, cliff_shape);
        attach_surface_basis(proxy.grass.mesh, grass_shape);
        if (proxy.cliff.mesh.indices.size() != 96 || proxy.grass.mesh.indices.size() != 432 ||
            transform(cliff_mat, "tex_srt0") != std::array{1.f, 1.f, 0.f, 0.f})
            throw std::invalid_argument("unexpected FldEnvMap geometry or cliff UV transform");
        proxy.cliff.material = coefficients(cliff_mat);
        proxy.grass.material = coefficients(grass_mat);
        proxy.grass.uv_transform = {transform(grass_mat, "tex_srt0"), transform(grass_mat, "tex_srt1")};
        proxy.grass.edge_exponent = scalar(grass_mat, "const_float1");
        proxy.grass.normal_bias = scalar(grass_mat, "const_float2");
        if (!(proxy.grass.edge_exponent > 0.f && proxy.grass.edge_exponent <= 16.f) ||
            !(proxy.grass.normal_bias >= 0.f && proxy.grass.normal_bias <= 1.f))
            throw std::invalid_argument("invalid FldEnvMap grass edge parameters");
        return proxy;
    }

    void attach_surface_basis(Mesh& mesh, uint64_t shape, bool allow_float_basis = false) const {
        const auto vertex = file_.u64(shape + 16);
        const auto normals = vertex_stream(vertex, "_n0"), tangents = vertex_stream(vertex, "_t0");
        const bool packed = normals.format == VertexFormat::snorm10x3 && tangents.format == VertexFormat::snorm8x4;
        const bool floating = allow_float_basis && normals.format == VertexFormat::float3 && tangents.format == VertexFormat::float4;
        if ((!packed && !floating) ||
            normals.count != mesh.positions.size() || tangents.count != mesh.positions.size())
            throw std::invalid_argument("unsupported BFRES surface basis");
        auto surface_normals = attributes<3>(normals);
        auto surface_tangents = attributes<4>(tangents);
        mesh.surface_normals = std::move(surface_normals);
        mesh.surface_tangents = std::move(surface_tangents);
    }

    std::string_view sign_albedo(uint64_t model, uint32_t ordinal) const {
        if (ordinal >= file_.u16(model + 106)) return {};
        const auto shape = file_.u64(model + 40) + uint64_t{ordinal} * 96;
        file_.bytes(shape, 96);
        if (!file_.is(shape, "FSHP")) return {};
        const auto material = material_record(model, shape);
        if (!material) return {};
        const auto refs = surface_textures({shape, *material, {}});
        std::string_view selected;
        for (const auto ref : refs) {
            if (!localized_albedo(ref)) continue;
            if (!selected.empty()) return {};
            selected = ref;
        }
        return selected;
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

    bool legacy_tool_part(const ModelSection& section) const {
        return file_.u8(section.shape + 91) == 1 && section.color == std::string(section.material) + "_Alb" &&
               (section.material == "mTool" || section.material == "mMain" || section.material == "mReBody") &&
               !section.alpha_cutoff && !section.alpha_blend && section.opacity.empty();
    }

    std::optional<uint16_t> rigid_attachment(uint64_t shape) const {
        return file_.u8(shape + 90) ? std::nullopt : std::optional{file_.u16(shape + 84)};
    }

    uint16_t attachment_bone(uint64_t shape) const { return file_.u16(shape + 84); }

    std::optional<ActorPart> actor_part(uint64_t model, uint32_t ordinal, ActorAssetKind kind, bool special) const {
        const auto count = file_.u16(model + 106);
        const auto shapes = file_.u64(model + 40);
        file_.bytes(shapes, uint64_t{count} * 96);
        if (ordinal >= count) return std::nullopt;
        const auto shape = shapes + uint64_t{ordinal} * 96;
        if (!file_.is(shape, "FSHP") || !file_.u8(shape + 91)) return std::nullopt;
        const auto material_record_id = material_record(model, shape);
        if (!material_record_id) return std::nullopt;
        const auto material = *material_record_id;
        const auto name = file_.name(file_.u64(material + 8));
        if (name == "mOutside" || name == "mShadow" || name == "mWinterSnow" ||
            (name == "mCapVis" && kind != ActorAssetKind::body))
            return std::nullopt;
        const auto mode = render_string(material, "gsys_render_state_mode");
        const auto blend = mode == "translucent" ? alpha_faces(material) : BlendFaces::none;
        if (mode != "opaque" && mode != "mask" && blend == BlendFaces::none) return std::nullopt;
        if (blend != BlendFaces::none && blend != BlendFaces::front && !special) return std::nullopt;

        const auto count_textures = file_.u8(material + 157);
        const auto textures = file_.u64(material + 48);
        file_.bytes(textures, uint64_t{count_textures} * 8);
        std::string_view color, opacity;
        for (uint64_t i = 0; i < count_textures; ++i) {
            const auto ref = file_.name(file_.u64(textures + i * 8));
            if (color.empty() && numbered_texture(ref, "_Alb")) color = ref;
            if (opacity.empty() && numbered_texture(ref, "_OP")) opacity = ref;
        }
        if (color.empty()) return std::nullopt;
        if (name == "mCapVis") {
            const auto assignment = file_.u64(material + 32);
            if (mode != "opaque" || !opacity.empty() || !file_.u8(shape + 90) || !assignment ||
                file_.name(file_.u64(assignment)) != "Park_UBER" ||
                file_.name(file_.u64(assignment + 8)) != "park_uber" ||
                sampler_texture(material, assignment, "_a0") != color) return std::nullopt;
            constexpr std::pair<std::string_view, std::string_view> state[]{
                {"gsys_render_state_display_face", "front"}, {"gsys_render_state_blend_mode", "none"},
                {"gsys_depth_test_enable", "true"}, {"gsys_depth_test_write", "true"},
                {"gsys_depth_test_func", "lequal"}, {"gsys_alpha_test_enable", "false"},
            };
            if (!std::ranges::all_of(state, [&](const auto& entry) {
                    return render_string(material, entry.first) == entry.second;
                }) || shader_option(assignment, "material_alpha") != "0" ||
                shader_option(assignment, "enable_skin") != "1" ||
                shader_option(assignment, "albed_texcoord") != "0") return std::nullopt;
        }
        std::optional<SoftDepthMaterial> soft_depth;
        if (blend != BlendFaces::none && opacity.empty()) {
            const auto assignment = file_.u64(material + 32);
            if (!special || !assignment || shader_option(assignment, "material_alpha") != "1000" ||
                shader_option(assignment, "material_alpha_channel") != "3") return std::nullopt;
            const auto model_name = file_.name(file_.u64(model + 8));
            if ((model_name == "NpcSpGstB" && name == "mBody" && blend == BlendFaces::front) ||
                (model_name == "NpcSpBoc" && name == "mSoftmesh" && blend == BlendFaces::back))
                soft_depth = actor_soft_depth(material, assignment, color);
            if (!soft_depth && (blend != BlendFaces::back || name != "mSoftmesh" || count_textures != 1))
                return std::nullopt;
        }
        std::optional<float> cutoff;
        bool mix_alpha = false;
        if (mode == "mask") {
            const auto value = render_value(material, "gsys_alpha_test_value", 1);
            if (!value || render_string(material, "gsys_alpha_test_func") != "gequal")
                return std::nullopt;
            cutoff = file_.f32(*value);
            if (!std::isfinite(*cutoff) || *cutoff < 0 || *cutoff > 1) return std::nullopt;
            if (opacity.empty()) {
                mix_alpha = special && actor_mix_alpha(material, name, color, *cutoff);
                if (!mix_alpha) return std::nullopt;
            }
        }
        return ActorPart{shape, name, color, opacity, mode, cutoff, blend, mix_alpha, soft_depth};
    }

    bool single_mesh(const ModelSection& part) const { return file_.u8(part.shape + 91) == 1; }

    bool actor_albedo_sampler(uint64_t model, const ActorPart& part) const {
        const auto material = material_record(model, part.shape);
        if (!material || part.mode != "opaque" || !part.opacity.empty()) return false;
        const auto assignment = file_.u64(*material + 32);
        if (!assignment || shader_option(assignment, "albed_texcoord") != "0" ||
            shader_option(assignment, "tex_coord0_uv") != "0" || shader_option(assignment, "tex_coord0_calc") != "0" ||
            shader_option(assignment, "tex_coord0_mtx") != "0" ||
            !linear_anisotropic_sampler(*material, assignment, "_a0", part.color, SamplerAddress::clamp, true))
            return false;
        const auto offset = material_parameter(*material, "tex_srt0", 30, sizeof(TextureSrt));
        const TextureSrt srt{file_.u32(offset), file_.f32(offset + 4), file_.f32(offset + 8),
                             file_.f32(offset + 12), file_.f32(offset + 16), file_.f32(offset + 20)};
        return axis_aligned_texture_transform(srt) == std::array{1.f, 1.f, 0.f, 0.f};
    }

    bool tinted_headwear(uint64_t model, const ModelSection& part) const {
        const auto material = material_record(model, part.shape);
        if (!material) return false;
        const auto assignment = file_.u64(*material + 32);
        return sampler_texture(*material, assignment, "_a0") == part.color &&
               part.color == std::string(part.material) + "_AlbGry" &&
               shader_option(assignment, "material_diffuse_color") == "201" &&
               shader_option(assignment, "albed_texcoord") == "0";
    }

    bool display_material(uint64_t model, const ModelSection& part, std::string_view color,
                          std::string_view opacity, bool embedded_alpha) const {
        const auto material = material_record(model, part.shape);
        if (!material) return false;
        const auto assignment = file_.u64(*material + 32);
        return assignment && part.color == color && part.opacity == opacity &&
               sampler_texture(*material, assignment, "_a0") == color &&
               shader_option(assignment, "albed_texcoord") == "0" &&
               shader_option(assignment, "tex_coord0_uv") == "0" &&
               (opacity.empty() || sampler_texture(*material, assignment, "_op0") == opacity) &&
               (!embedded_alpha || uses_albedo_alpha(*material, assignment));
    }

    bool field_albedo_sampler(uint64_t model, uint64_t shape, std::string_view color) const {
        const auto material = material_record(model, shape);
        if (!material || color.empty()) return false;
        const auto assignment = file_.u64(*material + 32);
        constexpr std::pair<std::string_view, std::string_view> state[]{
            {"gsys_render_state_mode", "opaque"}, {"gsys_render_state_display_face", "front"},
            {"gsys_render_state_blend_mode", "none"}, {"gsys_alpha_test_enable", "false"},
        };
        constexpr std::pair<std::string_view, std::string_view> options[]{
            {"material_diffuse_color", "0"}, {"albed_texcoord", "0"}, {"tex_coord0_uv", "0"},
            {"tex_coord0_mtx", "0"}, {"tex_coord0_calc", "0"}, {"enable_tex_coord0_parallax", "0"},
        };
        if (!assignment || file_.name(file_.u64(assignment)) != "Park_UBER" ||
            !std::ranges::all_of(state, [&](const auto& pair) { return render_string(*material, pair.first) == pair.second; }) ||
            !std::ranges::all_of(options, [&](const auto& pair) { return shader_option(assignment, pair.first) == pair.second; }) ||
            !linear_anisotropic_sampler(*material, assignment, "_a0", color, SamplerAddress::repeat, true))
            return false;
        try {
            const auto p = material_parameter(*material, "tex_srt0", 30, sizeof(TextureSrt));
            return axis_aligned_texture_transform(TextureSrt{file_.u32(p), file_.f32(p + 4), file_.f32(p + 8),
                file_.f32(p + 12), file_.f32(p + 16), file_.f32(p + 20)}) == std::array{1.f, 1.f, 0.f, 0.f};
        } catch (const std::invalid_argument&) {
            return false;
        }
    }

    bool clothing_display_separate_opacity(uint64_t model, const ModelSection& part) const {
        if (!part.alpha_cutoff || part.alpha_blend || part.opacity.empty()) return false;
        const auto material = material_record(model, part.shape);
        if (!material) return false;
        const auto assignment = file_.u64(*material + 32);
        constexpr std::pair<std::string_view, std::string_view> options[]{
            {"material_diffuse_color", "0"}, {"material_alpha", "10"}, {"material_alpha_channel", "3"},
            {"opacity_texcoord", "0"}, {"tex_coord0_mtx", "0"}, {"tex_coord0_calc", "0"},
            {"enable_tex_coord0_parallax", "0"},
        };
        return assignment && file_.name(file_.u64(assignment)) == "Park_UBER" &&
            std::ranges::all_of(options, [&](const auto& choice) {
                return shader_option(assignment, choice.first) == choice.second;
            });
    }

    bool clothing_display_mip_sampler(uint64_t model, const ModelSection& part, bool socks) const {
        const auto material = material_record(model, part.shape);
        if (!material || !part.opacity.empty()) return false;
        const auto assignment = file_.u64(*material + 32);
        if (!assignment || file_.name(file_.u64(assignment)) != "Park_UBER" ||
            shader_option(assignment, "tex_coord0_mtx") != "0" ||
            shader_option(assignment, "tex_coord0_calc") != "0" ||
            shader_option(assignment, "enable_tex_coord0_parallax") != "0" ||
            !linear_anisotropic_sampler(*material, assignment, "_a0", part.color,
                socks ? SamplerAddress::repeat : SamplerAddress::clamp, true, std::nullopt, socks ? 3.f : 13.f))
            return false;
        try {
            const auto p = material_parameter(*material, "tex_srt0", 30, sizeof(TextureSrt));
            return axis_aligned_texture_transform(TextureSrt{file_.u32(p), file_.f32(p + 4), file_.f32(p + 8),
                file_.f32(p + 12), file_.f32(p + 16), file_.f32(p + 20)}) == std::array{1.f, 1.f, 0.f, 0.f};
        } catch (const std::invalid_argument&) {
            return false;
        }
    }

    std::optional<ModelSection> garment_section(uint64_t model, std::string_view material_name, bool design) const {
        const auto count = file_.u16(model + 106);
        const auto shapes = file_.u64(model + 40);
        file_.bytes(shapes, uint64_t{count} * 96);
        std::optional<ModelSection> result;
        for (uint64_t i = 0; i < count; ++i) {
            const auto shape = shapes + i * 96;
            if (!file_.is(shape, "FSHP")) return std::nullopt;
            const auto material = material_record(model, shape);
            if (!material) return std::nullopt;
            if (file_.name(file_.u64(*material + 8)) != material_name) continue;
            if (result || file_.u8(shape + 91) != 1 || !file_.u8(shape + 90)) return std::nullopt;
            result = section(model, shape, true);
            if (!result || result->name.empty() || !masked_garment_material(*material, *result, design))
                return std::nullopt;
        }
        return result;
    }

private:
    bool shadow_only_material(uint64_t material) const {
        return render_string(material, "gsys_dynamic_depth_shadow_only") == "1" ||
               render_string(material, "gsys_static_depth_shadow_only") == "1";
    }

    DirectionalShadowUse directional_shadow_use(uint64_t model, uint64_t material) const {
        try {
            // A single native map contains both authored caster modes. Missing
            // render info leaves a mesh eligible as in earlier imports.
            if (render_string(material, "gsys_dynamic_depth_shadow") != "0" ||
                render_string(material, "gsys_static_depth_shadow") != "0") return DirectionalShadowUse::caster;

            // Continue using display geometry for models that supply a separate
            // shadow shape until the native scene can submit that shape.
            const auto shapes = file_.u64(model + 40);
            const auto count = file_.u16(model + 106);
            file_.bytes(shapes, uint64_t{count} * 96);
            for (uint64_t i = 0; i < count; ++i) {
                const auto sibling = material_record(model, shapes + i * 96);
                if (sibling && shadow_only_material(*sibling)) return DirectionalShadowUse::display_fallback;
            }
            return DirectionalShadowUse::none;
        } catch (const std::invalid_argument&) {
            return DirectionalShadowUse::caster;
        }
    }

    std::optional<uint64_t> material_record(uint64_t model, uint64_t shape) const {
        const auto id = file_.u16(shape + 82), count = file_.u16(model + 108);
        const auto table = file_.u64(model + 56);
        file_.bytes(table, uint64_t{count} * 168);
        if (id >= count) return std::nullopt;
        const auto material = table + uint64_t{id} * 168;
        return file_.is(material, "FMAT") ? std::optional{material} : std::nullopt;
    }

    // A missing result requires the general decoder. An empty section is
    // filtered by both the native and the reference paths.
    std::optional<ModelSection> section(uint64_t model, uint64_t shape, bool animated,
                                        SectionUse use = SectionUse::standard, std::string_view albedo = {},
                                        std::string_view embedded_alpha = {}, bool include_snow = false) const {
        if (!file_.is(shape, "FSHP")) return std::nullopt;
        if ((!animated && (file_.u16(shape + 84) || file_.u8(shape + 90))) || !file_.u8(shape + 91))
            return ModelSection{};
        const auto mesh = file_.u64(shape + 24);
        file_.bytes(mesh, 56);
        if (!file_.u32(mesh + 44)) return ModelSection{};
        const auto entry = material_record(model, shape);
        if (!entry) return std::nullopt;
        const auto material = *entry;
        const auto material_name = file_.name(file_.u64(material + 8));
        if (material_name == "mShadow" || material_name == "mOutside" || material_name == "mDummyCeling")
            return ModelSection{};
        const bool field = use == SectionUse::field || use == SectionUse::facility;
        if (field && material_name == "mWinterSnow") {
            if (!include_snow) return ModelSection{};
            return ModelSection{.shape = shape, .name = file_.name(file_.u64(shape + 8)), .material = material_name};
        }
        if (field && (material_name == "mDummy" || material_name == "mCapVis"))
            return ModelSection{};
        if (use == SectionUse::facility && render_string(material, "gsys_cube_map_only") == "1")
            return ModelSection{};
        const auto assignment = file_.u64(material + 32);
        file_.bytes(assignment, 64);
        if (!assignment || !file_.u64(assignment + 40) || !file_.u64(assignment + 56)) return ModelSection{};
        const auto mode = render_string(material, "gsys_render_state_mode");
        if (use == SectionUse::aquarium && mode == "custom" && aquarium_water(model, shape))
            return ModelSection{.shape = shape, .name = file_.name(file_.u64(shape + 8)), .material = material_name};
        if (use == SectionUse::furniture && mode == "custom" && furnishing_water(model, shape))
            return ModelSection{.shape = shape, .name = file_.name(file_.u64(shape + 8)), .material = material_name};
        const bool blend = mode == "translucent" && alpha_faces(material) == BlendFaces::front;
        if (mode != "opaque" && mode != "mask" && !blend) return std::nullopt;
        const bool authored_front = render_string(material, "gsys_render_state_display_face") == "front";
        const auto model_name = file_.name(file_.u64(model + 8));
        const bool bulletin_bird = use == SectionUse::field && bulletin_bird_model(model_name);
        const bool christmas_ribbon = use == SectionUse::field && model_name == "EvtobjChristmasGarland" &&
                                      material_name == "mEvtobjChristmasKazari";
        const bool snowball = use == SectionUse::field && snowball_field_model(model_name);
        const bool enclosure = use == SectionUse::aquarium || use == SectionUse::insect_cage;
        const bool museum_room = use == SectionUse::facility && !museum_rooms::archive(model_name).empty();
        if (museum_room && material_name == "mGrass") {
            const auto shape_name = file_.name(file_.u64(shape + 8));
            if ((model_name == "IdrMuseumInsect_0" && (shape_name == "Cliff2__mGrass" || shape_name == "Road15__mGrass")) ||
                (model_name == "IdrMuseumInsect0DV01" &&
                 (shape_name == "CliffWaterFall24__mGrass" || shape_name == "GrassT_10__mGrass")))
                return ModelSection{.shape = shape, .name = shape_name, .material = material_name, .park_grass = true};
        }
        const bool door_decoration = use == SectionUse::furniture && model_name.starts_with("FtrDoorOrnament") &&
            file_.name(file_.u64(assignment)) == "Park_UBER" &&
            render_string(material, "gsys_depth_test_func") == "lequal" &&
            render_string(material, "gsys_depth_test_write") == "true";
        const bool front_only = authored_front && (mode == "mask" ||
            (mode == "opaque" && (bulletin_bird || enclosure || museum_room || christmas_ribbon || snowball || door_decoration ||
             (file_.name(file_.u64(assignment)) == "Park_UBER" && shader_alias(assignment, "_a0") == "_albgry0"))));
        const auto texture_count = file_.u8(material + 157);
        const auto textures = file_.u64(material + 48);
        file_.bytes(textures, uint64_t{texture_count} * 8);
        std::string_view color, opacity;
        if (const auto* animated = animated_texture_profile(model_name);
            (use == SectionUse::furniture || field) && animated && !animated->emission() &&
            material_name == animated->material && shape_name(shape) == animated->section &&
            park_shader_fingerprint(assignment) == animated->shader)
            color = sampler_texture(material, assignment, "_a0", SamplerAddress::clamp);
        for (uint64_t i = 0; i < texture_count; ++i) {
            const auto ref = file_.name(file_.u64(textures + i * 8));
            if (opacity.empty() && ref.ends_with("_OP")) opacity = ref;
            if (color.empty() && (ref.ends_with("_Alb") || ref.ends_with("_AlbGry") || ref == albedo ||
                (bulletin_bird && numbered_texture(ref, "_Alb")))) color = ref;
        }
        if (opacity.empty() && (mode == "mask" || blend)) {
            const auto bound = sampler_texture(material, assignment, "_op0");
            if (bound.ends_with("_Op")) opacity = bound;
        }
        std::optional<std::array<float, 3>> tint;
        if (color.empty()) {
            if (use == SectionUse::furniture && mode == "opaque" && opacity.empty() &&
                furnishing_gradient_material(material, assignment))
                return ModelSection{.shape = shape, .name = shape_name(shape), .material = material_name,
                                    .front_faces_only = true};
            if (!blend || opacity.empty()) return std::nullopt;
            tint = constant_tint(material, assignment);
            if (!tint) return std::nullopt;
        }
        std::optional<float> cutoff;
        bool embedded_albedo_alpha = false;
        if (mode == "mask") {
            const auto value = render_value(material, "gsys_alpha_test_value", 1);
            embedded_albedo_alpha = opacity.empty() && use == SectionUse::furniture &&
                furniture_albedo_cutout(material, assignment, color);
            if (!value || (opacity.empty() && !embedded_albedo_alpha && (embedded_alpha.empty() || color != embedded_alpha)) ||
                render_string(material, "gsys_alpha_test_func") != "gequal")
                return std::nullopt;
            cutoff = file_.f32(*value);
            if (!std::isfinite(*cutoff) || *cutoff < 0 || *cutoff > 1) return std::nullopt;
        } else if (front_only) {
            cutoff = 0.0f;
        } else if (!field && !opacity.empty() && !blend) {
            cutoff = 0.5f;
        }
        ModelSection result{shape, file_.name(file_.u64(shape + 8)), material_name, color, opacity,
                            cutoff, tint, front_only, blend};
        result.embedded_albedo_alpha = embedded_albedo_alpha;
        const bool festive = model_name == "EvtobjChristmasDecorations" || model_name == "EvtobjChristmasGarland" ||
                             model_name.starts_with("FtrDoorOrnament");
        if (festive && mode == "mask" && !color.empty() && !opacity.empty())
            result.anisotropic_cutout = repeat_anisotropic_sampler(material, assignment, "_a0", color) &&
                                        repeat_anisotropic_sampler(material, assignment, "_op0", opacity);
        return result;
    }

    BlendFaces alpha_faces(uint64_t material, bool depth_write = false) const {
        constexpr std::pair<std::string_view, std::string_view> state[]{
            {"gsys_render_state_blend_mode", "color"},
            {"gsys_depth_test_enable", "true"}, {"gsys_depth_test_func", "lequal"},
            {"gsys_alpha_test_enable", "false"},
            {"gsys_color_blend_rgb_op", "add"}, {"gsys_color_blend_rgb_src_func", "src_alpha"},
            {"gsys_color_blend_rgb_dst_func", "one_minus_src_alpha"}, {"gsys_color_blend_alpha_op", "add"},
            {"gsys_color_blend_alpha_src_func", "one"}, {"gsys_color_blend_alpha_dst_func", "zero"},
        };
        if (render_string(material, "gsys_depth_test_write") != (depth_write ? "true" : "false") ||
            !std::ranges::all_of(state, [&](const auto& field) {
            return render_string(material, field.first) == field.second;
        })) return BlendFaces::none;
        const auto faces = render_string(material, "gsys_render_state_display_face");
        if (faces == "front") return BlendFaces::front;
        if (faces == "back") return BlendFaces::back;
        if (faces == "both") return BlendFaces::both;
        return BlendFaces::none;
    }

    std::optional<uint64_t> dictionary_index(uint64_t dictionary, std::string_view key) const {
        file_.bytes(dictionary, 24);
        const auto count = file_.u32(dictionary + 4);
        file_.bytes(dictionary, 24 + uint64_t{count} * 16);
        for (uint64_t i = 0; i < count; ++i)
            if (file_.name(file_.u64(dictionary + 32 + i * 16)) == key) return i;
        return std::nullopt;
    }

    std::string_view shader_entry(uint64_t table, uint64_t dictionary, std::string_view key) const {
        const auto index = dictionary_index(dictionary, key);
        if (!index) return {};
        file_.bytes(table, (*index + 1) * 8);
        return file_.name(file_.u64(table + *index * 8));
    }

    std::string_view shader_alias(uint64_t assignment, std::string_view key) const {
        return shader_entry(file_.u64(assignment + 32), file_.u64(assignment + 40), key);
    }

    std::string_view shader_option(uint64_t assignment, std::string_view key) const {
        return shader_entry(file_.u64(assignment + 48), file_.u64(assignment + 56), key);
    }

    uint64_t park_shader_fingerprint(uint64_t assignment, uint32_t option_count = 379) const {
        const auto table = file_.u64(assignment + 48), dictionary = file_.u64(assignment + 56);
        if (!table || !dictionary || file_.u32(dictionary + 4) != option_count) return 0;
        std::vector<uint8_t> options;
        options.reserve(9588);
        for (uint64_t i = 0; i < option_count; ++i) {
            for (const auto text : {file_.name(file_.u64(dictionary + 32 + i * 16)), file_.name(file_.u64(table + i * 8))}) {
                options.insert(options.end(), text.begin(), text.end());
                options.push_back(0);
            }
        }
        return texture_fingerprint(options);
    }

    bool park_opaque_shader_options(uint64_t fingerprint, ParkOpaqueProfile profile) const {
        // Park_UBER_All maps these 3.0.3 FMAT choices to bc449fbb2be39f27
        // (Resident Services wall), a30679e7f8e12246 (opaque exterior) and
        // 364a1f65925a1ce3 (plaza paving) and 9a9f1ce023c5b9cd (opaque furniture).
        switch (profile) {
        case ParkOpaqueProfile::facade: return fingerprint == 0xf9913864d9db7fc5ull;
        // bc449fbb2be39f27 is a30679e7f8e12246 plus emission (tcb_E times material_emission_intensity); exterior
        // sections take it only when that intensity is zero, which park_opaque_surface checks.
        case ParkOpaqueProfile::exterior:
            return fingerprint == 0x5d229200df881600ull || fingerprint == park_opaque_emissive ||
                   fingerprint == park_opaque_tinted || fingerprint == park_opaque_vertex_tinted ||
                   fingerprint == park_opaque_lobby;
        case ParkOpaqueProfile::plaza: return fingerprint == 0xfc4f711b64b15c0bull;
        case ParkOpaqueProfile::furniture:
            return fingerprint == 0x0aa885c8d4328133ull || fingerprint == park_opaque_furniture_emissive;
        case ParkOpaqueProfile::equipment: return fingerprint == park_opaque_tool || fingerprint == park_opaque_wearable;
        }
        return false;
    }

    std::optional<ParkEquipmentMaterial> park_equipment_controls(uint64_t material, ParkEquipmentProfile profile) const {
        const auto scalar = [&](std::string_view key) { return file_.f32(material_parameter(material, key, 12, 4)); };
        if (scalar("const_float7") != 1.f) return std::nullopt;
        ParkEquipmentMaterial controls{profile};
        if (profile == ParkEquipmentProfile::opaque_tool) return controls;

        controls.edge_width = scalar("material_edge_width");
        controls.edge_coordinate_brightness = scalar("material_edge_lgiht_coordinate_color_brightness");
        controls.edge_specular_width = scalar("material_edge_light_specular_width");
        controls.edge_specular_intensity = scalar("material_edge_light_specular_instensity");
        if (!(controls.edge_width > 0.f) || !(controls.edge_specular_width > 0.f) ||
            !std::ranges::all_of(std::array{controls.edge_width, controls.edge_coordinate_brightness,
                                           controls.edge_specular_width, controls.edge_specular_intensity},
                                 [](float value) { return std::isfinite(value) && value >= 0.f; }))
            return std::nullopt;
        return controls;
    }

    std::string_view sampler_texture(uint64_t material, uint64_t assignment, std::string_view role,
                                     SamplerAddress address = SamplerAddress::unchecked,
                                     std::optional<SamplerAddress> address_v = std::nullopt) const {
        const auto alias = shader_alias(assignment, role);
        const auto dictionary = file_.u64(material + 72);
        if (alias.empty() || !dictionary) return {};
        const auto count = file_.u8(material + 157);
        if (file_.u32(dictionary + 4) != count) return {};
        const auto index = dictionary_index(dictionary, alias);
        if (!index) return {};
        if (address != SamplerAddress::unchecked) {
            const auto samplers = file_.u64(material + 64);
            const auto mode = static_cast<uint8_t>(address);
            const auto mode_v = static_cast<uint8_t>(address_v.value_or(address));
            if (!samplers || file_.u8(samplers + *index * 32) != mode || file_.u8(samplers + *index * 32 + 1) != mode_v)
                return {};
        }
        const auto textures = file_.u64(material + 48);
        file_.bytes(textures, uint64_t{count} * 8);
        return file_.name(file_.u64(textures + *index * 8));
    }

    bool repeat_anisotropic_sampler(uint64_t material, uint64_t assignment, std::string_view role,
                                    std::string_view texture) const {
        return linear_anisotropic_sampler(material, assignment, role, texture, SamplerAddress::repeat);
    }

    bool linear_anisotropic_sampler(uint64_t material, uint64_t assignment, std::string_view role,
                                    std::string_view texture, SamplerAddress address, bool strict = false,
                                    std::optional<SamplerAddress> address_v = std::nullopt, float max_lod = 13.f) const {
        if (sampler_texture(material, assignment, role, address, address_v) != texture) return false;
        const auto samplers = file_.u64(material + 64);
        const auto index = dictionary_index(file_.u64(material + 72), shader_alias(assignment, role));
        if (!index) return false;
        const auto sampler = samplers + *index * 32;
        // The packed filter state selects linear magnification, minification and mip interpolation.
        if (strict && (file_.u8(sampler + 2) != 2 || file_.u8(sampler + 3) || file_.u8(sampler + 4) ||
                       file_.f32(sampler + 12) != max_lod)) return false;
        return file_.u8(sampler + 5) == 4 && file_.u16(sampler + 6) == 0x6a &&
               file_.f32(sampler + 8) == 0.0f && file_.f32(sampler + 12) >= max_lod &&
               file_.f32(sampler + 16) == 0.0f;
    }

    bool resident_face_surface(uint64_t material, std::string_view name) const {
        if (name != "mEye" && name != "mMouth") return false;
        constexpr std::pair<std::string_view, std::string_view> state[]{
            {"gsys_render_state_mode", "opaque"}, {"gsys_render_state_display_face", "front"},
            {"gsys_render_state_blend_mode", "none"}, {"gsys_depth_test_enable", "true"},
            {"gsys_depth_test_write", "true"}, {"gsys_depth_test_func", "lequal"},
            {"gsys_alpha_test_enable", "false"},
        };
        if (!std::ranges::all_of(state, [&](const auto& key) {
                return render_string(material, key.first) == key.second;
            })) return false;
        const auto assignment = file_.u64(material + 32);
        if (!assignment || file_.name(file_.u64(assignment)) != "Park_UBER" ||
            file_.name(file_.u64(assignment + 8)) != "park_uber") return false;
        constexpr std::pair<std::string_view, std::string_view> options[]{
            {"material_diffuse_color", "0"}, {"material_alpha", "0"}, {"material_select_normal", "1"},
            {"enable_normal_map", "1"}, {"gsys_normalmap_BC1", "0"}, {"enable_normal_both", "0"},
            {"enable_normal_map2", "0"}, {"enable_normal_scale", "0"}, {"enable_normal_scale_mask", "0"},
            {"enable_materialblend_normal", "0"}, {"normal_texcoord", "0"}, {"albed_texcoord", "0"},
            {"spec_texcoord", "0"}, {"tex_coord0_uv", "0"}, {"tex_coord0_mtx", "0"}, {"tex_coord0_calc", "0"},
        };
        if (!std::ranges::all_of(options, [&](const auto& key) {
                return shader_option(assignment, key.first) == key.second;
            })) return false;
        const auto eye = name == "mEye";
        if (shader_option(assignment, "tev_tev0_calc_mode") != (eye ? "8" : "12") ||
            shader_option(assignment, eye ? "tev_tev2_calc_mode" : "tev_tev1_calc_mode") != "11" ||
            sampler_texture(material, assignment, "_a0", SamplerAddress::repeat) != std::string(name) + "_Alb.0" ||
            sampler_texture(material, assignment, "_n0", SamplerAddress::repeat) != std::string(name) + "_Nrm.0" ||
            sampler_texture(material, assignment, "_s0", SamplerAddress::repeat) != std::string(name) + "_Mix.0")
            return false;
        const auto offset = material_parameter(material, "tex_srt0", 30, sizeof(TextureSrt));
        const TextureSrt srt{file_.u32(offset), file_.f32(offset + 4), file_.f32(offset + 8),
                             file_.f32(offset + 12), file_.f32(offset + 16), file_.f32(offset + 20)};
        return axis_aligned_texture_transform(srt) == std::array{1.f, 1.f, 0.f, 0.f};
    }

    bool actor_mix_alpha(uint64_t material, std::string_view name, std::string_view color, float cutoff) const {
        if ((name != "mEye" && name != "mMouth") || color != std::string(name) + "_Alb.0") return false;
        constexpr std::pair<std::string_view, std::string_view> state[]{
            {"gsys_render_state_display_face", "front"}, {"gsys_render_state_blend_mode", "none"},
            {"gsys_depth_test_enable", "true"}, {"gsys_depth_test_func", "lequal"},
            {"gsys_depth_test_write", "true"}, {"gsys_alpha_test_enable", "true"},
        };
        if (!std::ranges::all_of(state, [&](const auto& entry) {
                return render_string(material, entry.first) == entry.second;
            })) return false;
        const auto assignment = file_.u64(material + 32);
        if (!assignment || file_.name(file_.u64(assignment)) != "Park_UBER" ||
            file_.name(file_.u64(assignment + 8)) != "park_uber" ||
            sampler_texture(material, assignment, "_a0", SamplerAddress::clamp) != color ||
            sampler_texture(material, assignment, "_s0", SamplerAddress::clamp) != std::string(name) + "_Mix.0" ||
            !sampler_texture(material, assignment, "_op0").empty()) return false;
        constexpr std::pair<std::string_view, std::string_view> options[]{
            {"material_diffuse_color", "0"}, {"material_alpha", "2"}, {"material_alpha_channel", "3"},
            {"albed_texcoord", "0"}, {"spec_texcoord", "0"}, {"tex_coord0_uv", "0"},
            {"tex_coord0_mtx", "0"}, {"tex_coord0_calc", "0"},
        };
        if (!std::ranges::all_of(options, [&](const auto& entry) {
                return shader_option(assignment, entry.first) == entry.second;
            })) return false;
        const auto transform = material_parameter(material, "tex_srt0", 30, sizeof(TextureSrt));
        const TextureSrt srt{file_.u32(transform), file_.f32(transform + 4), file_.f32(transform + 8),
                             file_.f32(transform + 12), file_.f32(transform + 16), file_.f32(transform + 20)};
        const auto uv = axis_aligned_texture_transform(srt);
        return uv == std::array{1.f, 1.f, 0.f, 0.f} &&
            file_.f32(material_parameter(material, "gsys_alpha_test_ref_value", 12, 4)) == cutoff &&
            file_.f32(material_parameter(material, "material_force_alpha", 12, 4)) == 1.f &&
            file_.f32(material_parameter(material, "gsys_xlu_zprepass_alpha", 15, 16)) == 1.f;
    }

    std::optional<SoftDepthMaterial> actor_soft_depth(uint64_t material, uint64_t assignment, std::string_view color) const {
        if (file_.name(file_.u64(assignment)) != "Park_UBER" ||
            file_.name(file_.u64(assignment + 8)) != "park_uber" ||
            shader_option(assignment, "enable_soft_mesh") != "1" ||
            shader_option(assignment, "material_diffuse_color") != "0" ||
            shader_option(assignment, "albed_texcoord") != "0" ||
            shader_option(assignment, "tex_coord0_uv") != "0" ||
            shader_option(assignment, "tex_coord0_mtx") != "0" ||
            shader_option(assignment, "tex_coord0_calc") != "0" ||
            sampler_texture(material, assignment, "_a0") != color) return std::nullopt;
        const auto offset = material_parameter(material, "tex_srt0", 30, sizeof(TextureSrt));
        const TextureSrt srt{file_.u32(offset), file_.f32(offset + 4), file_.f32(offset + 8),
                             file_.f32(offset + 12), file_.f32(offset + 16), file_.f32(offset + 20)};
        const auto range = file_.f32(material_parameter(material, "soft_mesh_far_range", 12, 4));
        if (axis_aligned_texture_transform(srt) != std::array{1.f, 1.f, 0.f, 0.f} ||
            !std::isfinite(range) || range <= 0.f ||
            file_.f32(material_parameter(material, "material_force_alpha", 12, 4)) != 1.f ||
            file_.f32(material_parameter(material, "gsys_xlu_zprepass_alpha", 15, 16)) != 1.f) return std::nullopt;
        return SoftDepthMaterial{range, 0.f};
    }

    bool masked_garment_material(uint64_t material, const ModelSection& part, bool design) const {
        constexpr std::pair<std::string_view, std::string_view> state[]{
            {"gsys_render_state_mode", "mask"}, {"gsys_render_state_display_face", "both"},
            {"gsys_render_state_blend_mode", "none"}, {"gsys_depth_test_enable", "true"},
            {"gsys_depth_test_func", "lequal"}, {"gsys_depth_test_write", "true"},
            {"gsys_alpha_test_enable", "true"}, {"gsys_alpha_test_func", "gequal"},
        };
        if (part.alpha_cutoff != 0.5f ||
            !std::ranges::all_of(state, [&](const auto& field) {
                return render_string(material, field.first) == field.second;
            })) return false;
        const auto assignment = file_.u64(material + 32);
        const std::string name(part.material);
        if (part.color != name + "_Alb" || part.opacity != name + "_OP" ||
            sampler_texture(material, assignment, "_a0") != part.color ||
            sampler_texture(material, assignment, "_op0") != part.opacity ||
            shader_option(assignment, "tex_coord0_uv") != "0" ||
            shader_option(assignment, "opacity_texcoord") != "0" ||
            shader_option(assignment, "albed_texcoord") != (design ? "1" : "0")) return false;
        if (!design) return true;
        if (shader_option(assignment, "tex_coord1_uv") != "0" || shader_option(assignment, "tex_coord1_mtx") != "1")
            return false;
        const auto count = file_.u16(material + 158);
        const auto parameters = file_.u64(material + 80), values = file_.u64(material + 96);
        file_.bytes(parameters, uint64_t{count} * 32);
        file_.bytes(values, 1);
        for (uint64_t i = 0; i < count; ++i) {
            const auto record = parameters + 32 * i;
            if (file_.name(file_.u64(record + 8)) != "tex_srt1") continue;
            if (file_.u8(record + 16) != 30 || file_.u8(record + 17) != 24) return false;
            const auto start = values + file_.u16(record + 18);
            file_.bytes(start, 24);
            return std::array{file_.f32(start), file_.f32(start + 4), file_.f32(start + 8),
                              file_.f32(start + 12), file_.f32(start + 16), file_.f32(start + 20)} ==
                std::array{0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f};
        }
        return false;
    }

    std::optional<std::array<float, 3>> constant_tint(uint64_t material, uint64_t assignment) const {
        if (file_.name(file_.u64(assignment)) != "Park_UBER" || shader_alias(assignment, "_op0") != "_o0")
            return std::nullopt;
        constexpr std::pair<std::string_view, std::string_view> options[]{
            {"material_diffuse_color", "100"}, {"material_alpha", "200"}, {"material_alpha_channel", "3"},
            {"opacity_texcoord", "0"}, {"tex_coord0_uv", "0"},
        };
        const auto choices = file_.u64(assignment + 48), keys = file_.u64(assignment + 56);
        if (!std::ranges::all_of(options, [&](const auto& option) {
            return shader_entry(choices, keys, option.first) == option.second;
        })) return std::nullopt;
        const auto color = material_parameter(material, "const_color0", 0x0f, 16);
        if (file_.f32(material_parameter(material, "material_force_alpha", 0x0c, 4)) != 1.0f)
            return std::nullopt;
        const std::array rgb{file_.f32(color), file_.f32(color + 4), file_.f32(color + 8)};
        if (!std::ranges::all_of(rgb, [](float value) { return std::isfinite(value) && value >= 0 && value <= 1; }))
            return std::nullopt;
        return rgb;
    }

    uint64_t material_parameter(uint64_t material, std::string_view key, uint8_t kind, uint8_t size) const {
        const auto records = file_.u64(material + 0x50), dictionary = file_.u64(material + 0x58);
        const auto data = file_.u64(material + 0x60);
        const auto index = dictionary_index(dictionary, key);
        if (!index || !records || !data) throw std::invalid_argument("missing authored material parameter");
        file_.bytes(records, (*index + 1) * 32);
        const auto entry = records + 32 * *index;
        if (file_.u8(entry + 16) != kind || file_.u8(entry + 17) != size)
            throw std::invalid_argument("invalid authored material parameter");
        const auto value = data + file_.u16(entry + 18);
        file_.bytes(value, size);
        return value;
    }

    bool uses_albedo_alpha(uint64_t material, uint64_t assignment) const {
        const auto choices = file_.u64(assignment + 48), keys = file_.u64(assignment + 56);
        return render_string(material, "gsys_render_state_mode") == "mask" &&
            render_string(material, "gsys_render_state_display_face") == "both" &&
            shader_entry(choices, keys, "material_alpha") == "0" &&
            shader_entry(choices, keys, "material_alpha_channel") == "3";
    }

    bool furniture_albedo_cutout(uint64_t material, uint64_t assignment, std::string_view color) const {
        if (color.empty() || file_.name(file_.u64(assignment)) != "Park_UBER" ||
            file_.name(file_.u64(assignment + 8)) != "park_uber" ||
            !uses_albedo_alpha(material, assignment) ||
            !linear_anisotropic_sampler(material, assignment, "_a0", color, SamplerAddress::repeat, true))
            return false;
        constexpr std::pair<std::string_view, std::string_view> state[]{
            {"gsys_render_state_blend_mode", "none"}, {"gsys_alpha_test_enable", "true"},
            {"gsys_depth_test_enable", "true"}, {"gsys_depth_test_write", "true"},
            {"gsys_depth_test_func", "lequal"},
        };
        constexpr std::pair<std::string_view, std::string_view> options[]{
            {"albed_texcoord", "0"}, {"tex_coord0_uv", "0"}, {"tex_coord0_mtx", "0"},
            {"tex_coord0_calc", "0"}, {"enable_tex_coord0_parallax", "0"}, {"gsys_alpha_test_enable", "0"},
        };
        if (!std::ranges::all_of(state, [&](const auto& entry) { return render_string(material, entry.first) == entry.second; }) ||
            !std::ranges::all_of(options, [&](const auto& entry) { return shader_option(assignment, entry.first) == entry.second; }))
            return false;
        try {
            const auto srt = material_parameter(material, "tex_srt0", 30, sizeof(TextureSrt));
            const TextureSrt transform{file_.u32(srt), file_.f32(srt + 4), file_.f32(srt + 8),
                                       file_.f32(srt + 12), file_.f32(srt + 16), file_.f32(srt + 20)};
            return axis_aligned_texture_transform(transform) == std::array{1.f, 1.f, 0.f, 0.f} &&
                file_.f32(material_parameter(material, "material_force_alpha", 12, 4)) == 1.f &&
                file_.f32(material_parameter(material, "gsys_xlu_zprepass_alpha", 15, 16)) == 1.f;
        } catch (const std::invalid_argument&) {
            return false;
        }
    }

    float resident_paint_cutoff(uint64_t material) const {
        const auto assignment = file_.u64(material + 32);
        const auto textures = file_.u64(material + 48);
        if (!assignment || !textures) throw std::invalid_argument("missing authored resident face paint material");
        const auto choices = file_.u64(assignment + 48), keys = file_.u64(assignment + 56);
        if (file_.u8(material + 157) != 1 ||
            file_.name(file_.u64(textures)) != "mPaint_Alb" || !uses_albedo_alpha(material, assignment) ||
            shader_entry(choices, keys, "albed_texcoord") != "0" ||
            shader_entry(choices, keys, "tex_coord0_uv") != "0")
            throw std::invalid_argument("unsupported authored resident face paint material");
        return vertex_alpha_cutoff(material);
    }

    float vertex_alpha_cutoff(uint64_t material) const {
        const auto force = file_.f32(material_parameter(material, "material_force_alpha", 0x0c, 4));
        const auto cutoff = file_.f32(material_parameter(material, "gsys_alpha_test_ref_value", 0x0c, 4));
        const auto prepass = file_.f32(material_parameter(material, "gsys_xlu_zprepass_alpha", 0x0f, 16));
        if (!std::isfinite(force) || force <= 0 || !std::isfinite(cutoff) || cutoff <= 0 || cutoff > 1 ||
            !std::isfinite(prepass) || prepass <= 0)
            throw std::invalid_argument("invalid authored alpha cutoff");
        return cutoff;
    }

    std::string_view scalp_albedo(uint64_t material) const {
        const auto assignment = file_.u64(material + 32);
        if (!assignment || shader_option(assignment, "material_diffuse_color") != "200" ||
            shader_option(assignment, "albed_texcoord") != "0")
            throw std::invalid_argument("unsupported scalp albedo assignment");
        const auto blend = shader_option(assignment, "tev_tev0_calc_mode");
        if (blend == "7") return "mHairSkin_AlbGry";
        if (blend == "12" && shader_option(assignment, "tev_tev0_color_c_channel") == "6") return "mHairSkin_Alb";
        throw std::invalid_argument("unsupported scalp dye blend");
    }

    std::vector<float> hair_coverage(uint64_t vertex, uint32_t mask, size_t vertices) const {
        const auto stream = vertex_stream(vertex, "_c0");
        const bool bytes = stream.format == VertexFormat::unorm8x4;
        if ((!bytes && stream.format != VertexFormat::half4) || stream.count != vertices)
            throw std::invalid_argument("unsupported authored hair coverage stream");
        std::vector<float> result(stream.count);
        for (uint64_t i = 0; i < stream.count; ++i) {
            const auto offset = stream.offset + i * stream.stride;
            double sum = 0;
            for (uint32_t channel = 0; channel < 4; ++channel) {
                const double value = bytes ? file_.u8(offset + channel) : half(file_.u16(offset + 2 * channel));
                if (!bytes && (value < 0 || value > 4))
                    throw std::invalid_argument("invalid authored half-float hair coverage");
                if (mask & (1u << channel)) sum += value;
            }
            if (!bytes && sum > 4) throw std::invalid_argument("authored hair coverage exceeds the renderer range");
            result[i] = static_cast<float>(bytes ? sum / 255 : sum);
        }
        return result;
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
    VertexStream attribute_stream(uint64_t vertex, std::string_view semantic) const {
        const auto stream = vertex_stream(vertex, semantic);
        const auto format = stream.format;
        const bool position_format = format == VertexFormat::float3 || format == VertexFormat::half4;
        const bool uv_format = format == VertexFormat::half2 || format == VertexFormat::float2 ||
            format == VertexFormat::unorm8x2 || format == VertexFormat::snorm8x2 ||
            format == VertexFormat::unorm16x2 || format == VertexFormat::snorm16x2;
        if (!(Channels == 3 ? position_format : uv_format))
            throw std::invalid_argument("BFRES vertex format does not match its semantic");
        return stream;
    }

    template <size_t Channels>
    std::array<float, Channels> attribute_at(const VertexStream& stream, uint64_t offset) const {
        std::array<float, Channels> value;
        for (uint32_t channel = 0; channel < Channels; ++channel) {
            value[channel] = component(file_, stream.format, offset, channel);
            if (!std::isfinite(value[channel])) throw std::invalid_argument("nonfinite BFRES vertex");
        }
        return value;
    }

    template <size_t Channels>
    std::vector<std::array<float, Channels>> attributes(uint64_t vertex, std::string_view semantic) const {
        return attributes<Channels>(attribute_stream<Channels>(vertex, semantic));
    }

    template <size_t Channels>
    std::vector<std::array<float, Channels>> attributes(const VertexStream& stream) const {
        std::vector<std::array<float, Channels>> values(stream.count);
        auto offset = stream.offset;
        for (auto& value : values) {
            value = attribute_at<Channels>(stream, offset);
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

    std::vector<uint32_t> triangle_submesh_starts(uint64_t record) const {
        const auto encoding = file_.u32(record + 40);
        const auto index_count = file_.u32(record + 44);
        const auto count = file_.u16(record + 52);
        const auto table = file_.u64(record);
        if (file_.u32(record + 36) != 3 || encoding > 2 || !count || !table || count > index_count / 3)
            throw std::invalid_argument("invalid contiguous BFRES triangle submesh table");
        file_.bytes(table, uint64_t{count} * 8);
        const auto width = 1u << encoding;
        std::vector<uint32_t> starts;
        starts.reserve(size_t{count} + 1);
        uint32_t next = 0;
        for (uint32_t i = 0; i < count; ++i) {
            const auto row = table + uint64_t{i} * 8;
            const auto offset = file_.u32(row), length = file_.u32(row + 4);
            if (offset % width || offset / width != next || !length || length % 3 || length > index_count - next)
                throw std::invalid_argument("invalid contiguous BFRES triangle submesh span");
            starts.push_back(next);
            next += length;
        }
        if (next != index_count)
            throw std::invalid_argument("BFRES submeshes do not cover the triangle list");
        starts.push_back(next);
        return starts;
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

namespace {

Mesh leaf_particle_mesh(const ParticleFile& file, std::array<float, 3> origin = {}) {
    auto mesh = ModelFile(file.embedded_model(tree_leaf_particles::model_index, tree_leaf_particles::model_id))
        .mesh("leaf", "pPlane1__lambert1", true);
    for (auto& [x, y, z] : mesh.positions) {
        // The emitter's pivot is applied before the stock XZ to XY model rotation.
        const auto original_y = y;
        x += .5f * origin[0];
        y = z + .5f * origin[2];
        z = -original_y - .5f * origin[1];
    }
    const auto front_count = mesh.indices.size();
    mesh.indices.reserve(2 * front_count);
    for (size_t i = 0; i < front_count; i += 3) {
        const std::array back{mesh.indices[i], mesh.indices[i + 2], mesh.indices[i + 1]};
        mesh.indices.insert(mesh.indices.end(), back.begin(), back.end());
    }
    return mesh;
}

} // namespace

struct GameReactionArchive::Archive {
    explicit Archive(const std::filesystem::path& romfs) : data(load_yaz0_asset(romfs / "Effect/Park_Static.Nin_NX_NVN.szs")), file(data) {}

    const Texture& atlas(std::string_view name, bool white_mask = false) {
        const auto key = std::pair{name, white_mask};
        if (const auto image = textures.find(key); image != textures.end()) return image->second;
        const auto& source = file.texture(name);
        if (white_mask && !particle_opacity_mask(source) && !particle_gray_alpha(source))
            throw std::invalid_argument("unsupported reaction opacity mask channels");
        return textures.emplace(key, particle_image(source, white_mask)).first->second;
    }

    Scene fire_smoke_particle() {
        const auto emitters = file.emitters(fire_smoke::asset_ordinal);
        const auto emitter = std::ranges::find_if(emitters, [&](const auto& entry) {
            return file.emitter_program(entry) == fire_smoke::steady;
        });
        if (file.name(fire_smoke::asset_ordinal) != fire_smoke::asset || emitter == emitters.end())
            throw std::invalid_argument("missing original campfire smoke");
        const auto& [unused, shape, noise] = emitter->textures;
        if (unused.identifier != reaction_particles::no_binding ||
            shape.identifier != fire_smoke::shape_mask || shape.sampling != 0x0202 ||
            noise.identifier != fire_smoke::noise_mask || noise.sampling != 0x0101)
            throw std::invalid_argument("unexpected fire smoke texture bindings");
        const auto& shape_source = file.texture(shape.name);
        const auto& noise_source = file.texture(noise.name);
        if (!particle_opacity_mask(shape_source) || !particle_opacity_mask(noise_source))
            throw std::invalid_argument("unexpected fire smoke mask format");
        auto mesh = particle_quad();
        mesh.soft_depth = SoftDepthMaterial{.particle_surface = ParticleSurfaceMaterial{ParticleSurfaceMode::fire_smoke, 1, {}, file.incidence_floor(*emitter)}};
        auto scene = particle_surface(std::move(mesh), particle_mip_image(shape_source, true));
        scene.textures.push_back(particle_mip_image(noise_source, false));
        return scene;
    }

    Scene fire_ignition_particle() {
        const auto emitters = file.emitters(fire_ignition::asset_ordinal);
        if (file.name(fire_ignition::asset_ordinal) != fire_ignition::asset || emitters.empty())
            throw std::invalid_argument("missing original ignition flame");
        const auto& emitter = emitters.front();
        if (file.emitter_program(emitter) != fire_ignition::program(fire_ignition::asset_ordinal) ||
            file.emitter_model(emitter) != fire_ignition::model_id)
            throw std::invalid_argument("unexpected original ignition flame geometry binding");
        for (size_t slot = 0; slot < emitter.textures.size(); ++slot) {
            const auto& binding = emitter.textures[slot];
            if (binding.name != fire_ignition::textures[slot] || binding.identifier != fire_ignition::texture_ids[slot] ||
                binding.sampling != fire_ignition::sampling[slot])
                throw std::invalid_argument("unexpected original ignition flame texture binding");
        }
        auto mesh = ModelFile(file.embedded_model(fire_ignition::model_index, fire_ignition::model_id))
            .mesh("littlecurve02", "pasted__pCylinder1__lambert2", true);
        if (mesh.positions.size() != 28 || mesh.indices.size() != 108)
            throw std::invalid_argument("unexpected original ignition flame topology");
        auto shape = particle_mip_image(file.texture(fire_ignition::textures[0]), true);
        auto noise = decode_surface_normal(file.texture(fire_ignition::textures[1]), true);
        auto palette = particle_mip_image(file.texture(fire_ignition::textures[2]), true);
        const auto fade = file.reaction_values<1>(emitter, 0x688).front();
        const auto cutoff = file.reaction_values<1>(emitter, 0x5e8).front();
        if (!shape.srgb || !noise || !palette.srgb || !(fade > 0.f && std::isfinite(fade)) ||
            !(cutoff >= 0.f && cutoff < 1.f))
            throw std::invalid_argument("invalid original ignition flame material");
        mesh.soft_depth = SoftDepthMaterial{.fade_range = fade, .alpha_reference = cutoff,
            .particle_surface = ParticleSurfaceMaterial{ParticleSurfaceMode::fire_ignition, 1, 2}};
        mesh.casts_directional_shadow = false;
        auto scene = particle_surface(std::move(mesh), std::move(shape));
        scene.textures.push_back(std::move(*noise));
        scene.textures.push_back(std::move(palette));
        return scene;
    }

    Scene watering_spray() {
        const auto emitters = file.emitters(watering_particles::ordinal);
        if (file.name(watering_particles::ordinal) != watering_particles::name || emitters.size() != 1)
            throw std::invalid_argument("missing authored watering shower");
        const auto& emitter = emitters.front();
        const auto& [shape, unused, unused_extra] = emitter.textures;
        if (file.emitter_program(emitter) != watering_particles::program ||
            emitter.primitive != reaction_particles::no_binding || shape.identifier != watering_particles::mask ||
            shape.sampling || unused.identifier != reaction_particles::no_binding ||
            unused_extra.identifier != reaction_particles::no_binding)
            throw std::invalid_argument("unexpected authored watering shower bindings");
        const auto& source = file.texture(shape.name);
        if (!particle_opacity_mask(source)) throw std::invalid_argument("unexpected watering opacity mask format");
        const auto cutoff = file.reaction_values<1>(emitter, 0x5e8).front();
        if (!(cutoff >= 0.f && cutoff < 1.f)) throw std::invalid_argument("invalid watering shower cutoff");
        auto mesh = particle_quad();
        mesh.soft_depth = SoftDepthMaterial{.alpha_reference = cutoff,
            .particle_surface = ParticleSurfaceMaterial{ParticleSurfaceMode::water_spray, 0, {}, file.incidence_floor(emitter)}};
        mesh.rigid_wave = true;
        mesh.casts_directional_shadow = false;
        return particle_surface(std::move(mesh), particle_mip_image(source, true));
    }

    Scene watering_damp() {
        using namespace watering_particles;
        float cutoff{};
        for (const auto& [ordinal, name] : {std::pair{damp_ordinal, damp_name},
                                            std::pair{special_damp_ordinal, special_damp_name}}) {
            const auto emitters = file.emitters(ordinal);
            if (file.name(ordinal) != name || emitters.size() != 2)
                throw std::invalid_argument("missing authored watering contact");
            const auto& emitter = emitters.front();
            const auto threshold = file.reaction_values<1>(emitter, 0x5e8).front();
            if (file.emitter_program(emitter) != damp_program || file.emitter_model(emitter) != damp_model ||
                emitter.primitive != reaction_particles::no_binding ||
                !std::ranges::all_of(emitter.textures, [](const auto& texture) {
                    return texture.identifier == reaction_particles::no_binding;
                }) || !(threshold >= 0.f && threshold < 1.f) || (ordinal == special_damp_ordinal && threshold != cutoff))
                throw std::invalid_argument("unexpected authored watering contact material");
            cutoff = threshold;
        }
        auto mesh = ModelFile(file.embedded_model(damp_model_index, damp_model))
            .mesh("semicircle03", "pCube1__phong1", true);
        mesh.rigid_wave = true;
        mesh.casts_directional_shadow = false;
        mesh.soft_depth = SoftDepthMaterial{.alpha_reference = cutoff,
            .particle_surface = ParticleSurfaceMaterial{ParticleSurfaceMode::watering_damp, 0}};
        // The original pass samples depth only. The shared particle descriptor requires a neutral color slot.
        return particle_surface(std::move(mesh), Texture{1, 1, {255, 255, 255, 255}});
    }

    Scene rain_streak() {
        using namespace rain_weather;
        const auto emitters = file.emitters(ordinal);
        if (file.name(ordinal) != name || emitters.size() != 1)
            throw std::invalid_argument("missing authored outdoor rain");
        const auto& emitter = emitters.front();
        const auto& [shape, unused, extra] = emitter.textures;
        if (file.emitter_program(emitter) != program || emitter.primitive != reaction_particles::no_binding ||
            file.emitter_model(emitter) != reaction_particles::no_binding || shape.identifier != mask ||
            shape.sampling != mask_sampling || unused.identifier != reaction_particles::no_binding ||
            extra.identifier != reaction_particles::no_binding)
            throw std::invalid_argument("unexpected authored outdoor rain material");
        const auto cutoff = file.reaction_values<1>(emitter, 0x5e8).front();
        const auto& source = file.texture(shape.name);
        if (!(cutoff >= 0.f && cutoff < 1.f) || !particle_gray_alpha(source))
            throw std::invalid_argument("unexpected authored outdoor rain opacity");
        auto mesh = particle_quad();
        mesh.rigid_wave = true;
        mesh.casts_directional_shadow = false;
        mesh.soft_depth = SoftDepthMaterial{.alpha_reference = cutoff, .unlit_pigment = true, .rain_streak = true};
        return particle_surface(std::move(mesh), particle_mip_image(source, true, true));
    }

    Scene surface_splash(std::string_view name, uint32_t ordinal, size_t layer, uint32_t program) {
        const auto emitters = file.emitters(ordinal);
        if (file.name(ordinal) != name || layer >= emitters.size())
            throw std::invalid_argument("missing authored surface splash emitter");
        const auto& emitter = emitters[layer];
        const auto& [shape, unused, extra] = emitter.textures;
        const bool ring = program == watering_particles::water_ring_program;
        const auto mask = ring ? watering_particles::water_ring_mask : 0x2fee8951ull;
        if (file.emitter_program(emitter) != program || emitter.primitive != reaction_particles::no_binding ||
            file.emitter_model(emitter) != reaction_particles::no_binding || shape.identifier != mask ||
            shape.sampling != (ring ? 0 : 0x0101) || unused.identifier != reaction_particles::no_binding ||
            extra.identifier != reaction_particles::no_binding)
            throw std::invalid_argument("unexpected authored surface splash material");
        const auto cutoff = file.reaction_values<1>(emitter, 0x5e8).front();
        const auto& source = file.texture(shape.name);
        if (!(cutoff >= 0.f && cutoff < 1.f) || !(ring ? particle_gray_alpha(source) : particle_opacity_mask(source)))
            throw std::invalid_argument("unexpected authored surface splash opacity");
        auto mesh = particle_quad();
        mesh.rigid_wave = true;
        mesh.casts_directional_shadow = false;
        mesh.soft_depth = SoftDepthMaterial{.alpha_reference = cutoff, .unlit_pigment = ring, .surface_splash = true};
        return particle_surface(std::move(mesh), particle_mip_image(source, ring, true));
    }

    Scene field_burst(const field_bursts::Profile& profile) {
        const auto emitters = file.emitters(profile.ordinal);
        if (file.name(profile.ordinal) != profile.name || emitters.empty())
            throw std::invalid_argument("missing authored field contact emitter");
        const auto& emitter = emitters.front();
        const auto& [opacity, normal, extra] = emitter.textures;
        const bool mapped = profile.normal != field_bursts::no_normal;
        if (file.emitter_program(emitter) != profile.program || emitter.primitive != reaction_particles::no_binding ||
            opacity.identifier != profile.texture || opacity.sampling != profile.sampling ||
            normal.identifier != profile.normal || (mapped && normal.sampling != profile.sampling) ||
            extra.identifier != reaction_particles::no_binding)
            throw std::invalid_argument("unexpected field contact texture bindings");
        const auto& source = file.texture(opacity.name);
        if (!(mapped ? particle_gray_alpha(source) : particle_opacity_mask(source)))
            throw std::invalid_argument("invalid field contact opacity encoding");
        const auto depth = file.reaction_values<2>(emitter, 0x5f0)[1];
        const auto cutoff = file.reaction_values<1>(emitter, 0x5e8).front();
        if (!(cutoff >= 0.f && cutoff < 1.f) || !(profile.depth_fade ? depth > 0.f : depth == 0.f))
            throw std::invalid_argument("invalid field contact depth controls");
        auto mesh = particle_quad();
        mesh.soft_depth = SoftDepthMaterial{.fade_range = depth, .alpha_reference = cutoff,
            .particle_surface = ParticleSurfaceMaterial{mapped ? ParticleSurfaceMode::mapped_field_burst :
                ParticleSurfaceMode::field_burst, mapped ? 1u : 0u, {}, file.incidence_floor(emitter)}};
        mesh.rigid_wave = true;
        mesh.casts_directional_shadow = false;
        auto scene = particle_surface(std::move(mesh), particle_mip_image(source, profile.sampling == 0x0202));
        if (mapped) {
            auto bump = decode_surface_normal(file.texture(normal.name), true);
            if (!bump) throw std::invalid_argument("invalid field contact normal encoding");
            scene.textures.push_back(std::move(*bump));
        }
        return scene;
    }

    Scene shovel_dust(const shovel_contact::Effect& effect) {
        const auto emitters = file.emitters(effect.ordinal);
        if (file.name(effect.ordinal) != effect.name || emitters.empty())
            throw std::invalid_argument("missing original shovel dust emitter");
        const auto& emitter = emitters.front();
        const auto& [mask, detail, unused] = emitter.textures;
        const bool stamp = effect.secondary != reaction_particles::no_binding;
        const auto sampling = stamp ? 0x0202u : 0x0101u;
        if (file.emitter_program(emitter) != effect.program || emitter.primitive != reaction_particles::no_binding ||
            file.emitter_model(emitter) != effect.model.id ||
            mask.identifier != effect.mask || mask.sampling != sampling || detail.identifier != effect.secondary ||
            unused.identifier != reaction_particles::no_binding || (stamp && detail.sampling != sampling))
            throw std::invalid_argument("unexpected original shovel dust bindings");
        const auto& shape = file.texture(mask.name);
        const auto controls = file.reaction_values<6>(emitter, 0x5e0);
        if (!(stamp ? particle_opacity_mask(shape) : particle_gray_alpha(shape)) ||
            !(controls[2] >= 0.f && controls[2] < 1.f && controls[5] >= 0.f))
            throw std::invalid_argument("invalid shovel dust opacity or depth controls");
        const auto& model = effect.model;
        auto mesh = ModelFile(file.embedded_model(model.index, model.id)).mesh(model.name, model.shape, true, stamp);
        if (mesh.indices.size() != model.indices)
            throw std::invalid_argument("unexpected original shovel refill index count");
        const auto mode = stamp ? ParticleSurfaceMode::shovel_stamp : ParticleSurfaceMode::shovel_refill_contact;
        mesh.soft_depth = SoftDepthMaterial{.fade_range = controls[5], .alpha_reference = controls[2],
            .particle_surface = ParticleSurfaceMaterial{mode, stamp ? 1u : 0u, {}, file.incidence_floor(emitter)}};
        mesh.rigid_wave = true;
        mesh.casts_directional_shadow = false;
        auto scene = particle_surface(std::move(mesh), particle_mip_image(shape, stamp));
        if (stamp) {
            const auto& edge = file.texture(detail.name);
            if (!particle_opacity_mask(edge)) throw std::invalid_argument("invalid shovel dust secondary mask");
            scene.textures.push_back(particle_mip_image(edge, true));
        }
        return scene;
    }

    Scene shovel_opening(const native_scene::shovel_opening::Material& material) {
        using native_scene::shovel_opening::Surface;
        const auto emitters = file.emitters(material.ordinal);
        if (file.name(material.ordinal) != material.name || material.slot >= emitters.size())
            throw std::invalid_argument("missing original shovel opening emitter");
        const auto& emitter = emitters[material.slot];
        const auto& [albedo, normal, palette] = emitter.textures;
        const bool paletted = material.surface == Surface::palette_clump;
        const bool clump = paletted || material.surface == Surface::clump;
        const auto model = material.model;
        if (file.emitter_program(emitter) != material.program || emitter.primitive != reaction_particles::no_binding ||
            albedo.identifier != material.albedo || normal.identifier != material.normal || palette.identifier != material.palette ||
            albedo.sampling != 0x0101u || (clump && normal.sampling != 0x0101u) || (paletted && palette.sampling != 0x0202u) ||
            file.emitter_model(emitter) != (model ? model->id : reaction_particles::no_binding))
            throw std::invalid_argument("unexpected original shovel opening bindings");
        const auto& source = file.texture(albedo.name);
        if (!(clump ? particle_opacity_mask(source) : particle_gray_alpha(source)))
            throw std::invalid_argument("invalid shovel opening albedo encoding");
        auto mesh = model ? ModelFile(file.embedded_model(model->index, model->id))
            .mesh(model->name, model->shape, true) : particle_quad();
        if (model && mesh.indices.size() != model->indices)
            throw std::invalid_argument("unexpected original shovel opening index count");
        auto mode = ParticleSurfaceMode::field_burst;
        switch (material.surface) {
            case Surface::stamp: break;
            case Surface::dust: mode = ParticleSurfaceMode::shovel_dust; break;
            case Surface::clump: mode = ParticleSurfaceMode::shovel_clump; break;
            case Surface::palette_clump: mode = ParticleSurfaceMode::shovel_palette_clump; break;
        }
        const auto cutoff = material.surface == Surface::stamp ? file.reaction_values<1>(emitter, 0x5e8).front() : 0.f;
        if (!(cutoff >= 0.f && cutoff < 1.f)) throw std::invalid_argument("invalid shovel opening cutoff");
        mesh.soft_depth = SoftDepthMaterial{.alpha_reference = cutoff,
            .particle_surface = ParticleSurfaceMaterial{mode, clump ? 1u : 0u, paletted ? std::optional{2u} : std::nullopt,
                                                        file.incidence_floor(emitter)}};
        mesh.rigid_wave = true;
        mesh.casts_directional_shadow = false;
        auto scene = particle_surface(std::move(mesh), particle_mip_image(source, false));
        if (clump) {
            auto bump = decode_surface_normal(file.texture(normal.name), true);
            if (!bump) throw std::invalid_argument("invalid shovel opening normal encoding");
            scene.textures.push_back(std::move(*bump));
        }
        if (paletted) {
            auto lut = particle_mip_image(file.texture(palette.name), true);
            if (!lut.srgb) throw std::invalid_argument("invalid shovel opening palette encoding");
            scene.textures.push_back(std::move(lut));
        }
        return scene;
    }

    Scene flower_particle(const flower_contact::Family& family) {
        const auto emitters = file.emitters(family.first);
        if (file.name(family.first) != family.asset || emitters.size() != 1)
            throw std::invalid_argument("missing original flower contact emitter");
        const auto& emitter = emitters.front();
        const auto& [albedo, normal, palette] = emitter.textures;
        const float cutoff = file.reaction_values<1>(emitter, 0x5e8).front();
        if (file.emitter_program(emitter) != family.program || emitter.primitive != reaction_particles::no_binding ||
            file.emitter_model(emitter) != family.model ||
            albedo.identifier != family.albedo || normal.identifier != family.normal || palette.identifier != family.palette ||
            albedo.sampling != 0x0101 || normal.sampling != 0x0101 || palette.sampling != 0x0202 ||
            !(cutoff >= 0.f && cutoff < 1.f))
            throw std::invalid_argument("unexpected original flower contact material bindings");

        const auto& pigment = file.texture(albedo.name);
        auto image = particle_mip_image(pigment, false);
        auto bump = decode_surface_normal(file.texture(normal.name), true);
        auto gradient = particle_mip_image(file.texture(palette.name), true);
        if (!particle_gray_alpha(pigment) || image.srgb || !bump || !gradient.srgb)
            throw std::invalid_argument("unexpected original flower contact texture encoding");

        auto mesh = ModelFile(file.embedded_model(family.model_index, family.model))
            .mesh(family.model_name, family.shape, true);
        // Petals use both faces of the authored primitive.
        const auto front_count = mesh.indices.size();
        mesh.indices.reserve(2 * front_count);
        for (size_t i = 0; i < front_count; i += 3) {
            const std::array back{mesh.indices[i], mesh.indices[i + 2], mesh.indices[i + 1]};
            mesh.indices.insert(mesh.indices.end(), back.begin(), back.end());
        }
        mesh.soft_depth = SoftDepthMaterial{.alpha_reference = cutoff,
            .particle_surface = ParticleSurfaceMaterial{ParticleSurfaceMode::leaf_palette, 1, 2u, file.incidence_floor(emitter)}};
        mesh.casts_directional_shadow = false;
        auto scene = particle_surface(std::move(mesh), std::move(image));
        scene.textures.push_back(std::move(*bump));
        scene.textures.push_back(std::move(gradient));
        return scene;
    }

    Scene leaf_particle(const tree_leaf_particles::Effect& effect) {
        const auto emitters = file.emitters(effect.ordinal);
        if (file.name(effect.ordinal) != effect.name || emitters.size() != 1)
            throw std::invalid_argument("unexpected tree leaf emitter set");
        const auto& emitter = emitters.front();
        const auto& [albedo, normal, palette] = emitter.textures;
        const bool paletted = effect.palette != reaction_particles::no_binding;
        const std::array grid{float(effect.columns), float(effect.rows)};
        const float cutoff = file.reaction_values<1>(emitter, 0x5e8).front();
        const auto origin = file.reaction_values<3>(emitter, 0xd0);
        if (file.emitter_program(emitter) != effect.program || albedo.identifier != effect.albedo ||
            normal.identifier != effect.normal || palette.identifier != effect.palette ||
            albedo.sampling != 0x0101 || normal.sampling != 0x0101 ||
            (paletted && palette.sampling != 0x0101) ||
            file.reaction_values<2>(emitter, 0x308) != grid || file.reaction_values<2>(emitter, 0x358) != grid ||
            !(cutoff >= 0.f && cutoff < 1.f) ||
            !std::ranges::all_of(origin, [](float value) { return std::isfinite(value); }))
            throw std::invalid_argument("unexpected tree leaf material bindings");
        auto image = particle_mip_image(file.texture(albedo.name), false);
        auto normal_image = decode_surface_normal(file.texture(normal.name), true);
        if (!normal_image || image.srgb == paletted || (paletted && !particle_gray_alpha(file.texture(albedo.name))))
            throw std::invalid_argument("unexpected tree leaf image formats");
        auto mesh = leaf_particle_mesh(file, origin);
        const auto mode = paletted ? ParticleSurfaceMode::leaf_palette : ParticleSurfaceMode::leaf;
        mesh.soft_depth = SoftDepthMaterial{
            .alpha_reference = cutoff,
            .particle_surface = ParticleSurfaceMaterial{mode, 1, paletted ? std::optional<uint32_t>{2} : std::nullopt,
                                                        file.incidence_floor(emitter)},
        };
        auto scene = particle_surface(std::move(mesh), std::move(image));
        scene.textures.push_back(std::move(*normal_image));
        if (paletted) {
            auto gradient = particle_mip_image(file.texture(palette.name), false);
            if (!gradient.srgb || gradient.height != 48)
                throw std::invalid_argument("unexpected tree leaf season palette");
            scene.textures.push_back(std::move(gradient));
        }
        return scene;
    }

    Scene river_ripple(const river_ripples::Effect& effect, uint32_t layer_index) {
        const auto emitters = file.emitters(effect.ordinal);
        if (file.name(effect.ordinal) != effect.name || emitters.size() != effect.layer_count())
            throw std::invalid_argument("unexpected river ripple emitter set");
        const auto& layer = effect.layers[layer_index];
        const auto& emitter = emitters[layer_index];
        file.validate_river_ripple(emitter, layer);
        auto mesh = layer.geometry
            ? ModelFile(file.embedded_model(layer.geometry->index, layer.geometry->id))
                  .mesh(layer.geometry->model, layer.geometry->shape, true)
            : particle_quad();
        const auto origin = file.reaction_values<3>(emitter, 0xd0);
        for (auto& position : mesh.positions)
            for (size_t axis = 0; axis < position.size(); ++axis)
                position[axis] = (layer.geometry ? position[axis] : .5f * position[axis]) + .5f * origin[axis];
        // Curved ribbons can turn away from the camera. Retain their authored triangles on both sides.
        const auto index_count = mesh.indices.size();
        mesh.indices.reserve(2 * index_count);
        for (size_t i = 0; i < index_count; i += 3) {
            const std::array winding{mesh.indices[i], mesh.indices[i + 2], mesh.indices[i + 1]};
            mesh.indices.insert(mesh.indices.end(), winding.begin(), winding.end());
        }
        const auto cutoff = file.reaction_values<1>(emitter, 0x5e8).front();
        if (!(cutoff >= 0.f && cutoff < 1.f)) throw std::invalid_argument("invalid river ripple alpha cutoff");
        mesh.soft_depth = SoftDepthMaterial{
            .alpha_reference = cutoff,
            .particle_surface = ParticleSurfaceMaterial{ParticleSurfaceMode::river_ripple, 1},
        };
        auto scene = particle_surface(std::move(mesh), particle_mip_image(file.texture(emitter.textures[0].name), true));
        scene.textures.push_back(particle_mip_image(file.texture(emitter.textures[1].name), false));
        return scene;
    }

    Scene swimming_wake_asset(const swimming_wake::Effect& effect, uint32_t layer_index) {
        using namespace swimming_wake;
        const auto& layer = effect.layers[layer_index];
        const auto emitters = file.emitters(effect.ordinal);
        if (file.name(effect.ordinal) != effect.name || layer.emitter >= emitters.size())
            throw std::invalid_argument("unexpected swimming wake emitter set");
        const auto& emitter = emitters[layer.emitter];
        file.validate_swimming_wake(emitter, layer);
        if (is_depth_ring(layer.surface)) {
            const bool shore = layer.surface == Surface::shore_ring;
            const auto& noise = file.texture(emitter.textures[0].name);
            const auto& mask = file.texture(emitter.textures[1].name);
            const auto cutoff = file.reaction_values<1>(emitter, 0x5e8).front();
            if (!particle_opacity_mask(noise) || !particle_opacity_mask(mask) ||
                !(cutoff > 0.f && cutoff < 1.f) ||
                (!shore && file.reaction_values<2>(emitter, 0x100) != std::array{.03f, .03f}) ||
                (shore && file.reaction_values<2>(emitter, 0x330) != std::array{1.f, 1.5f}))
                throw std::invalid_argument("invalid underwater ring maps or cutoff");
            auto mesh = particle_quad();
            if (shore)
                mesh = ModelFile(file.embedded_model(wake_model_index, wake_model))
                           .particle_coverage_mesh("ripple01", "loftedSurface1__PrimitiveMap");
            else if (layer.surface == Surface::ring_mesh)
                mesh = ModelFile(file.embedded_model(ring_mesh_index, ring_mesh)).mesh("semicircle03", "pCube1__phong1", true);
            mesh.alpha_cutoff = cutoff;
            mesh.underwater_ring = Mesh::UnderwaterRing{1, shore};
            mesh.rigid_wave = true;
            mesh.casts_directional_shadow = false;
            auto scene = textured_surface(std::move(mesh), shore ? particle_mip_image(noise, false)
                                                                : particle_mip_image(mask, true));
            scene.textures.push_back(particle_mip_image(shore ? mask : noise, false));
            return scene;
        }
        if (layer.surface == Surface::bubble) {
            const auto& mask = file.texture(emitter.textures[0].name);
            if (!particle_opacity_mask(mask))
                throw std::invalid_argument("invalid underwater bubble opacity map");
            auto mesh = particle_quad();
            mesh.underwater_particle_ceiling = clips_at_water_surface(layer)
                ? file.reaction_values<1>(emitter, 0x680).front() : std::numeric_limits<float>::max();
            mesh.alpha_cutoff = .5f;
            mesh.rigid_wave = true;
            mesh.casts_directional_shadow = false;
            return textured_surface(std::move(mesh), particle_mip_image(mask, false));
        }
        if (is_splash(layer.surface)) {
            const bool mapped = layer.surface == Surface::sheet;
            const auto& intensity = file.texture(emitter.textures[mapped ? 2 : 0].name);
            auto mask = particle_mip_image(intensity, false);
            mask.clamp_v = true;
            const auto controls = file.reaction_values<4>(emitter, 0x5e8);
            constexpr std::array single_cell{0.f, 0.f, 1.f, 1.f};
            if (!particle_opacity_mask(intensity) || !(controls[0] >= 0.f && controls[0] < 1.f) ||
                !(controls[3] > 0.f && controls[3] <= 8.f) ||
                file.reaction_values<4>(emitter, mapped ? 0x3a0 : 0x300) != single_cell ||
                (mapped && file.reaction_values<4>(emitter, 0x350) != single_cell))
                throw std::invalid_argument("invalid swimming splash material");
            auto mesh = particle_quad();
            const auto origin = file.reaction_values<3>(emitter, 0xd0);
            for (auto& point : mesh.positions)
                for (size_t axis = 0; axis < point.size(); ++axis) point[axis] += origin[axis];
            // The original particle sheet can turn through either side of its plane.
            mesh.indices.insert(mesh.indices.end(), {0, 2, 1, 0, 3, 2});
            mesh.soft_depth = SoftDepthMaterial{
                .fade_range = controls[3], .alpha_reference = controls[0],
                .particle_surface = ParticleSurfaceMaterial{
                    mapped ? ParticleSurfaceMode::swimming_sheet : ParticleSurfaceMode::swimming_foam,
                    mapped ? 1u : 0u, mapped ? std::optional{2u} : std::nullopt, file.incidence_floor(emitter),
                },
            };
            mesh.rigid_wave = true;
            mesh.casts_directional_shadow = false;
            auto scene = particle_surface(std::move(mesh), std::move(mask));
            if (mapped) {
                auto normal = decode_surface_normal(file.texture(emitter.textures[1].name), true);
                const auto& sphere = file.texture(emitter.textures[0].name);
                if (!normal || !particle_gray_alpha(sphere))
                    throw std::invalid_argument("invalid swimming splash normal or sphere map");
                scene.textures.push_back(std::move(*normal));
                scene.textures.push_back(particle_mip_image(sphere, true));
            }
            return scene;
        }
        const bool model = layer.surface == Surface::ribbon;
        const bool droplet = layer.surface == Surface::droplet;
        auto mesh = model
            ? ModelFile(file.embedded_model(wake_model_index, wake_model))
                  .particle_coverage_mesh("ripple01", "loftedSurface1__PrimitiveMap")
            : particle_quad();
        const auto origin = file.reaction_values<3>(emitter, 0xd0);
        const auto uv_scale = file.reaction_values<2>(emitter, 0x2e0);
        for (auto& position : mesh.positions)
            for (size_t axis = 0; axis < position.size(); ++axis)
                position[axis] = (model || droplet ? position[axis] : .5f * position[axis]) + .5f * origin[axis];
        for (auto& uv : mesh.texcoords)
            for (size_t axis = 0; axis < uv.size(); ++axis)
                uv[axis] = (uv[axis] - .5f) * uv_scale[axis] + .5f;
        const auto cutoff = file.reaction_values<1>(emitter, 0x5e8).front();
        if (!(cutoff >= 0.f && cutoff < 1.f)) throw std::invalid_argument("invalid swimming wake alpha cutoff");
        mesh.soft_depth = SoftDepthMaterial{
            .alpha_reference = cutoff, .unlit_pigment = !droplet, .water_droplet = droplet,
            .furnishing_impact = droplet ? FurnishingImpact::none :
                                 model ? FurnishingImpact::wake : FurnishingImpact::wake_additive,
        };
        mesh.rigid_wave = true;
        mesh.casts_directional_shadow = false;
        return particle_surface(std::move(mesh), particle_mip_image(file.texture(emitter.textures[0].name), !model));
    }

    Scene sprite(uint32_t ordinal, uint64_t identifier) {
        if (!reaction_particles::reaction_ordinal(ordinal) || !identifier || identifier == reaction_particles::no_binding ||
            !file.name(ordinal).starts_with("Mnp_"))
            throw std::invalid_argument("invalid reaction sprite request");
        std::optional<std::array<float, 2>> origin;
        ParticleTexture binding;
        for (const auto& emitter : file.emitters(ordinal)) {
            const auto& source = emitter.textures.front();
            if (source.identifier != identifier || !file.simple_billboard(emitter)) continue;
            const auto offset = file.origin(emitter);
            if (origin && (*origin != offset || binding.sampling != source.sampling))
                throw std::invalid_argument("ambiguous reaction sprite binding");
            origin = offset;
            binding = source;
        }
        if (!origin) throw std::invalid_argument("reaction sprite does not match an authored binding");
        const auto& image = atlas(binding.name, particle_opacity_mask(file.texture(binding.name)));
        if (binding.sampling != 0x0202 && !particle_sprite_edges(image))
            throw std::invalid_argument("unsupported reaction sprite addressing at a visible edge");
        return particle_surface(particle_quad(*origin), image);
    }

    const Texture& joy_texture(const ParticleTexture& binding, uint32_t extent, uint32_t encoding, uint32_t swizzle) {
        if (const auto image = joy_textures.find(binding.name); image != joy_textures.end()) return image->second;
        const auto& source = file.texture(binding.name);
        const auto levels = source.file.u16(source.info + 0x16);
        if (source.file.u32(source.info + 0x1c) != encoding || source.file.u32(source.info + 0x58) != swizzle ||
            source.file.u32(source.info + 0x24) != extent || source.file.u32(source.info + 0x28) != extent ||
            levels != std::bit_width(extent))
            throw std::invalid_argument("unexpected Joy texture format, components or mip chain");
        auto image = particle_image(source, false);
        image.clamp = binding.sampling == 0x0202;
        for (uint32_t level = 1; level < levels; ++level)
            image.lower_mips.push_back(particle_image(source, false, level).rgba);
        return joy_textures.emplace(binding.name, std::move(image)).first->second;
    }

    Scene flower(std::span<const ParticleEmitter> emitters) {
        if (emitters.empty()) throw std::invalid_argument("missing flower reaction emitters");
        const auto primitive = emitters.front().primitive;
        if (primitive == reaction_particles::no_binding ||
            !std::ranges::all_of(emitters, [&](const auto& emitter) {
                return emitter.primitive == primitive && emitter.textures[0].name == "flower02_petal";
            }))
            throw std::invalid_argument("unexpected flower primitive or material");
        auto mesh = file.primitive(primitive);
        if (!std::ranges::all_of(mesh.positions, [](const auto& point) { return point[2] == 0; }))
            throw std::invalid_argument("expected a planar flower primitive");
        for (size_t i = 0; i < mesh.indices.size(); i += 3) {
            const auto& a = mesh.positions[mesh.indices[i]];
            const auto& b = mesh.positions[mesh.indices[i + 1]];
            const auto& c = mesh.positions[mesh.indices[i + 2]];
            if ((double(b[0]) - a[0]) * (double(c[1]) - a[1]) < (double(b[1]) - a[1]) * (double(c[0]) - a[0]))
                std::swap(mesh.indices[i + 1], mesh.indices[i + 2]);
        }
        return particle_surface(std::move(mesh), atlas("flower02_petal"));
    }

    Scene ripple(std::span<const ParticleEmitter> emitters, uint32_t material) {
        constexpr std::array<std::string_view, 2> masks{"glow03", "ring05"};
        if (emitters.size() != 6 || material >= masks.size())
            throw std::invalid_argument("unexpected ripple emitter layout");
        for (size_t i = 0; i < emitters.size(); ++i) {
            const auto& map = emitters[i].textures;
            const auto expected = i < 4 ? std::array<std::string_view, 3>{"noiz02", masks[i % 2], {}} :
                                          std::array<std::string_view, 3>{"circle07", {}, {}};
            for (size_t j = 0; j < map.size(); ++j)
                if (map[j].name != expected[j]) throw std::invalid_argument("unexpected ripple texture binding");
        }
        return particle_surface(particle_quad(), atlas(masks[material], true));
    }

    Scene joy_flower(std::span<const ParticleEmitter> emitters) {
        constexpr uint64_t primitive = 0x5f6dcea5;
        constexpr std::array bindings{
            ParticleTexture{0x46d2fa70, "flower02_petal", 0x0202},
            ParticleTexture{0x2761784f, "flower02", 0x0202},
            ParticleTexture{0x32f803e8, "flower02_alpha", 0x0202},
        };
        if (emitters.size() != 2 || !std::ranges::all_of(emitters, [&](const auto& emitter) {
                return emitter.primitive == primitive && emitter.textures == bindings && file.emitter_program(emitter) == 0x17d &&
                       file.reaction_values<1>(emitter, 0x5e8).front() == 0.f &&
                       file.reaction_values<1>(emitter, 0x5f4).front() == 1.f;
            }))
            throw std::invalid_argument("unexpected flower primitive or material");
        // This vertex program derives the four corners from its vertex index.
        auto mesh = particle_quad();
        mesh.soft_depth = SoftDepthMaterial{
            .fade_range = 1.f, .alpha_reference = 0.f, .optical_density = true,
            .particle_surface = ParticleSurfaceMaterial{ParticleSurfaceMode::layer_mix, 1, 2},
        };
        auto scene = particle_surface(std::move(mesh), joy_texture(bindings[0], 64, 0x1c06, 0x05040302));
        scene.textures.push_back(joy_texture(bindings[1], 256, 0x1c06, 0x05040302));
        scene.textures.push_back(joy_texture(bindings[2], 128, 0x1e01, 0x03020202));
        return scene;
    }

    Scene mapped_circle_sparkle(float fade_range) {
        constexpr ParticleTexture sparkle{0x6bcf3719, "circle07", 0x0202};
        auto mesh = particle_quad();
        mesh.soft_depth = SoftDepthMaterial{
            .fade_range = fade_range, .alpha_reference = 0.f, .optical_density = true,
            .particle_surface = ParticleSurfaceMaterial{ParticleSurfaceMode::optical_sprite, 0},
        };
        return particle_surface(std::move(mesh), joy_texture(sparkle, 256, 0x1d01, 0x02020202));
    }

    Scene love_sparkle(std::span<const ParticleEmitter> emitters) {
        constexpr std::array bindings{ParticleTexture{0x6bcf3719, "circle07", 0x0202},
                                      ParticleTexture{}, ParticleTexture{}};
        const auto sparkle = [&](const auto& emitter) {
            return emitter.primitive == reaction_particles::no_binding && emitter.textures == bindings &&
                   file.emitter_program(emitter) == 0x24c &&
                   file.reaction_values<2>(emitter, 0x308) == std::array{1.f, 1.f} &&
                   file.reaction_values<1>(emitter, 0x5e8).front() == 0.f &&
                   file.reaction_values<1>(emitter, 0x5f4).front() == 1.f;
        };
        if (std::ranges::count_if(emitters, sparkle) != 2)
            throw std::invalid_argument("unexpected Love sparkle material");
        return mapped_circle_sparkle(1.f);
    }

    Scene joy_ripple(std::span<const ParticleEmitter> emitters, uint32_t material) {
        constexpr ParticleTexture noise{0x2041f8bc, "noiz02", 0x0101};
        constexpr ParticleTexture sparkle{0x6bcf3719, "circle07", 0x0202};
        constexpr std::array masks{ParticleTexture{0x776da03e, "glow03", 0}, ParticleTexture{0x3a3f24bf, "ring05", 0}};
        constexpr std::array programs{0x47u, 0x46u, 0x49u, 0x46u, 0x18au, 0x18au};
        if (emitters.size() != programs.size() || material > masks.size())
            throw std::invalid_argument("unexpected ripple emitter layout");
        for (size_t i = 0; i < emitters.size(); ++i) {
            const auto& emitter = emitters[i];
            const bool is_sparkle = i >= 4;
            const auto expected = is_sparkle ? std::array{sparkle, ParticleTexture{}, ParticleTexture{}} :
                                               std::array{noise, masks[i % 2], ParticleTexture{}};
            if (emitter.primitive != reaction_particles::no_binding || file.emitter_program(emitter) != programs[i] ||
                emitter.textures != expected || file.reaction_values<1>(emitter, 0x5e8).front() != 0.f ||
                file.reaction_values<1>(emitter, 0x5f4).front() != (is_sparkle ? 0.f : 1.f))
                throw std::invalid_argument("unexpected ripple or sparkle material");
        }
        if (material == masks.size()) return mapped_circle_sparkle(0.f);
        auto mesh = particle_quad();
        mesh.soft_depth = SoftDepthMaterial{
            .fade_range = 1.f, .alpha_reference = 0.f, .optical_density = true,
            .particle_surface = ParticleSurfaceMaterial{ParticleSurfaceMode::warped_mask, 1},
        };
        auto scene = particle_surface(std::move(mesh), joy_texture(noise, 128, 0x1d01, 0x02020202));
        scene.textures.push_back(joy_texture(masks[material], material == 0 ? 128 : 256, 0x1d01, 0x02020202));
        return scene;
    }

    Scene scare_billboard(const ParticleEmitter& emitter, const reaction_particles::AuthoredBillboard& profile,
                          uint32_t material_offset) {
        using reaction_particles::ScareLayer;
        auto mesh = particle_quad();
        mesh.soft_depth = file.scare_material(emitter, profile);
        const auto& [primary, secondary, tertiary] = emitter.textures;
        const auto& image = atlas(primary.name, profile.opacity_mask);
        if (image.width != profile.width || image.height != profile.height || material_offset >= profile.material_count())
            throw std::invalid_argument("unexpected scare atlas size or phase");
        const float progress = (float(material_offset) + .5f) / profile.material_count();
        if (profile.scare == ScareLayer::aura) {
            if (secondary.sampling != 0x0202 || tertiary.sampling != 0x0101)
                throw std::invalid_argument("unexpected aura texture addressing");
            return particle_surface(std::move(mesh), particle_scare_aura(file, emitter, image,
                                      atlas(secondary.name, true), atlas(tertiary.name, true), material_offset));
        }
        const auto scale = file.reaction_values<2>(emitter, 0x2e0);
        const auto offset = file.reaction_values<2>(emitter, 0x2c8);
        for (auto& uv : mesh.texcoords) {
            uv[0] = std::fma(uv[0] - .5f, scale[0], .5f - offset[0]);
            uv[1] = std::fma(uv[1] - .5f, scale[1], .5f + offset[1]);
        }
        if (profile.scare == ScareLayer::face_strokes)
            return particle_surface(std::move(mesh), particle_forehead_strokes(file, emitter, image, progress));
        return particle_surface(std::move(mesh), image);
    }

    Scene fishing_particle(const ParticleEmitter& emitter, const reaction_particles::AuthoredBillboard& profile) {
        using reaction_particles::FishingParticle;
        const auto& [primary, secondary, tertiary] = emitter.textures;
        const auto layer = *profile.fishing;
        auto mask = atlas(primary.name, true);
        if (mask.width != profile.width || mask.height != profile.height ||
            (layer != FishingParticle::droplet && secondary.sampling != 0x0101))
            throw std::invalid_argument("unexpected fishing particle texture format");
        if (layer == FishingParticle::droplet) {
            file.billboard_atlas_grid(emitter, profile);
        } else {
            const auto& detail = atlas(secondary.name, true);
            const auto noise_scale = file.reaction_values<2>(emitter, 0x320);
            const auto primary_scale = file.reaction_values<2>(emitter, 0x2e0);
            const bool ring = layer == FishingParticle::ring;
            const float threshold = file.reaction_values<1>(emitter, 0x9fc).front();
            if (!(threshold >= 0.f && threshold < 1.f) ||
                (ring && std::ranges::any_of(noise_scale, [](float value) { return !(value > 0.f && value <= 8.f); })) ||
                std::ranges::any_of(primary_scale, [](float value) { return !(value > 0.f && value <= 2.f); }))
                throw std::invalid_argument("unexpected authored fishing texture controls");
            const auto& shape = atlas(primary.name, true);
            for (uint32_t y = 0; y < mask.height; ++y) {
                for (uint32_t x = 0; x < mask.width; ++x) {
                    const float u = (float(x) + .5f) / mask.width - .5f;
                    const float v = (float(y) + .5f) / mask.height - .5f;
                    // The ripple texture stores a single quadrant. Its lower right corner is the ring center.
                    const float shape_u = ring ? 1.f - 2.f * std::abs(u) : .5f + u * primary_scale[0];
                    const float shape_v = ring ? 1.f - 2.f * std::abs(v) : .5f + v * primary_scale[1];
                    const float coverage = particle_mask_sample(shape, shape_u, shape_v, !ring) / 255.f;
                    // Nibble rings pair a 128-pixel mask with separate 64-pixel noise in normalized UVs.
                    const float detail_opacity = particle_mask_sample(detail, .5f + u * (ring ? noise_scale[0] : 1.f),
                                                                      .5f + v * (ring ? noise_scale[1] : 1.f), ring) / 255.f;
                    const float opacity = ring ? std::clamp((coverage - threshold) / (1.f - threshold), 0.f, 1.f) *
                                                 std::lerp(.8f, 1.f, detail_opacity) :
                                                 detail_opacity * std::lerp(.4f, 1.f, coverage);
                    mask.rgba[(size_t(y) * mask.width + x) * 4 + 3] = uint8_t(std::lround(opacity * 255.f));
                }
            }
        }
        auto mesh = particle_quad({0.f, layer == FishingParticle::splash ? .4f : 0.f});
        mesh.rigid_wave = true;
        mesh.soft_depth = SoftDepthMaterial{.unlit_pigment = true};
        return particle_surface(std::move(mesh), std::move(mask));
    }

    Scene angry_billboard(const ParticleEmitter& emitter, const reaction_particles::AuthoredBillboard& profile,
                          uint32_t cell) {
        using reaction_particles::AngryLayer;
        const auto& [primary, secondary, unused] = emitter.textures;
        if (profile.angry == AngryLayer::cheek) {
            auto mesh = ModelFile(file.cheek_model(emitter, profile)).mesh("semicircle01", "pCylinder1__lambert1", true);
            const auto scale = file.reaction_values<2>(emitter, 0x2e0);
            const auto cutoff = file.reaction_values<1>(emitter, 0x5e0).front();
            const auto& mask = atlas(primary.name, true);
            if (mesh.positions.size() != 22 || mesh.indices.size() != 60 || cutoff <= 0.f ||
                scale[0] <= 0.f || scale[1] <= 0.f || mask.width != profile.width || mask.height != profile.height ||
                !particle_opacity_mask(file.texture(primary.name)))
                throw std::invalid_argument("unexpected Outraged cheek geometry or mask");
            mesh.soft_depth = file.billboard_soft_depth(emitter);
            mesh.soft_depth->near_surface = true;
            mesh.soft_depth->surface_cutoff = cutoff;
            for (auto& uv : mesh.texcoords) {
                uv[0] = std::fma(uv[0] - .5f, scale[0], .5f);
                uv[1] = std::fma(uv[1] - .5f, scale[1], .5f);
            }
            return particle_surface(std::move(mesh), mask);
        }
        const auto& source = atlas(primary.name);
        if (source.width != profile.width || source.height != profile.height)
            throw std::invalid_argument("unexpected Outraged particle texture dimensions");
        auto mesh = particle_quad();
        mesh.soft_depth = file.billboard_soft_depth(emitter);
        const auto [columns, rows, u_scale, v_scale] = file.billboard_atlas_grid(emitter, profile);
        if (profile.angry == AngryLayer::steam_start) {
            const auto& glow = atlas(secondary.name);
            if (secondary.sampling != 0x0202 || glow.width != 128 || glow.height != 128)
                throw std::invalid_argument("unexpected starter steam glow");
            const float shift = file.reaction_values<1>(emitter, 0x31c).front();
            auto mask = source;
            for (uint32_t y = 0; y < mask.height; ++y) {
                for (uint32_t x = 0; x < mask.width; ++x) {
                    const auto i = 4 * (size_t{y} * mask.width + x);
                    const float u = (float(x) + .5f) / mask.width, v = (float(y) + .5f) / mask.height;
                    mask.rgba[i + 3] = uint8_t(std::lround(mask.rgba[i + 3] * particle_mask_sample(glow, u, v - shift) / 255.f));
                    std::fill_n(mask.rgba.begin() + i, 3, uint8_t{255});
                }
            }
            return particle_surface(std::move(mesh), std::move(mask));
        }
        if (secondary.sampling != 0 || cell >= columns || rows != 1 || u_scale != 1.f || v_scale != 1.f ||
            file.reaction_values<2>(emitter, 0x358) != std::array{float(columns), 1.f})
            throw std::invalid_argument("unexpected steam normal grid or cell");
        mesh.soft_depth->normal_billboard_shadow = file.reaction_values<3>(emitter, 0xa00);
        for (auto& uv : mesh.texcoords)
            uv[0] = (uv[0] + float(cell)) / float(columns);
        return particle_surface(std::move(mesh), particle_normal_atlas(source, file.texture(secondary.name)));
    }

    Scene chill_particle(const ParticleEmitter& emitter, const reaction_particles::AuthoredBillboard& profile) {
        using namespace reaction_particles;
        const auto layer = *profile.chill;
        if (file.reaction_values<1>(emitter, 0xdc).front() != profile.depth_offset ||
            file.reaction_values<2>(emitter, 0x308) != std::array{1.f, 1.f})
            throw std::invalid_argument("unexpected Cold Chill placement or texture grid");
        const auto& [primary, secondary, unused] = emitter.textures;
        const auto& image = atlas(primary.name);
        if (image.width != profile.width || image.height != profile.height)
            throw std::invalid_argument("unexpected Cold Chill particle texture extent");
        if (layer == ChillLayer::leaf) {
            file.billboard_atlas_grid(emitter, profile);
            auto mesh = leaf_particle_mesh(file);
            mesh.soft_depth = file.billboard_soft_depth(emitter);
            return particle_surface(std::move(mesh), image);
        }

        const bool ribbon = layer == ChillLayer::ribbon;
        if (secondary.sampling != 0x0202 || file.reaction_values<4>(emitter, 0x9f0) != std::array{.85f, .95f, .95f, 1.f} ||
            file.reaction_values<4>(emitter, 0x2e0) != (ribbon ? std::array{1.f, 1.f, 0.f, 0.f} :
                                                               std::array{2.f, .8f, 0.f, 0.f}) ||
            file.reaction_values<4>(emitter, 0x310) != (ribbon ? std::array{-.05f, 0.f, .5f, 0.f} :
                                                               std::array{0.f, .06f, 0.f, -.5f}) ||
            file.reaction_values<4>(emitter, 0x330) != (ribbon ? std::array{.5f, .5f, 0.f, 0.f} :
                                                               std::array{1.5f, .7f, 0.f, 0.f}))
            throw std::invalid_argument("unsupported Cold Chill wind texture transform");
        const auto& mask = atlas(secondary.name);
        auto mesh = ribbon ? particle_quad() : ModelFile(file.embedded_model(chill_wisp_model_index, chill_wisp_model))
            .mesh("windline", "extrudedSurface1__lambert1", true, true);
        mesh.soft_depth = file.billboard_soft_depth(emitter);
        mesh.soft_depth->reaction_wind = ribbon ? ReactionWind::ribbon : ReactionWind::wisp;
        if (!ribbon) {
            if (!particle_gray_alpha(file.texture(primary.name)))
                throw std::invalid_argument("unexpected Cold Chill wisp mask encoding");
            // The stock mesh faces the reverse side of the camera-facing quad convention.
            for (size_t i = 0; i < mesh.indices.size(); i += 3)
                std::swap(mesh.indices[i + 1], mesh.indices[i + 2]);
            return particle_surface(std::move(mesh), image);
        }
        if (mask.width != 256 || mask.height != 256 || !particle_opacity_mask(file.texture(primary.name)) ||
            !particle_opacity_mask(file.texture(secondary.name)))
            throw std::invalid_argument("unexpected Cold Chill ribbon mask encoding");
        return particle_surface(std::move(mesh), wind_ribbon_masks(image, mask));
    }

    Scene patterned_billboard(const ParticleEmitter& emitter, const reaction_particles::Emitter& binding,
                              const reaction_particles::AuthoredBillboard& profile, uint32_t material_offset) {
        if (emitter.primitive != reaction_particles::no_binding)
            throw std::invalid_argument("unexpected patterned billboard emitter");
        const auto& [primary, secondary, tertiary] = emitter.textures;
        if (primary.identifier != binding.primary || primary.sampling != profile.sampling ||
            secondary.identifier != binding.secondary || tertiary.identifier != binding.tertiary)
            throw std::invalid_argument("unexpected patterned billboard atlas binding");
        if (profile.fishing) return fishing_particle(emitter, profile);
        if (profile.scare) return scare_billboard(emitter, profile, material_offset);
        if (profile.angry) return angry_billboard(emitter, profile, material_offset);
        if (profile.chill) return chill_particle(emitter, profile);
        if (profile.love == reaction_particles::LoveLayer::glow) {
            if (secondary.sampling != 0x0202 || !particle_gray_alpha(file.texture(secondary.name)) ||
                file.reaction_values<4>(emitter, 0x2c0) != std::array{0.f, .01f, 0.f, 0.f} ||
                file.reaction_values<4>(emitter, 0x2d0) != std::array{.5f, .5f, 0.f, 0.f} ||
                file.reaction_values<4>(emitter, 0x2e0) != std::array{.25f, .25f, 0.f, 0.f} ||
                file.reaction_values<2>(emitter, 0x330) != std::array{1.f, 1.f})
                throw std::invalid_argument("unexpected Love glow masks or UV controls");
            auto mesh = particle_quad();
            mesh.soft_depth = file.billboard_soft_depth(emitter);
            mesh.soft_depth->love_glow = true;
            return particle_surface(std::move(mesh), particle_love_glow_atlas(file, emitter, file.texture(primary.name),
                                                                                atlas(secondary.name)));
        }
        if (profile.oops && *profile.oops != reaction_particles::OopsLayer::triangle) {
            using Values = std::array<float, 4>;
            const auto primary_tint = file.reaction_values<3>(emitter, 0x9f0);
            const auto secondary_tint = file.reaction_values<3>(emitter, 0xa00);
            const auto view_depth_bias = file.reaction_values<1>(emitter, 0xdc).front();
            const auto& star = file.texture(secondary.name);
            const auto unit = [](float pigment) { return pigment >= 0.f && pigment <= 1.f; };
            if (secondary.sampling != 0x0202 || !particle_opacity_mask(file.texture(primary.name)) ||
                star.file.u32(star.info + 0x1c) != 0x1c06 || star.file.u32(star.info + 0x58) != 0x05040302 ||
                view_depth_bias != profile.depth_offset ||
                file.reaction_values<4>(emitter, 0x2e0) != Values{3.f, 3.f, 0.f, 0.f} ||
                file.reaction_values<4>(emitter, 0x330) != Values{2.f, 2.f, 0.f, 0.f} ||
                file.reaction_values<2>(emitter, 0x308) != std::array{3.f, 3.f} ||
                file.reaction_values<1>(emitter, 0xa0c).front() != .02f ||
                !std::ranges::all_of(primary_tint, unit) || !std::ranges::all_of(secondary_tint, unit))
                throw std::invalid_argument("unexpected Oops star textures or pigment");
            auto image = particle_padded_masks(atlas(secondary.name), atlas(primary.name, true));
            const auto palette_offset = 4 * image.width * image.height;
            ++image.height;
            image.rgba.resize(4 * image.width * image.height);
            for (size_t channel = 0; channel < primary_tint.size(); ++channel) {
                image.rgba[palette_offset + channel] = uint8_t(std::lround(255.f * primary_tint[channel]));
                image.rgba[palette_offset + 4 + channel] = uint8_t(std::lround(255.f * secondary_tint[channel]));
            }
            auto mesh = particle_quad();
            mesh.soft_depth = file.billboard_soft_depth(emitter);
            mesh.soft_depth->oops_star_depth_bias = view_depth_bias;
            return particle_surface(std::move(mesh), std::move(image));
        }
        if (profile.palette_pairs) {
            if (primary.identifier != reaction_particles::no_binding || secondary.sampling != 0x0202 ||
                material_offset >= profile.palette_pairs || !file.billboard_glow_uv(emitter))
                throw std::invalid_argument("unexpected paired billboard palette binding");
            file.billboard_atlas_grid(emitter, profile);
            auto image = atlas(secondary.name);
            const auto primary_color = file.reaction_values<3>(emitter, 0x3c0 + material_offset * 16);
            const auto secondary_color = file.reaction_values<3>(emitter, 0x4c0 + material_offset * 16);
            const auto unit = [](float channel) { return channel >= 0.f && channel <= 1.f; };
            if (image.width != profile.width || image.height != profile.height || image.srgb ||
                !std::ranges::all_of(primary_color, unit) || !std::ranges::all_of(secondary_color, unit))
                throw std::invalid_argument("unexpected paired billboard palette");
            for (size_t i = 0; i < image.rgba.size(); i += 4)
                for (size_t channel = 0; channel < primary_color.size(); ++channel)
                    image.rgba[i + channel] = uint8_t(std::lround(255.f * std::lerp(
                        secondary_color[channel], primary_color[channel], image.rgba[i + channel] / 255.f)));
            auto mesh = particle_quad();
            mesh.soft_depth = file.billboard_soft_depth(emitter);
            return particle_surface(std::move(mesh), std::move(image));
        }
        if (profile.thought_cloud) {
            file.billboard_atlas_grid(emitter, profile);
            const auto& outline = atlas(primary.name, true);
            const auto& watercolor = atlas(secondary.name);
            const auto& noise = atlas(tertiary.name);
            const auto base = file.reaction_values<4>(emitter, 0x3c0);
            if (outline.width != profile.width || outline.height != profile.height ||
                watercolor.width != 256 || watercolor.height != 256 || noise.width != 64 || noise.height != 64 ||
                secondary.sampling != 0 || tertiary.sampling != 0 || material_offset >= profile.material_count() ||
                !(base[0] > .5f && base[0] < 1.f) || base[0] != base[1] || base[0] != base[2])
                throw std::invalid_argument("unexpected thought cloud masks or neutral pigment");
            const auto progress = (float(material_offset) + .5f) / profile.material_count();
            auto mesh = particle_quad();
            mesh.soft_depth = file.billboard_soft_depth(emitter);
            mesh.soft_depth->palette_terminal = base[0];
            mesh.soft_depth->hdr_optical_density = true;
            return particle_surface(std::move(mesh), particle_thought_cloud(file, emitter, outline, watercolor, noise,
                                                                           profile.mirror_u, progress, base[0]));
        }
        if (profile.tears) {
            const auto& noise = atlas(primary.name, true);
            const auto& circle = atlas(secondary.name, true);
            if (noise.width != 128 || noise.height != 128 || secondary.sampling != 0x0202 ||
                circle.width != profile.width || circle.height != profile.height)
                throw std::invalid_argument("unexpected tear opacity textures");
            const auto controls = file.tear_mask_controls(emitter, profile.program);
            auto mesh = particle_quad();
            mesh.soft_depth = file.billboard_soft_depth(emitter);
            return particle_surface(std::move(mesh), particle_tear_mask(noise, circle, controls, material_offset));
        }
        if (profile.sleep_bubble) {
            using reaction_particles::SleepBubble;
            const bool outline = *profile.sleep_bubble == SleepBubble::outline;
            const auto& noise = atlas(primary.name, true);
            const auto& bubble = atlas(secondary.name, true);
            const auto drift = file.reaction_values<4>(emitter, 0x2c0);
            const auto noise_scale = file.reaction_values<4>(emitter, 0x2e0);
            const auto bubble_scale = file.reaction_values<4>(emitter, 0x330);
            const auto warp = file.reaction_values<2>(emitter, 0x100);
            const float scale = outline ? 1.5f : 1.f;
            if (noise.width != 128 || noise.height != 128 || bubble.width != profile.width ||
                bubble.height != profile.height || primary.sampling != 0 || secondary.sampling != 0x0202 ||
                drift != std::array{.005f, .005f, 0.f, 0.f} || noise_scale != std::array{.05f, .05f, 0.f, 0.f} ||
                bubble_scale != std::array{scale, scale, 0.f, 0.f} ||
                (outline && warp != std::array{.45f, .15f}))
                throw std::invalid_argument("unexpected authored sleep bubble masks or UV controls");
            auto mesh = particle_quad();
            mesh.soft_depth = file.billboard_soft_depth(emitter);
            mesh.soft_depth->sleep_bubble_warp = outline ? warp[0] : 0.f;
            return particle_surface(std::move(mesh), sleep_bubble_atlas(noise, bubble));
        }
        if (profile.layered_smoke) {
            const auto& smoke = atlas(primary.name);
            const auto& circle = atlas(secondary.name);
            if (smoke.width != profile.width || smoke.height != profile.height ||
                circle.width != smoke.width || circle.height != smoke.height || secondary.sampling != 0x0202 ||
                !particle_gray_alpha(file.texture(primary.name)) || !particle_gray_alpha(file.texture(secondary.name)))
                throw std::invalid_argument("unexpected layered smoke opacity textures");
            const auto controls = file.smoke_mask_controls(emitter, profile.program);
            auto mesh = particle_quad();
            mesh.soft_depth = file.billboard_soft_depth(emitter);
            return particle_surface(std::move(mesh), particle_smoke_mask(smoke, circle, controls, material_offset));
        }
        const auto [columns, rows, u_scale, v_scale] = file.billboard_atlas_grid(emitter, profile);
        const auto& image = atlas(primary.name, profile.opacity_mask);
        // Cheering's outer strip addresses cells 4 and 5 beyond its single row. The stock sampler
        // clamps these samples to the bottom edge, so keep the authored UVs outside the texture.
        if (image.width != profile.width || image.height != profile.height ||
            (!profile.cheering_lines && profile.cells > columns * rows) ||
            material_offset >= profile.material_count())
            throw std::invalid_argument("unexpected patterned billboard atlas dimensions or tile");
        const auto& spark = profile.tumbling_spark;
        if (profile.sampling != 0x0202 && !spark && !profile.repeat_texture &&
            (columns != 1 || rows != 1 || !particle_sprite_edges(image)))
            throw std::invalid_argument("unsupported patterned billboard addressing at a visible edge");
        if (profile.uv_sway_keys && (columns != 1 || rows != 1 || !particle_sway_fits(image)))
            throw std::invalid_argument("billboard UV sway would clip visible texels");
        auto mesh = particle_quad();
        mesh.soft_depth = file.billboard_soft_depth(emitter, profile.tumbling_paper);
        if (profile.excited_sparkle) {
            if (mesh.soft_depth->alpha_reference != 0.f || mesh.soft_depth->fade_range != 1.f ||
                file.reaction_values<1>(emitter, 0x744).front() != 50.f ||
                file.reaction_values<1>(emitter, 0xdc).front() != profile.depth_offset)
                throw std::invalid_argument("unexpected Excited sparkle depth and distance controls");
            // The reflected fragment samples only twink02. Preserve ordinary
            // depth testing without the soft intersection opacity multiplier.
            mesh.soft_depth->fade_range = 0.f;
        }
        if (profile.tumbling_paper || spark) {
            // The rotating billboard may face away during its authored tumble.
            const auto back = mesh.indices;
            for (size_t i = 0; i < back.size(); i += 3) {
                mesh.indices.push_back(back[i]);
                mesh.indices.push_back(back[i + 2]);
                mesh.indices.push_back(back[i + 1]);
            }
        }
        if (spark && !secondary.name.empty()) {
            const auto& glow = atlas(secondary.name, true);
            if (columns != 1 || rows != 1 || secondary.sampling != 0x0101 || glow.width != 32 || glow.height != 32 ||
                u_scale != v_scale || !file.billboard_glow_uv(emitter))
                throw std::invalid_argument("unsupported authored star glow");
            return particle_surface(std::move(mesh), particle_star_glow(image, glow, u_scale));
        }
        const auto cell = material_offset % profile.cells;
        // A half turn of this planar sprite mirrors the authored UVs without reversing the native winding.
        const bool mirror = profile.mirror_u != (material_offset >= profile.cells);
        for (auto& uv : mesh.texcoords) {
            if (mirror) uv[0] = 1.f - uv[0];
            const auto u = std::fma(uv[0] - .5f, u_scale, .5f);
            const auto v = std::fma(uv[1] - .5f, v_scale, .5f);
            uv[0] = (static_cast<float>(cell % columns) + u) / columns;
            uv[1] = (static_cast<float>(cell / columns) + v) / rows;
        }
        if (profile.repeat_texture) {
            auto repeated = image;
            repeated.clamp = false;
            return particle_surface(std::move(mesh), std::move(repeated));
        }
        if (spark && spark->red_opacity) {
            if (!particle_gray_alpha(file.texture(primary.name)))
                throw std::invalid_argument("unexpected authored red-channel star mask");
            auto mask = image;
            for (size_t i = 0; i < mask.rgba.size(); i += 4) {
                mask.rgba[i + 3] = mask.rgba[i];
                std::fill_n(mask.rgba.begin() + i, 3, uint8_t{255});
            }
            return particle_surface(std::move(mesh), std::move(mask));
        }
        if (profile.velocity_aligned_palette) {
            if (!particle_gray_alpha(file.texture(primary.name)))
                throw std::invalid_argument("unexpected billboard palette texture channels");
            const auto [colors, terminal] = file.billboard_palette(emitter, profile.color_keys);
            auto palette_image = image;
            for (size_t i = 0; i < palette_image.rgba.size(); i += 4) {
                const float mix = image.rgba[i] / 255.f;
                for (size_t channel = 0; channel < 3; ++channel) {
                    const auto rgb = std::lerp(colors[1][channel], colors[0][channel], mix);
                    palette_image.rgba[i + channel] = uint8_t(std::lround(std::clamp(rgb, 0.f, 1.f) * 255.f));
                }
            }
            mesh.soft_depth->palette_terminal = terminal;
            return particle_surface(std::move(mesh), std::move(palette_image));
        }
        return particle_surface(std::move(mesh), image);
    }

    Scene shock() {
        if (shock_lines) return *shock_lines;
        constexpr std::array<std::string_view, 3> names{"line01", "tex_watercolor", "gradation00"};
        constexpr std::array<uint32_t, 3> sampling{0x0202, 0x0101, 0x0101};
        std::optional<std::array<float, 2>> origin;
        std::array<std::array<float, 3>, 2> colors{};
        for (const auto ordinal : {0x3eeu, 0x3efu}) {
            const auto emitters = file.emitters(ordinal);
            if (emitters.size() != 3 || file.name(ordinal) != (ordinal == 0x3ee ? "Mnp_ShockedL" : "Mnp_ShockedR"))
                throw std::invalid_argument("unexpected shock emitter set");
            for (const auto& emitter : emitters) {
                for (size_t i = 0; i < names.size(); ++i) {
                    if (emitter.textures[i].name != names[i] || emitter.textures[i].sampling != sampling[i])
                        throw std::invalid_argument("unexpected layered shock particle material");
                }
                const auto position = file.origin(emitter);
                const auto palette = file.palette(emitter);
                if (origin && (*origin != position || colors != palette))
                    throw std::invalid_argument("shock emitters have different origins or palettes");
                origin = position;
                colors = palette;
            }
        }
        const auto mask = [&](std::string_view name) {
            const auto& source = file.texture(name);
            if (!particle_opacity_mask(source)) throw std::invalid_argument("expected a BC4 shock mask");
            return decode_color(source, false);
        };
        shock_lines = particle_surface(particle_quad(*origin), compose_shock_particle(
            mask(names[0]), mask(names[1]), mask(names[2]), colors[0], colors[1]));
        return *shock_lines;
    }

    std::vector<uint8_t> data;
    ParticleFile file;
    std::map<std::pair<std::string_view, bool>, Texture> textures;
    std::map<std::string_view, Texture> joy_textures;
    std::optional<Scene> shock_lines;
};

GameReactionArchive::GameReactionArchive(const std::filesystem::path& romfs)
    : archive_(std::make_shared<Archive>(romfs)) {}

Scene GameReactionArchive::flame(std::string_view name) {
    const auto& file = archive_->file;
    const auto* effect = furnishing_flame::named(name);
    if (!effect || file.name(effect->ordinal) != name) throw std::invalid_argument("missing authored flame emitter");
    const auto emitters = file.emitters(effect->ordinal);
    if (effect->emitter >= emitters.size()) throw std::invalid_argument("missing authored flame emitter index");
    const auto& emitter = emitters[effect->emitter];
    const std::array names{effect->silhouette, std::string_view{"noiz04"}, std::string_view{"firecolor"}};
    const std::array identifiers{effect->silhouette_id, furnishing_flame::noise_id, furnishing_flame::palette_id};
    constexpr std::array<uint32_t, 3> sampling{0x0101, 0x0101, 0x0202};
    for (size_t slot = 0; slot < names.size(); ++slot) {
        const auto& binding = emitter.textures[slot];
        if (binding.name != names[slot] || binding.identifier != identifiers[slot] || binding.sampling != sampling[slot])
            throw std::invalid_argument("unexpected authored flame texture binding");
    }
    const auto origin = file.origin(emitter);
    // The outdoor producer halves the live scale for the native quad's doubled extent.
    // Keep the authored pivot at the same world offset as the stock half-unit quad.
    const float origin_scale = effect->style == furnishing_flame::Style::fireplace ? .5f : 1.f;
    auto mesh = particle_quad({origin_scale * origin[0], origin_scale * origin[1]});
    mesh.soft_depth = SoftDepthMaterial{.fade_range = file.flame_fade(emitter, *effect), .alpha_reference = 0.f,
                                        .unlit_pigment = true, .flame = effect->style};
    return particle_surface(std::move(mesh), flame_atlas(file.texture(names[0]), file.texture(names[1]), file.texture(names[2])));
}

Scene GameReactionArchive::decode(std::string_view model, uint32_t item, uint64_t texture) {
    using namespace reaction_particles;
    if (model == sprite_model) return archive_->sprite(item, texture);
    if (model == love_sparkle_model && !item && !texture) {
        constexpr uint32_t ordinal = 0x3d0;
        if (archive_->file.name(ordinal) != "Mnp_Love") throw std::invalid_argument("missing authored Love effect");
        return archive_->love_sparkle(archive_->file.emitters(ordinal));
    }
    if (model == "Mnp_HappyFlowerLayered" && !item && !texture) {
        constexpr uint32_t ordinal = 0x3c8;
        if (archive_->file.name(ordinal) != "Mnp_HappyFlower")
            throw std::invalid_argument("missing authored Joy flower set");
        return archive_->joy_flower(archive_->file.emitters(ordinal));
    }
    const bool joy_sparkle = model == "Mnp_HappySparkle" && !item;
    if (!texture && (joy_sparkle || (model == "Mnp_HappyRippleWarped" && item < 2))) {
        constexpr uint32_t ordinal = 0x3c9;
        if (archive_->file.name(ordinal) != "Mnp_HappyRipple")
            throw std::invalid_argument("missing authored Joy ripple and sparkle set");
        return archive_->joy_ripple(archive_->file.emitters(ordinal), joy_sparkle ? 2 : item);
    }
    if (model == wisp_flame::model && !item && !texture) {
        const auto& file = archive_->file;
        if (file.name(wisp_flame::ordinal) != model)
            throw std::invalid_argument("missing authored Wisp flame set");
        const auto emitters = file.emitters(wisp_flame::ordinal);
        if (emitters.size() != 1) throw std::invalid_argument("unexpected Wisp flame emitter count");
        const auto& emitter = emitters.front();
        for (size_t slot = 0; slot < wisp_flame::textures.size(); ++slot) {
            const auto& binding = emitter.textures[slot];
            if (binding.identifier != wisp_flame::texture_ids[slot] || binding.name != wisp_flame::textures[slot] ||
                binding.sampling != wisp_flame::sampling[slot])
                throw std::invalid_argument("unexpected Wisp flame texture binding");
        }
        if (file.reaction_values<4>(emitter, 0xd0) != std::array{0.f, .315f, -.3f, .5f} ||
            file.reaction_values<4>(emitter, 0x2c0) != std::array{0.f, -.01f, 0.f, 0.f} ||
            file.reaction_values<4>(emitter, 0x350) != std::array{0.f, 0.f, 1.f, 1.f} ||
            file.reaction_values<4>(emitter, 0x360) != std::array{0.f, 0.f, 0.f, -.54f} ||
            file.reaction_values<4>(emitter, 0x380) != std::array{1.f, 1.8f, 0.f, 0.f} ||
            file.reaction_values<4>(emitter, 0x680) != std::array{.15f, 0.f, .27f, 0.f})
            throw std::invalid_argument("unexpected Wisp flame projection or sampling controls");
        auto mesh = ModelFile(file.embedded_model(wisp_flame::model_index, wisp_flame::geometry))
            .mesh("sadspiral", "pPlane1__lambert1", true);
        if (mesh.positions.size() != 121 || mesh.indices.size() != 600 || mesh.texcoords.size() != 121)
            throw std::invalid_argument("unexpected Wisp flame geometry");
        auto pattern = archive_->atlas(wisp_flame::textures[0]);
        auto sprite = archive_->atlas(wisp_flame::textures[1]);
        auto gradation = archive_->atlas(wisp_flame::textures[2]);
        if (pattern.width != 128 || pattern.height != 128 || pattern.srgb ||
            sprite.width != 256 || sprite.height != 384 || !sprite.srgb ||
            gradation.width != 64 || gradation.height != 64 || gradation.srgb)
            throw std::invalid_argument("unexpected Wisp flame texture extent or encoding");
        attach_authored_mips(pattern, &file.texture(wisp_flame::textures[0]));
        attach_authored_mips(sprite, &file.texture(wisp_flame::textures[1]));
        attach_authored_mips(gradation, &file.texture(wisp_flame::textures[2]));
        if (pattern.lower_mips.size() != 7 || sprite.lower_mips.size() != 8 || gradation.lower_mips.size() != 6)
            throw std::invalid_argument("incomplete authored Wisp flame mip chain");
        pattern.clamp = false;
        sprite.clamp = true;
        gradation.clamp = true;
        const auto depth_fade = file.reaction_values<1>(emitter, 0x5f4).front();
        const auto alpha_cutoff = file.reaction_values<1>(emitter, 0x5e8).front();
        mesh.soft_depth = SoftDepthMaterial{.fade_range = depth_fade, .alpha_reference = alpha_cutoff,
                                            .wisp_flame = WispFlameMaterial{1, 2}};
        auto scene = particle_surface(std::move(mesh), std::move(sprite));
        scene.textures.push_back(std::move(pattern));
        scene.textures.push_back(std::move(gradation));
        return scene;
    }
    if (model == festivale_paper && !item && !texture) {
        const auto& file = archive_->file;
        if (file.name(festivale_paper_ordinal) != model)
            throw std::invalid_argument("missing authored Festivale paper set");
        const auto emitters = file.emitters(festivale_paper_ordinal);
        if (emitters.size() != 1)
            throw std::invalid_argument("unexpected Festivale paper emitter count");
        const auto& emitter = emitters.front();
        const auto& binding = emitter.textures.front();
        if (emitter.primitive != no_binding || binding.identifier != festivale_paper_texture ||
            binding.name != "square01" || binding.sampling != 0x0202 ||
            file.reaction_values<1>(emitter, 0x9fc).front() != 10.f ||
            file.reaction_values<1>(emitter, 0x5e8).front() != .5f)
            throw std::invalid_argument("unexpected Festivale paper mask binding");
        auto mesh = ModelFile(file.embedded_model(festivale_paper_model_index, festivale_paper_model))
            .mesh("littlecurve04", "pCylinder1__lambert2", true);
        auto mask = archive_->atlas(binding.name);
        if (mesh.positions.size() != 18 || mesh.indices.size() != 48 || mask.width != 64 || mask.height != 64)
            throw std::invalid_argument("unexpected Festivale paper geometry or texture extent");
        // The world-mesh program uses the authored UVs with a quarter turn.
        for (auto& uv : mesh.texcoords) uv = {uv[1], 1.f - uv[0]};
        for (size_t i = 0; i < mask.rgba.size(); i += 4) {
            mask.rgba[i + 3] = mask.rgba[i];
            std::fill_n(mask.rgba.begin() + i, 3, 255);
        }
        mesh.texture = 0;
        mesh.alpha_cutoff = std::nextafter(.05f, 1.f);
        mesh.rigid_wave = true;
        Scene scene;
        scene.meshes.push_back(std::move(mesh));
        scene.textures.push_back(std::move(mask));
        return scene;
    }
    if (const auto* effect = fountain_effects::named(model); effect && effect->supports(item) && !texture) {
        const auto& file = archive_->file;
        if (file.name(effect->ordinal) != model) throw std::invalid_argument("missing authored fountain effect");
        const auto& material = *effect->layers[item];
        const auto emitters = file.emitters(effect->ordinal);
        const auto& emitter = emitters.at(material.emitter);
        file.validate_fountain(emitter, material);
        if (material.index_count) {
            const bool column = material.layer == fountain_effects::Layer::column;
            auto mesh = ModelFile(file.embedded_model(material.model_index, material.model_id))
                .particle_model_mesh(material.model_index, material.model, material.shape, material.index_count, column);
            const auto origin = file.origin(emitter);
            for (auto& position : mesh.positions) {
                position[0] += .5f * origin[0];
                position[1] += .5f * origin[1];
            }
            mesh.soft_depth = SoftDepthMaterial{.unlit_pigment = true, .furnishing_flow = true, .fountain = material.layer};
            mesh.rigid_wave = true;
            mesh.casts_directional_shadow = false;
            if (column) {
                if (!particle_gray_alpha(file.texture(material.textures[0])))
                    throw std::invalid_argument("unexpected fountain column sphere map format");
                const auto& displacement = archive_->atlas(material.textures[2], true);
                return particle_surface(std::move(mesh), furnishing_stream_atlas(archive_->atlas(material.textures[0]),
                                                                                 file.texture(material.textures[1]),
                                                                                 nullptr, &displacement));
            }
            const auto& sphere = file.texture(material.textures[2]);
            if (!particle_gray_alpha(sphere)) throw std::invalid_argument("unexpected fountain sphere map format");
            auto atlas = fountain_jet_atlas(archive_->atlas(material.textures[0], true),
                                            archive_->atlas(material.textures[1], true),
                                            archive_->atlas(material.textures[2]));
            return particle_surface(std::move(mesh), std::move(atlas));
        }
        auto mesh = particle_quad();
        mesh.soft_depth = SoftDepthMaterial{.unlit_pigment = true, .fountain = material.layer,
                                            .furnishing_impact = FurnishingImpact::ring};
        mesh.rigid_wave = true;
        mesh.casts_directional_shadow = false;
        const auto& mask = archive_->atlas(material.textures[0], true);
        if (material.layer == fountain_effects::Layer::ring) return particle_surface(std::move(mesh), mask);
        return particle_surface(std::move(mesh), particle_padded_masks(mask, archive_->atlas(material.textures[1], true)));
    }
    if (const auto* effect = furnishing_flow::find(model); effect && effect->supports(item) && !texture) {
        using namespace furnishing_flow;
        const auto& file = archive_->file;
        const bool shutting_off = item == shutoff;
        const auto ordinal = shutting_off ? effect->shutoff_ordinal.value() : effect->ordinal;
        if (file.name(ordinal) != (shutting_off ? shutoff_effect : effect->name))
            throw std::invalid_argument("missing furnishing flow particle set");
        const auto emitters = file.emitters(ordinal);
        if (emitters.size() <= std::max(effect->ring_emitter, effect->splash_emitter))
            throw std::invalid_argument("missing furnishing flow particle emitters");
        if (item == ring) {
            const auto& emitter = emitters[effect->ring_emitter];
            file.validate_furnishing_impact(emitter, ring_program, true);
            const auto& mask = archive_->atlas(emitter.textures[1].name, true);
            const auto& noise = archive_->atlas(emitter.textures[0].name, true);
            auto geometry = particle_quad();
            geometry.soft_depth = SoftDepthMaterial{.unlit_pigment = true, .furnishing_impact = FurnishingImpact::ring};
            geometry.rigid_wave = true;
            return particle_surface(std::move(geometry), particle_padded_masks(mask, noise));
        }
        if (item == splash) {
            const auto& emitter = emitters[effect->splash_emitter];
            file.validate_furnishing_impact(emitter, effect->splash_program, false);
            auto geometry = ModelFile(file.embedded_model(splash_model_index, splash_model_id))
                .particle_model_mesh(splash_model_index, "corn00", "BiCorn00__PrimitiveMap", 264);
            const float origin = file.origin(emitter)[1];
            for (auto& point : geometry.positions) point[1] += .5f * origin;
            geometry.soft_depth = SoftDepthMaterial{.unlit_pigment = true, .furnishing_impact = FurnishingImpact::splash};
            geometry.rigid_wave = true;
            return particle_surface(std::move(geometry), archive_->atlas(emitter.textures[0].name, true));
        }
        if (item == steam) {
            const auto& emitter = emitters.at(effect->steam_emitter.value());
            file.validate_furnishing_steam(emitter);
            const auto& noise = archive_->atlas(emitter.textures[0].name, true);
            const auto& mask = archive_->atlas(emitter.textures[1].name, true);
            auto geometry = particle_quad();
            geometry.soft_depth = file.billboard_soft_depth(emitter, true);
            geometry.soft_depth->furnishing_steam = true;
            geometry.rigid_wave = true;
            return particle_surface(std::move(geometry), particle_padded_masks(mask, noise));
        }
        const auto& emitter = emitters.front();
        auto mesh = ModelFile(file.furnishing_flow_model(emitter, *effect, shutting_off))
            .particle_model_mesh(effect->model_index, effect->model, effect->shape, effect->index_count);
        const auto& sphere = archive_->atlas(furnishing_flow::textures[0]);
        const auto& normal = file.texture(furnishing_flow::textures[1]);
        if (!particle_gray_alpha(file.texture(furnishing_flow::textures[0])))
            throw std::invalid_argument("unexpected furnishing flow texture encodings");
        const auto* ramp = shutting_off ? &archive_->atlas(emitter.textures[2].name, true) : nullptr;
        mesh.soft_depth = SoftDepthMaterial{.fade_range = 0.f, .alpha_reference = 0.f,
                                            .unlit_pigment = true, .furnishing_flow = true,
                                            .furnishing_shutoff = shutting_off};
        mesh.rigid_wave = true;
        return particle_surface(std::move(mesh), furnishing_stream_atlas(sphere, normal, ramp));
    }
    if (model == chimney_smoke::name && !item && !texture) {
        using namespace chimney_smoke;
        const auto& file = archive_->file;
        const auto emitters = file.emitters(ordinal);
        if (file.name(ordinal) != name || emitters.size() != 1)
            throw std::invalid_argument("missing authored chimney smoke emitter");
        file.validate_chimney_smoke(emitters.front());
        if (!particle_opacity_mask(file.texture(textures[0])) || !particle_gray_alpha(file.texture(textures[1])))
            throw std::invalid_argument("unexpected authored chimney smoke texture format");
        Texture atlas{2 * texture_stride, texture_stride,
                      std::vector<uint8_t>(size_t(2) * texture_stride * texture_stride * 4), false, true};
        for (size_t cell = 0; cell < 2; ++cell) {
            const auto& layer = archive_->atlas(textures[cell]);
            if (layer.width != texture_side || layer.height != texture_side)
                throw std::invalid_argument("unexpected authored chimney smoke texture size");
            for (unsigned y = 0; y < texture_stride; ++y) for (unsigned x = 0; x < texture_stride; ++x) {
                const auto from_x = std::clamp(x, 1u, texture_side) - 1;
                const auto from_y = std::clamp(y, 1u, texture_side) - 1;
                const auto from = (size_t(from_y) * texture_side + from_x) * 4;
                const auto to = (size_t(y) * atlas.width + cell * texture_stride + x) * 4;
                std::copy_n(layer.rgba.begin() + from, 4, atlas.rgba.begin() + to);
            }
        }
        auto mesh = particle_quad();
        mesh.soft_depth = SoftDepthMaterial{.fade_range = depth_fade, .alpha_reference = 0.f, .chimney_smoke = true};
        mesh.rigid_wave = true;
        return particle_surface(std::move(mesh), std::move(atlas));
    }
    if (const auto* leaf = tree_leaf_particles::named(model); leaf && !item && !texture)
        return archive_->leaf_particle(*leaf);
    if (const auto* flower = flower_contact::find(model); flower && !item && !texture)
        return archive_->flower_particle(*flower);
    if (const auto* ripple = river_ripples::named(model); ripple && item < ripple->layer_count() && !texture)
        return archive_->river_ripple(*ripple, item);
    if (const auto* wake = swimming_wake::named(model); wake && item < wake->count && !texture)
        return archive_->swimming_wake_asset(*wake, item);
    if (model == fire_smoke::asset && !item && !texture)
        return archive_->fire_smoke_particle();
    if (model == fire_ignition::asset && !item && !texture)
        return archive_->fire_ignition_particle();
    if (model == watering_particles::name && !item && !texture)
        return archive_->watering_spray();
    if (model == watering_particles::damp_name && !item && !texture)
        return archive_->watering_damp();
    if (model == rain_weather::name && !item && !texture)
        return archive_->rain_streak();
    if (model == "Env_RainSplash" && !item && !texture)
        return archive_->surface_splash(model, 0x2a, item, 0x43);
    if (model == watering_particles::damp_name && item == 1 && !texture)
        return archive_->surface_splash(model, watering_particles::damp_ordinal, item, 0x44);
    if (model == watering_particles::special_damp_name && item == 1 && !texture)
        return archive_->surface_splash(model, watering_particles::special_damp_ordinal, item, 0x42);
    if (model == watering_particles::water_splash_name && item <= 1 && !texture)
        return archive_->surface_splash(model, watering_particles::water_splash_ordinal, item,
            item ? watering_particles::water_ring_program : watering_particles::water_splash_program);
    if (const auto* profile = field_bursts::named(model); profile && !item && !texture)
        return archive_->field_burst(*profile);
    if (const auto* contact = shovel_contact::find(model); contact && !item && !texture)
        return archive_->shovel_dust(*contact);
    if (const auto* opening = shovel_opening::material(model, item); opening && !texture)
        return archive_->shovel_opening(*opening);
    const auto effect = std::ranges::find(effects, model, &Effect::name);
    if (texture || effect == effects.end() || item >= effect->material_count || archive_->file.name(effect->ordinal) != model)
        throw std::invalid_argument("unknown live reaction effect");
    if (model == "Mnp_ShockedL" || model == "Mnp_ShockedR") return archive_->shock();
    const auto emitters = archive_->file.emitters(effect->ordinal);
    if (model == "Mnp_HappyFlower") return archive_->flower(emitters);
    if (model == "Mnp_HappyRipple") return archive_->ripple(emitters, item);
    if (emitters.size() != effect->emitter_count)
        throw std::invalid_argument("unexpected patterned billboard emitter count");
    for (size_t i = 0; i < emitters.size(); ++i) {
        const auto& binding = effect->emitters[i];
        if (const auto& profile = binding.authored_billboard;
            profile && item >= binding.material && item - binding.material < profile->material_count())
            return archive_->patterned_billboard(emitters[i], binding, *profile, item - binding.material);
    }
    throw std::invalid_argument("unsupported live reaction effect");
}

GameItemResources::GameItemResources(const std::filesystem::path& romfs) {
    const auto data = read_asset_file(romfs / "Bcsv/ItemParam.bcsv", 64ull << 20);
    const BcsvTable table(data);
    const auto ids = table.column(0x54706054, 2);  // UniqueID u16
    const auto resources = table.column(0x48ef0398, 64);  // ResName string64
    names_.reserve(table.count());
    for (uint32_t i = 0; i < table.count(); ++i) {
        const auto row = table.row(i);
        const auto field = row.bytes(resources, 64);
        const auto end = std::ranges::find(field, uint8_t{0});
        std::string_view name(reinterpret_cast<const char*>(field.data()), end - field.begin());
        if (end == field.end() || !archive_name(name)) name = {};
        const auto [entry, inserted] = names_.try_emplace(row.u16(ids), name);
        if (!inserted && entry->second != name) entry->second.clear();
    }
}

std::string_view GameItemResources::name(uint32_t item) const {
    if (!item || item > 0xffff) throw std::invalid_argument("invalid equipped item ID");
    const auto match = names_.find(static_cast<uint16_t>(item));
    if (match == names_.end() || match->second.empty())
        throw std::invalid_argument("equipped item resource is missing or ambiguous");
    return match->second;
}

GameMuseumExhibits::GameMuseumExhibits(const std::filesystem::path& romfs) {
    const auto root = romfs / "Bcsv";
    const auto item_data = read_asset_file(root / "ItemParam.bcsv", 64ull << 20);
    const BcsvTable items(item_data);
    constexpr uint32_t unique_id = 0x54706054, resource = 0x48ef0398, item_kind = 0x5270eb75, item_id = 0x20cb67bc;
    const auto item_ids = items.column(unique_id, 2);
    const auto item_names = items.column(resource, 64);
    const auto item_kinds = items.column(item_kind, 4);
    const auto name = [](const BinaryView& row, uint32_t offset, uint32_t size) {
        const auto field = row.bytes(offset, size);
        const auto end = std::ranges::find(field, uint8_t{0});
        const std::string_view value(reinterpret_cast<const char*>(field.data()), end - field.begin());
        return end != field.end() && archive_name(value) ? value : std::string_view{};
    };
    struct Item {
        std::string_view model;
        uint32_t kind;
        bool operator==(const Item&) const = default;
    };
    std::map<uint16_t, Item> catalog;
    for (uint32_t i = 0; i < items.count(); ++i) {
        const auto row = items.row(i);
        const Item item{name(row, item_names, 64), row.u32(item_kinds)};
        const auto [entry, inserted] = catalog.try_emplace(row.u16(item_ids), item);
        if (!inserted && entry->second != item) entry->second = {};
    }

    using museum_exhibits::Wing;
    struct Status {
        const char* file;
        Wing wing;
        uint32_t kind, normal_name, exhibit_name;
    };
    constexpr Status statuses[]{
        {"FishStatusParam.bcsv", Wing::fish, 0x9f46eb0d, resource, 0x1c8856db},
        {"SeafoodStatusParam.bcsv", Wing::fish, 0xe47038b8, resource, 0x1c8856db},
        {"InsectStatusParam.bcsv", Wing::insects, 0x91b9b8d3, 0x11b0b143, 0xe4b73f7d},
    };
    for (const auto& status : statuses) {
        const auto data = read_asset_file(root / status.file, 1 << 20);
        const BcsvTable table(data);
        const auto ids = table.column(item_id, 2);
        const auto normal_names = table.column(status.normal_name, 32);
        const auto exhibit_names = table.column(status.exhibit_name, 32);
        for (uint32_t i = 0; i < table.count(); ++i) {
            const auto row = table.row(i);
            const auto item = catalog.find(row.u16(ids));
            if (item == catalog.end() || item->second.kind != status.kind) continue;
            const auto exhibit = name(row, exhibit_names, 32);
            const auto model = museum_exhibits::model_for_archive(exhibit.empty() ? name(row, normal_names, 32) : exhibit);
            if (museum_exhibits::wing(model) == status.wing) models_.emplace(model);
        }
    }

    for (const auto& [filename, wing] : {std::pair{"MuseumFossilDonateInfo.bcsv", Wing::fossils},
                                         std::pair{"MuseumArtDonateInfo.bcsv", Wing::art}}) {
        const auto data = read_asset_file(root / filename, 1 << 20);
        const BcsvTable table(data);
        const auto item_ids = table.column(0xb76b7d37, 2);
        for (uint32_t i = 0; i < table.count(); ++i) {
            const auto item = catalog.find(table.row(i).u16(item_ids));
            if (item != catalog.end() && museum_exhibits::wing(item->second.model) == wing)
                models_.emplace(item->second.model);
        }
    }
}

GameRoadResources::GameRoadResources(const std::filesystem::path& romfs) {
    const auto data = read_asset_file(romfs / "Bcsv/FieldLandMakingUnitModelParam.bcsv", 64ull << 20);
    const BcsvTable table(data);
    const auto ids = table.column(0x54706054, 2);  // UniqueID
    const auto names = table.column(0x39b5a93d, 32);  // Authored model name
    for (uint32_t i = 0; i < table.count(); ++i) {
        const auto row = table.row(i);
        const auto value = row.bytes(names, 32);
        const auto end = std::ranges::find(value, uint8_t{0});
        const std::string_view name(reinterpret_cast<const char*>(value.data()), end - value.begin());
        if (row.u32(0) != table.row_offset(i) || end == value.end() || !archive_name(name) ||
            !names_.try_emplace(row.u16(ids), name).second)
            throw std::invalid_argument("invalid authored field model row");
    }
}

std::string_view GameRoadResources::name(uint16_t selector) const {
    const auto found = names_.find(selector);
    return found == names_.end() ? std::string_view{} : std::string_view(found->second);
}

std::optional<GameRoadModel> GameRoadResources::find_model(uint32_t key) const {
    constexpr std::array<std::string_view, 8> families{
        "Brick", "DarkSoil", "FanPattern", "Sand", "Soil", "Stone", "Tile", "Wood"};
    const auto match = names_.find(static_cast<uint16_t>(key >> 16));
    if (match != names_.end() && match->second.starts_with("Road")) {
        const auto suffix = std::string_view(match->second).substr(4);
        for (const auto family : families) {
            if (suffix.starts_with(family))
                return GameRoadModel{match->second + '_' + std::to_string(key & 0xffff), family};
        }
    }
    return std::nullopt;
}

GameRoadModel GameRoadResources::model(uint32_t key) const {
    if (auto found = find_model(key)) return std::move(*found);
    throw std::invalid_argument("no authored road family for the live selector");
}

struct GameAssetArchive::Archive {
    Archive(const std::filesystem::path& root, std::string_view archive)
        : romfs(root), name(archive), bytes(load_archive(romfs, archive)), members(archive_members(bytes)) {}

    std::span<const TextureRecord> texture_records() const {
        std::call_once(index_textures, [&] {
            std::vector<TextureRecord> records;
            for (const auto& member : members) scan_textures(member.data, records);
            textures = std::move(records);
        });
        return textures;
    }

    const TextureRecord* texture(std::string_view name) const {
        const TextureRecord* found = nullptr;
        for (const auto& record : texture_records()) {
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

size_t GameAssetArchive::storage_bytes() const { return archive_->bytes.size(); }

Mesh GameAssetArchive::mesh(std::string_view model, std::string_view shape, bool texcoords) const {
    return ModelFile(model_member(archive_->members)).mesh(model, shape, texcoords);
}

std::optional<Mesh> GameAssetArchive::field_grass(std::string_view model, std::string_view shape) const {
    if (archive_->name != "FldProcGrass") return {};
    return ModelFile(model_member(archive_->members)).field_grass(model, shape);
}

std::optional<Scene> GameAssetArchive::waterfall(std::string_view model, std::string_view shape,
                                               const GameAssetArchive& field) const {
    if (archive_->name != "FldUnitFall" || field.archive_->name != "FldUnit" ||
        !model.starts_with("Fall") || !shape.ends_with("__mWaterfall"))
        return {};

    auto mesh = ModelFile(model_member(archive_->members)).waterfall(model, shape);
    if (!mesh) return {};
    auto base = decode_waterfall_mask(field.archive_->texture("mWaterfall_Alb"));
    auto specular = decode_waterfall_mask(field.archive_->texture("mWaterfall_Spc"));
    const auto* normal_source = field.archive_->texture("mWaterfall_Nrm");
    if (!base || !specular || !normal_source) return {};
    auto normal = decode_surface_normal(*normal_source, true);
    if (!normal || normal->width != 128 || normal->height != 128 || normal->lower_mips.size() != 7) return {};
    normal->anisotropic_4x = true;

    Scene scene{};
    scene.meshes.push_back(std::move(*mesh));
    scene.textures.push_back(std::move(*base));
    scene.textures.push_back(std::move(*normal));
    scene.textures.push_back(std::move(*specular));
    return scene;
}

std::optional<rigid_bounds::Bounds> GameAssetArchive::mesh_bounds(std::string_view model, std::string_view shape) const {
    try {
        return ModelFile(model_member(archive_->members)).mesh_bounds(model, shape);
    } catch (const std::invalid_argument&) {
        return std::nullopt;
    }
}

std::optional<RoomProbeProxySource> GameAssetArchive::room_probe_black_vr() const {
    if (archive_->name != "BlackVR") return {};
    try {
        return ModelFile(model_member(archive_->members)).room_probe_black_vr();
    } catch (const std::invalid_argument&) {
        return {};
    }
}

std::optional<RoomProbeProxySource> GameAssetArchive::room_probe_proxy(RoomProbeProxyId id) const {
    const auto* proxy = room_probe_proxy_spec(id);
    if (!proxy || proxy->archive != archive_->name) return {};
    try {
        return ModelFile(model_member(archive_->members)).room_probe_proxy(*proxy);
    } catch (const std::invalid_argument&) {
        return {};
    }
}

ParkCloudAsset GameAssetArchive::park_clouds() const {
    if (archive_->name != "CloudVR")
        throw std::invalid_argument("CloudVR requires its authored archive");
    const ModelFile file(model_member(archive_->members));
    ParkCloudAsset cloud{};
    for (size_t i = 0; i < cloud.geometry.size(); ++i) {
        cloud.geometry[i] = file.park_cloud_geometry(park_cloud_names[i]);
        cloud.clamp_v[i] = file.park_cloud_wrap_v(park_cloud_names[i]);
    }
    constexpr std::array formats{0x1d01u, 0x1e01u, 0x1e01u, 0x2001u};
    constexpr std::array swizzles{0x02020202u, 0x03020202u, 0x03020202u, 0x05040302u};
    const auto decode = [](const TextureRecord& source, uint32_t swizzle) {
        const auto mip = [&](uint32_t level) -> Texture {
            if (source.file.u32(source.info + 0x1c) == 0x0b01u) {
                auto [width, height, rgba] = untile_level(source, 1, 4, 0, level);
                return {width, height, std::move(rgba)};
            }
            auto image = decode_color(source, false, level);
            if (swizzle != 0x05040302u) {
                for (size_t pixel = 0; pixel < image.rgba.size(); pixel += 4) {
                    auto* rgba = image.rgba.data() + pixel;
                    const auto alpha = swizzle == 0x02020202u ? rgba[0] : rgba[1];
                    rgba[1] = rgba[2] = rgba[0];
                    rgba[3] = alpha;
                }
            }
            return image;
        };
        auto image = mip(0);
        const auto levels = source.file.u16(source.info + 0x16);
        for (uint32_t level = 1; level < levels; ++level)
            image.lower_mips.push_back(mip(level).rgba);
        return image;
    };
    for (size_t slot = 0; slot < cloud.textures.size(); ++slot) {
        const auto* source = archive_->texture(park_cloud_texture_names[slot]);
        if (!source || source->file.u32(source->info + 0x1c) != formats[slot] ||
            source->file.u32(source->info + 0x58) != swizzles[slot])
            throw std::invalid_argument("missing authored CloudVR texture format");
        cloud.fingerprints[slot] = texture_fingerprint(texture_payload(*source));
        cloud.textures[slot] = decode(*source, swizzles[slot]);
    }

    // CloudDrawer replaces FMAT texture m_Cumulonimbus_seed with one of these
    // weather resources. The mesh, shader and material sampler remain shared.
    constexpr std::array<std::string_view, 5> weather_names{
        "VRCloudBillow", "VRCloudCirrostratus", "VRCloudCirrus", "VRCloudCumulonimbus", "VRCloudMackerelSky"};
    for (const auto name : weather_names) {
        if (!std::filesystem::is_regular_file(archive_->romfs / "Model" / (std::string(name) + ".Nin_NX_NVN.zs")))
            continue;
        try {
            const GameAssetArchive weather(archive_->romfs, name);
            const auto* seed = weather.archive_->texture(name);
            const bool cumulus = name == "VRCloudCumulonimbus";
            const auto swizzle = cumulus ? 0x05040302u : 0x03020202u;
            if (!seed || seed->file.u32(seed->info + 0x1c) != (cumulus ? 0x0b01u : 0x1e01u) ||
                seed->file.u32(seed->info + 0x58) != swizzle ||
                seed->file.u32(seed->info + 0x24) != (cumulus ? 384u : 256u) ||
                seed->file.u32(seed->info + 0x28) != (cumulus ? 128u : 256u) ||
                seed->file.u16(seed->info + 0x16) != (cumulus ? 1u : 9u)) continue;
            const auto fingerprint = texture_fingerprint(texture_payload(*seed));
            if (!fingerprint || fingerprint == cloud.fingerprints[park_cloud_weather_slot] ||
                std::ranges::find(cloud.weather_seed_fingerprints, fingerprint) != cloud.weather_seed_fingerprints.end())
                continue;
            cloud.weather_seeds.push_back(decode(*seed, swizzle));
            cloud.weather_seed_fingerprints.push_back(fingerprint);
        } catch (const std::invalid_argument&) {
            // A missing or unsupported replacement does not affect the original cloud material.
        }
    }
    return cloud;
}

VrMoonAsset GameAssetArchive::vr_moon() const {
    if (archive_->name != vr_moon_model)
        throw std::invalid_argument("VRMoon requires its authored archive");
    const ModelFile file(model_member(archive_->members));
    if (!file.vr_moon_screen_billboard())
        throw std::invalid_argument("unexpected VRMoon root billboard mode");
    VrMoonAsset moon{};
    moon.mesh = file.mesh(vr_moon_model, vr_moon_shape, true);
    if (moon.mesh.positions.size() != 4 || moon.mesh.indices.size() != 6)
        throw std::invalid_argument("unexpected VRMoon geometry");
    for (size_t index = 0; index < moon.textures.size(); ++index) {
        const auto name = index < vr_moon_fixed.size() ? std::string(vr_moon_fixed[index]) :
            "mVRMoon_Emm." + std::to_string(index - vr_moon_fixed.size());
        const auto* source = archive_->texture(name);
        const bool color = index == 0 || index == 2;
        if (!source || source->file.u32(source->info + 0x1c) != (color ? 0x1a06u : 0x1d01u) ||
            source->file.u32(source->info + 0x58) != (color ? 0x05040302u : 0x02020202u))
            throw std::invalid_argument("missing authored VRMoon texture");
        moon.texture_keys[index] = texture_fingerprint(texture_payload(*source));
        auto& texture = moon.textures[index];
        texture = decode_color(*source, false);
        texture.srgb = color;
        texture.clamp = true;
        attach_authored_mips(texture, source);
        if (texture.width != 256 || texture.height != 256 || texture.lower_mips.size() != 8)
            throw std::invalid_argument("incomplete authored VRMoon mip chain");
    }
    return moon;
}

ProbeTerrainAsset GameAssetArchive::probe_terrain(const GameAssetArchive& field) const {
    if (archive_->name != "FldEnvMap" || field.archive_->name != "FldUnit")
        throw std::invalid_argument("Park probe terrain requires the original FldEnvMap and FldUnit archives");
    const ModelFile file(model_member(archive_->members));
    auto proxy = file.probe_terrain_geometry();
    const auto texture = [&](std::string_view name, uint32_t format, uint32_t swizzle,
                             uint32_t width, uint32_t height, uint32_t levels, bool clamp = false) {
        const auto* source = field.archive_->texture(name);
        if (!source || source->file.u32(source->info + 0x1c) != format ||
            source->file.u32(source->info + 0x58) != swizzle || source->file.u16(source->info + 0x18) != 1 ||
            source->file.u16(source->info + 0x16) != levels)
            throw std::invalid_argument("unexpected Park probe texture layout " + std::string(name));
        Texture result{};
        if (format == 0x1e02) {
            auto normal = decode_surface_normal(*source, true);
            if (!normal) throw std::invalid_argument("invalid Park probe signed normal " + std::string(name));
            result = std::move(*normal);
        } else {
            result = decode_color(*source, false);
            attach_authored_mips(result, source);
            if (!apply_park_texture_alpha(result, swizzle))
                throw std::invalid_argument("invalid Park probe texture channels " + std::string(name));
        }
        if (result.width != width || result.height != height || result.lower_mips.size() + 1 != levels ||
            !valid_texture_mips(result)) throw std::invalid_argument("incomplete Park probe texture " + std::string(name));
        result.srgb = format == 0x1a06 || format == 0x0b06;
        result.clamp = clamp;
        result.anisotropic_4x = true;
        return result;
    };
    proxy.cliff.albedo = texture("mCliff_Alb", 0x1a06, 0x05040302, 512, 512, 10);
    proxy.cliff.normal = texture("mCliff_Nrm", 0x1e02, 0x01000302, 512, 512, 10);
    proxy.cliff.mix = texture("mCliff_Mix", 0x1a01, 0x04040302, 512, 512, 10);
    proxy.grass.normal = texture("mGrass_Nrm", 0x1e02, 0x01000302, 256, 256, 9);
    proxy.grass.mix = texture("mGrass_Mix", 0x2001, 0x05040302, 256, 256, 9);
    proxy.grass.gradation = texture("mGrass_Grd", 0x0b06, 0x01040302, 64, 96, 1, true);
    proxy.grass.edge_gradation = texture("mGrass_GrdEdge", 0x0b06, 0x05040302, 32, 48, 6, true);
    return proxy;
}

Scene GameAssetArchive::fence_snow(std::string_view model) const {
    const ModelFile file(model_member(archive_->members));
    return file.fence_snow(file.model_record(model));
}

Scene GameAssetArchive::house_exterior(std::string_view model, uint32_t bones, uint32_t attachment,
                                      bool park_surfaces) const {
    if (archive_->name != model || !bones || bones > 3 || attachment >= bones)
        throw std::invalid_argument("invalid live house archive or attachment");
    const bool door = model.starts_with("HouseDoor");
    const bool wall = model.starts_with("HouseWall");
    if ((!door && !wall && !model.starts_with("HouseRoof")) || (door != (attachment != 0)))
        throw std::invalid_argument("invalid live house model");
    constexpr std::array<std::string_view, 2> doors{"mDoorR", "mDoorS"};
    const std::array<std::string_view, 1> shell{wall ? "mWallA" : "mRoofA"};
    const ModelFile file(model_member(archive_->members));
    const auto record = file.model_record(model);
    const auto surfaces = door ? std::vector{file.material_surface(record, doors)} :
        file.material_surfaces(record, shell);
    const auto albedo = std::string(surfaces.front().material_name) + "_Alb";
    auto color = texture(albedo);
    if (!color) throw std::invalid_argument("missing authored house albedo texture");
    Scene scene;
    scene.textures.push_back(std::move(*color));
    for (const auto& surface : surfaces) {
        const auto refs = file.surface_textures(surface);
        if (std::ranges::find(refs, albedo) == refs.end()) throw std::invalid_argument("missing authored house albedo reference");
        auto mesh = door ? file.house_door_attachment(record, surface, bones, attachment) : file.rigid_house_shell(record, surface);
        mesh.rigid_wave = file.drum_without_wave(record, surface.shape);
        mesh.texture = 0;
        if (park_surfaces && !door) attach_park_surface(scene, mesh, model, file.shape_name(surface.shape), albedo);
        scene.meshes.push_back(std::move(mesh));
    }
    if (wall) {
        for (const auto& part : file.house_wall_fixtures(record)) {
            try {
                auto mesh = file.geometry(record, part.shape, true);
                if (!file.house_root_attached(record, part.shape, mesh.positions.size())) continue;
                mesh.rigid_wave = file.drum_without_wave(record, part.shape);
                auto base = texture(part.color);
                if (!base) continue;
                std::optional<Texture> emission;
                if (part.material == "mLamp") {
                    auto source = file.surface_emission(record, part);
                    if (source && source->name == "mLamp_Emm") {
                        const auto* authored = archive_->texture(source->name);
                        if (authored) emission = decode_surface_emission(*authored);
                        if (emission) mesh.surface_emission = source->material;
                    }
                }
                mesh.texture = static_cast<uint32_t>(scene.textures.size());
                scene.textures.push_back(std::move(*base));
                if (emission) {
                    mesh.surface_emission->texture = static_cast<uint32_t>(scene.textures.size());
                    scene.textures.push_back(std::move(*emission));
                }
                scene.meshes.push_back(std::move(mesh));
            } catch (const std::invalid_argument&) {
                // An unsupported fixture must not suppress the house shell.
            }
        }
        if (auto entrance = file.house_entrance(record)) {
            entrance->texture = static_cast<uint32_t>(scene.textures.size());
            scene.textures.push_back(Texture{1, 1, {255, 255, 255, 255}});
            scene.meshes.push_back(std::move(*entrance));
        }
    }
    if (door && attachment == 1) {
        if (auto pane = file.house_window(record, bones)) {
            constexpr std::string_view mix = "mWindowGlass_Mix";
            std::optional<GameAssetArchive> shared;
            const auto* source = archive_->texture(mix);
            if (!source && std::filesystem::is_regular_file(archive_->romfs / "Model/HouseDoorShareTexture.Nin_NX_NVN.zs")) {
                shared.emplace(archive_->romfs, "HouseDoorShareTexture");
                source = shared->archive_->texture(mix);
            }
            if (source) {
                auto mask = decode_color(*source, false);
                attach_authored_mips(mask, source);
                mask.clamp_v = true;
                mask.anisotropic_4x = true;
                pane->texture = static_cast<uint32_t>(scene.textures.size());
                scene.textures.push_back(std::move(mask));
                scene.meshes.push_back(std::move(*pane));
            }
        }
    }
    return scene;
}

Scene GameAssetArchive::house_snow(std::string_view model) const {
    const bool wall = model.starts_with("HouseWall");
    if (archive_->name != model || (!wall && !model.starts_with("HouseRoof")))
        throw std::invalid_argument("invalid live house snow archive");
    const ModelFile file(model_member(archive_->members));
    const auto record = file.model_record(model);
    constexpr std::array<std::string_view, 1> materials{"mWinterSnow"};
    const auto surfaces = file.material_surfaces(record, materials);
    constexpr std::string_view albedo = "mWinterSnow_Alb";
    auto color = texture(albedo);
    if (!color) {
        const auto shared = wall ? "HouseWallShareTexture" : "HouseRoofShareTexture";
        color = GameAssetArchive(archive_->romfs, shared).texture(albedo);
    }
    if (!color) throw std::invalid_argument("missing authored house snow albedo");
    Scene scene;
    scene.textures.push_back(std::move(*color));
    for (const auto& surface : surfaces) {
        const auto refs = file.surface_textures(surface);
        if (std::ranges::find(refs, albedo) == refs.end())
            throw std::invalid_argument("missing authored house snow albedo reference");
        auto mesh = file.rigid_house_shell(record, surface);
        mesh.rigid_wave = file.drum_without_wave(record, surface.shape);
        mesh.texture = 0;
        scene.meshes.push_back(std::move(mesh));
    }
    return scene;
}

Scene GameAssetArchive::winter_plant(std::string_view model) const {
    const auto family = winter_plant_family(model);
    if (family.empty() || !archive_->name.starts_with(family) || archive_->name.substr(family.size()) != "Snow")
        throw std::invalid_argument("invalid winter plant archive");
    const ModelFile file(model_member(archive_->members));
    const auto record = file.model_record(model);
    if (!file.rigid_plant_root(record)) throw std::invalid_argument("missing identity root on a winter plant");
    Scene scene;
    const auto add = [&](Mesh mesh, Texture texture) {
        mesh.texture = static_cast<uint32_t>(scene.textures.size());
        scene.textures.push_back(std::move(texture));
        scene.meshes.push_back(std::move(mesh));
    };
    for (const auto& section : file.field_sections(record, false, false, {}, {}, 0)) {
        if (section.material == "mShadowShake" || section.alpha_blend) continue;
        auto color = texture(section.color);
        if (!color) throw std::invalid_argument("missing winter plant albedo");
        if (!section.opacity.empty()) {
            auto mask = texture(section.opacity, true);
            if (!mask) throw std::invalid_argument("missing winter plant cutout");
            color = apply_opacity(std::move(*color), *mask);
        }
        auto mesh = file.geometry(record, section.shape, true);
        mesh.rigid_wave = file.drum_without_wave(record, section.shape);
        mesh.alpha_cutoff = section.alpha_cutoff;
        mesh.front_faces_only = section.front_faces_only;
        if (mesh.front_faces_only) mesh.vertex_coverage.assign(mesh.positions.size(), 1.f);
        add(std::move(mesh), std::move(*color));
    }
    if (scene.meshes.empty()) throw std::invalid_argument("missing winter plant geometry");
    for (const auto& surface : file.single_mesh_surfaces(record)) {
        if (surface.material_name != "mWinterSnow") continue;
        if (!file.root_surface(surface.shape)) throw std::invalid_argument("expected a rigid winter plant cover");
        auto mesh = file.geometry(record, surface.shape, true);
        mesh.rigid_wave = file.drum_without_wave(record, surface.shape);
        add(std::move(mesh), file.winter_snow_color(surface, "100"));
    }
    return scene;
}

Scene GameAssetArchive::rooted_crop(std::string_view model) const {
    if (rooted_crop_archive(model) != archive_->name) throw std::invalid_argument("invalid rooted crop archive");
    const ModelFile file(model_member(archive_->members));
    const auto record = file.model_record(model);
    if (!file.rigid_plant_root(record)) throw std::invalid_argument("invalid rooted crop skeleton");

    Scene scene;
    const bool soil = model == rooted_crop_soil;
    for (const auto& section : file.field_sections(record, false, false, {}, {}, 0)) {
        if (!file.root_surface(section.shape) || section.alpha_blend)
            throw std::invalid_argument("unsupported rooted crop section");
        const auto* albedo = archive_->texture(section.color);
        const auto* mask = section.opacity.empty() ? nullptr : archive_->texture(section.opacity);
        if (!albedo || (section.alpha_cutoff.value_or(0.f) > 0.f && !mask))
            throw std::invalid_argument("missing rooted crop albedo or cutout");

        auto color = decode_color(*albedo, false);
        auto mesh = file.geometry(record, section.shape, true);
        mesh.alpha_cutoff = section.alpha_cutoff;
        mesh.front_faces_only = section.front_faces_only;
        mesh.casts_directional_shadow = !soil;
        try {
            mesh.plant_wind = file.field_plant_wind(record, section.shape, mesh.positions.size());
        } catch (const std::invalid_argument&) {
            // Some crop sections enable wave shading without a compatible vertex stream.
        }

        const auto first = static_cast<uint32_t>(scene.textures.size());
        const bool pumpkin = section.material == "mPltVgtPumpkin";
        if (soil || pumpkin) {
            // Soil reads the seasonal coordinate, while fruit reads the evaluated pumpkin pigment row.
            auto ramp = texture(file.field_gradient(record, section, soil ? "2" : "0"));
            if (!ramp) throw std::invalid_argument("missing rooted crop color ramp");
            ramp->srgb = ramp->clamp = true;
            ramp->repeat_v = soil;
            attach_authored_mips(color, albedo);
            scene.textures.push_back(std::move(color));
            scene.textures.push_back(std::move(*ramp));
            mesh.foliage = FoliageTextures{first, first + 1, std::nullopt};
            if (mask) {
                auto opacity = decode_color(*mask, false);
                attach_authored_mips(opacity, mask);
                mesh.foliage->opacity = first + 2;
                scene.textures.push_back(std::move(opacity));
            } else mesh.alpha_cutoff.reset();
        } else {
            if (mask) color = apply_opacity(std::move(color), decode_color(*mask, true));
            attach_authored_mips(color, albedo, mask);
            mesh.texture = first;
            if (mesh.front_faces_only) mesh.vertex_coverage.assign(mesh.positions.size(), 1.f);
            scene.textures.push_back(std::move(color));
        }
        scene.meshes.push_back(std::move(mesh));
    }
    if (scene.meshes.empty()) throw std::invalid_argument("missing rooted crop geometry");
    return scene;
}

std::optional<DecodedGameModel> GameAssetArchive::house_curtain(std::string_view model, uint32_t bones) const {
    if (archive_->name != model || !model.starts_with("HouseWall") || bones < 4) return std::nullopt;
    const ModelFile file(model_member(archive_->members));
    const auto record = file.model_record(model);
    const auto skeleton = file.skeleton(record, bones);
    if (!skeleton) return std::nullopt;
    const auto part = file.house_curtain(record);
    if (!part || part->color != "mCurtain_Alb" || part->alpha_blend || part->alpha_cutoff)
        return std::nullopt;
    auto color = texture(part->color);
    if (!color) color = GameAssetArchive(archive_->romfs, "HouseWallShareTexture").texture(part->color);
    if (!color) return std::nullopt;

    DecodedGameModel result{};
    auto curtain = file.geometry(record, part->shape, true);
    size_t authored_bindings = 0;
    file.attach_skin(curtain, part->shape, *skeleton, result.bindings, authored_bindings);
    curtain.joint_count = static_cast<uint32_t>(result.bindings.size());
    curtain.rigid_wave = true;
    result.scene = textured_surface(std::move(curtain), std::move(*color));
    result.attachment = -1;
    return result;
}

Scene GameAssetArchive::road_surface(const GameRoadModel& road, const GameAssetArchive& field) const {
    if (archive_->name != "FldUnitRoad" + std::string(road.family) || field.archive_->name != "FldUnit")
        throw std::invalid_argument("invalid live road archives");
    const auto material = "mRoad" + std::string(road.family);
    const ModelFile file(model_member(archive_->members));
    const auto record = file.model_record(road.name);
    const auto surface = file.material_surface(record, std::array<std::string_view, 1>{material});
    const auto refs = file.surface_textures(surface);
    const auto require_ref = [&](std::string_view name) {
        if (std::ranges::find(refs, name) == refs.end()) throw std::invalid_argument("missing authored road material map");
    };
    const auto albedo = material + "_Alb";
    auto color = field.texture(albedo);
    if (color) {
        require_ref(albedo);
    } else {
        const auto mix = material + "_Mix", gradient = material + "_Grd";
        require_ref(mix);
        require_ref(gradient);
        auto values = field.texture(mix);
        const auto ramp = field.texture(gradient);
        if (!values || !ramp || ramp->width > 256) throw std::invalid_argument("missing or invalid authored road gradient");
        color = apply_road_gradient(std::move(*values), *ramp);
    }
    return textured_surface(file.geometry(record, surface.shape, true), std::move(*color));
}

Scene GameAssetArchive::ground_design(std::span<const uint8_t> pixels) const {
    if (archive_->name != "FldUnitRoadMyDesign")
        throw std::invalid_argument("invalid live ground design");
    const ModelFile file(model_member(archive_->members));
    const auto record = file.model_record("RoadMyDesign0A_0");
    const auto surface = file.material_surface(record, std::array<std::string_view, 1>{"mRoadMyDesign"}, true);
    if (!std::ranges::equal(file.surface_textures(surface), std::array<std::string_view, 1>{"Dummy_MyDesign"}))
        throw std::invalid_argument("missing authored ground design slot");
    auto mesh = file.geometry(record, surface.shape, true);
    mesh.alpha_cutoff = 0.5f;
    return textured_surface(std::move(mesh), design_texture(pixels));
}

DecodedGameModel GameAssetArchive::island_flag(uint32_t bones, std::span<const uint8_t> pixels) const {
    const auto name = std::string_view(archive_->name);
    if (!((name == "StrcOfficeA01" && bones == 12) || (name == "StrcAirPortA00Deck" && bones == 11)))
        throw std::invalid_argument("invalid live island flag resource");
    const ModelFile file(model_member(archive_->members));
    const auto model = file.model_record(name);
    const auto skeleton = file.skeleton(model, bones, false);
    if (!skeleton) throw std::invalid_argument("invalid island flag skeleton");
    const auto shape = file.design_section(model, "FlagMain__mMyDesign", "mMyDesign", "mMyDesign_Alb", true);
    auto mesh = file.geometry(model, shape, true);
    DecodedGameModel result{};
    size_t authored_bindings = 0;
    file.attach_skin(mesh, shape, *skeleton, result.bindings, authored_bindings);
    if (mesh.skin.empty() || result.bindings.empty()) throw std::invalid_argument("missing authored flag skin");
    mesh.joint_count = static_cast<uint32_t>(result.bindings.size());
    result.attachment = -1;
    result.scene = textured_surface(std::move(mesh), design_texture(pixels));
    return result;
}

Scene GameAssetArchive::design_easel(uint32_t shapes, std::span<const uint8_t> pixels) const {
    constexpr std::string_view name = "FtrMydesignEasel";
    if (archive_->name != name || (shapes != 2 && shapes != 3))
        throw std::invalid_argument("invalid live easel resource");
    const ModelFile file(model_member(archive_->members));
    const auto model = file.model_record(name);
    if (!file.skeleton(model, 1)) throw std::invalid_argument("invalid design easel skeleton");
    const auto design = file.design_section(model, "FtrMydesignEasel__mReFabric", "mReFabric", "mReFabric_Alb", false);
    auto canvas = file.geometry(model, design, true);
    if (shapes == 2) return textured_surface(std::move(canvas), design_texture(pixels));

    const auto body = file.design_section(model, "FtrMydesignEasel__mBody", "mBody", "mBody_Alb", false);
    auto color = texture("mBody_Alb");
    if (!color) throw std::invalid_argument("missing authored easel body albedo");
    auto result = textured_surface(file.geometry(model, body, true), std::move(*color));
    canvas.texture = 1;
    result.meshes.push_back(std::move(canvas));
    result.textures.push_back(design_texture(pixels));
    return result;
}

Scene GameAssetArchive::countdown_section(uint32_t shape, std::string_view locale) const {
    if (archive_->name != countdown_board || (!locale.empty() && !countdown_locale(locale)))
        throw std::invalid_argument("invalid countdown board archive");
    const ModelFile file(model_member(archive_->members));
    auto part = file.countdown_section(shape);
    auto atlas = texture(part.atlas);
    if (!atlas && !locale.empty()) atlas = GameAssetArchive(archive_->romfs, locale).texture(part.atlas);
    auto mask = texture(part.mask);
    if (!atlas || !mask) throw std::invalid_argument("missing countdown atlas or LED mask");
    atlas->clamp = true;
    auto result = textured_surface(std::move(part.mesh), std::move(*atlas));
    result.textures.push_back(std::move(*mask));
    return result;
}

Scene GameAssetArchive::environment_backdrop(const GameAssetArchive& images, uint32_t binding) const {
    if (!room_environment::model(archive_->name) || images.archive_->name != room_environment::archive)
        throw std::invalid_argument("invalid room environment archives");
    const ModelFile file(model_member(archive_->members));
    constexpr uint32_t width = 512, height = 256;
    Texture atlas{width * 2, height * 2, std::vector<uint8_t>(width * height * 16), true, true};
    std::map<uint8_t, Texture> textures;
    const auto slots = room_environment::textures(binding);
    for (size_t slot = 0; slot < slots.size(); ++slot) {
        const auto [texture, inserted] = textures.try_emplace(slots[slot]);
        if (inserted) {
            const auto* source = images.archive_->texture(room_environment::texture_name(slots[slot]));
            if (!source || source->file.u32(source->info + 0x1c) != 0x1a06)
                throw std::invalid_argument("missing room environment image");
            texture->second = decode_color(*source, false);
            if (texture->second.width != width || texture->second.height != height)
                throw std::invalid_argument("unexpected room environment image size");
        }
        for (uint32_t row = 0; row < height; ++row) {
            const auto offset = ((row + (slot / 2) * height) * atlas.width + (slot % 2) * width) * 4;
            std::copy_n(texture->second.rgba.begin() + row * width * 4, width * 4, atlas.rgba.begin() + offset);
        }
    }
    return textured_surface(file.environment_backdrop(archive_->name), std::move(atlas));
}

namespace {

Texture decode_park_color_blocks(const TextureRecord& source, bool bc7 = false) {
    const uint32_t block_bytes = bc7 ? 16 : 8;
    auto [width, height, blocks] = untile_base_level(source, 4, block_bytes);
    const auto levels = source.file.u16(source.info + 0x16);
    Texture result{.width = width, .height = height, .rgba = std::move(blocks),
        .srgb = source.file.u32(source.info + 0x1c) == (bc7 ? 0x2006u : 0x1a06u),
        .anisotropic_4x = true, .bc1 = !bc7, .bc7 = bc7};
    result.lower_mips.reserve(levels - 1);
    for (uint32_t level = 1; level < levels; ++level)
        result.lower_mips.push_back(untile_level(source, 4, block_bytes, 0, level).bytes);
    return result;
}

std::optional<ParkSurfaceInputs> decode_park_surface_inputs(const ModelFile& file, uint64_t model, uint64_t shape,
                                                           const ParkSurfaceSource& source,
                                                           const TextureRecord* normal_record,
                                                           const TextureRecord* mix_record, bool pack_rgb_mix = false) {
    // Packed furniture mixes are BC1 (roughness in blue) or, for some remakes, BC7 RGBA (roughness in alpha).
    const auto mix_format = mix_record ? mix_record->file.u32(mix_record->info + 0x1c) : 0;
    const bool bc7_mix = pack_rgb_mix && mix_format == 0x2001;
    if (!normal_record || !mix_record || (mix_format != 0x1a01 && !bc7_mix) ||
        mix_record->file.u16(mix_record->info + 0x18) != 1)
        return std::nullopt;
    auto normal = decode_surface_normal(*normal_record, true);
    if (!normal) return std::nullopt;
    auto mix = pack_rgb_mix ? decode_park_color_blocks(*mix_record, bc7_mix) : decode_color(*mix_record, false);
    if (!pack_rgb_mix) {
        attach_authored_mips(mix, mix_record);
        if (!apply_park_texture_alpha(mix, mix_record->file.u32(mix_record->info + 0x58))) return std::nullopt;
    }
    if (!valid_texture_mips(*normal) || !valid_texture_mips(mix) ||
        mix.lower_mips.size() + 1 != mix_record->file.u16(mix_record->info + 0x16)) return std::nullopt;
    normal->anisotropic_4x = true;
    mix.anisotropic_4x = true;
    auto basis = file.geometry(model, shape, true);
    file.attach_surface_basis(basis, shape);
    return ParkSurfaceInputs{std::move(basis), std::move(*normal), std::move(mix), source.roughness_channel,
                             source.flip_backface_normal};
}

bool complete_park_room_texture(const TextureRecord* source, uint32_t format, uint32_t components) {
    if (!source || source->file.u32(source->info + 0x1c) != format ||
        source->file.u32(source->info + 0x58) != components || source->file.u16(source->info + 0x18) != 1)
        return false;
    const auto width = source->file.u32(source->info + 0x24), height = source->file.u32(source->info + 0x28);
    return width && height && source->file.u16(source->info + 0x16) == std::bit_width(std::max(width, height));
}

std::optional<std::array<Texture, 3>> decode_park_room_maps(const TextureRecord* color, const TextureRecord* normal,
                                                          const TextureRecord* mix, bool clamp_v, bool bc7_mix = false) {
    // Rigid room finishes use the RGBB mix view. The observed curtain uses a BC7 RGBA mix.
    if (!complete_park_room_texture(color, 0x1a06, 0x05040302) || !complete_park_room_texture(normal, 0x1e02, 0x01000302) ||
        !complete_park_room_texture(mix, bc7_mix ? 0x2001 : 0x1a01, bc7_mix ? 0x05040302 : 0x04040302))
        return {};
    auto normals = decode_surface_normal(*normal, true);
    if (!normals) return {};
    std::array maps{decode_park_color_blocks(*color), std::move(*normals), decode_park_color_blocks(*mix, bc7_mix)};
    if (!std::ranges::all_of(maps, valid_texture_mips)) return {};
    for (auto& map : maps) {
        map.anisotropic_4x = true;
        map.clamp_v = clamp_v;
    }
    return maps;
}

bool valid_home_room_probe_size(const std::array<uint16_t, 2>& size) {
    return std::ranges::all_of(size, [](uint16_t side) { return side >= 4 && side <= 10 && side % 2 == 0; });
}

bool home_room_probe_sized_model(const HomeRoomProbeSurfaceKey& key, std::string_view prefix) {
    const std::string_view model = key.model;
    return model.starts_with(prefix) &&
        model.substr(prefix.size()) == std::to_string(key.room_size[0]) + 'x' + std::to_string(key.room_size[1]);
}

struct HomeRoomProbeOcclusionSpec {
    std::string_view texture;
    uint32_t width, height;
};

std::optional<HomeRoomProbeOcclusionSpec> home_room_probe_occlusion(const HomeRoomProbeSurfaceKey& key, bool floor) {
    using Ao = HomeRoomProbeFloorAo;
    if (!floor) {
        if (key.floor_ao != Ao::unspecified) return {};
        return HomeRoomProbeOcclusionSpec{"RoomTexShareTextureWallAO_OclMlp", 2048, 1024};
    }

    auto selected = key.floor_ao;
    // The original room-class selector is separate from layout width and depth.
    // Preserve the verified legacy call for the established 6x6 home route.
    if (selected == Ao::unspecified && key.room_size == std::array<uint16_t, 2>{6, 6}) selected = Ao::floor_6x6;
    switch (selected) {
    case Ao::floor_6x6: return HomeRoomProbeOcclusionSpec{"RoomTexShareTextureFloorAO6x6_OclMlp", 768, 768};
    case Ao::floor_8x8: return HomeRoomProbeOcclusionSpec{"RoomTexShareTextureFloorAO8x8_OclMlp", 1024, 1024};
    case Ao::floor_10x6: return HomeRoomProbeOcclusionSpec{"RoomTexShareTextureFloorAO10x6_OclMlp", 1280, 768};
    case Ao::unspecified: return {};
    }
    return {};
}

std::optional<HomeRoomProbeBlockMap> decode_park_room_bc4(const TextureRecord* source, uint32_t width, uint32_t height,
                                                         bool clamp_v) {
    if (!complete_park_room_texture(source, 0x1d01, 0x02020202)) return {};
    const auto& [file, info, name] = *source;
    if (file.u32(info + 0x24) != width || file.u32(info + 0x28) != height || file.u16(info + 0x12) != 0 ||
        file.u32(info + 0x2c) != 1 || file.u32(info + 0x30) != 1)
        return {};
    HomeRoomProbeBlockMap result{width, height, {}, clamp_v};
    const auto levels = file.u16(info + 0x16);
    result.mips.reserve(levels);
    for (uint32_t level = 0; level < levels; ++level)
        result.mips.push_back(untile_level(*source, 4, 8, 0, level).bytes);
    return result;
}

template<class ReadTexture>
void attach_park_equipment_maps(Scene& scene, Mesh& mesh, const ModelFile& file, uint64_t model,
                               const ModelSection& section, const ReadTexture& texture) {
    if (mesh.alpha_blend || section.color.empty()) return;
    try {
        const bool masked = mesh.alpha_cutoff.has_value();
        auto surface = masked ? file.park_masked_garment_surface(model, section) :
            file.park_opaque_surface(model, section.shape, section.color, ParkOpaqueProfile::equipment, !mesh.skin.empty());
        if (!surface) return;
        const auto* albedo = texture(section.color);
        const auto* normal = texture(surface->maps.normal);
        const auto* mix = texture(surface->maps.mix);
        if (!albedo || !normal || !mix) return;
        const auto color_format = albedo->file.u32(albedo->info + 0x1c);
        const auto mix_format = mix->file.u32(mix->info + 0x1c);
        const auto mix_components = mix->file.u32(mix->info + 0x58);
        const bool two_edge_channels = surface->material.equipment->profile != ParkEquipmentProfile::opaque_tool;
        if ((color_format != 0x1a06 && color_format != 0x2006) ||
            (mix_format != 0x1a01 && mix_format != 0x2001) ||
            (two_edge_channels && (mix_format != 0x2001 || mix_components != 0x05040302)) ||
            (mix_components != 0x05040302 && mix_components != 0x04040302 && mix_components != 0x01040302) ||
            !complete_park_room_texture(albedo, color_format, 0x05040302) ||
            !complete_park_room_texture(normal, 0x1e02, 0x01000302) ||
            !complete_park_room_texture(mix, mix_format, mix_components))
            return;

        std::optional<Texture> opacity;
        if (masked) {
            const auto* source = texture(section.opacity);
            if (!complete_park_room_texture(source, 0x1d01, 0x02020202)) return;
            opacity = decode_color(*source, true);
            attach_authored_mips(*opacity, source);
            if (opacity->lower_mips.size() + 1 != source->file.u16(source->info + 0x16) ||
                !valid_texture_mips(*opacity))
                return;
            opacity->clamp = opacity->anisotropic_4x = true;
        }
        auto decoded_normal = decode_surface_normal(*normal, true);
        if (!decoded_normal) return;
        std::array maps{decode_park_color_blocks(*albedo, color_format == 0x2006), std::move(*decoded_normal),
                        decode_park_color_blocks(*mix, mix_format == 0x2001)};
        if (!std::ranges::all_of(maps, valid_texture_mips)) return;
        for (auto& map : maps) map.clamp = map.anisotropic_4x = true;
        file.attach_surface_basis(mesh, section.shape, true);
        scene.textures.reserve(scene.textures.size() + maps.size() + opacity.has_value());
        auto& material = surface->material;
        material.albedo = static_cast<uint32_t>(scene.textures.size());
        material.normal = material.albedo + 1;
        material.mix = material.albedo + 2;
        for (auto& map : maps) scene.textures.push_back(std::move(map));
        if (opacity) {
            material.opacity = static_cast<uint32_t>(scene.textures.size());
            scene.textures.push_back(std::move(*opacity));
        }
        mesh.park_surface = material;
    } catch (const std::invalid_argument&) {
        // An unsupported optional surface keeps the original equipped-material draw.
    }
}

void attach_park_room_maps(Scene& scene, Mesh& mesh, const ModelFile& file, const ModelSection& section,
                           ParkSurfaceMaterial material, const TextureRecord* color, const TextureRecord* normal,
                           const TextureRecord* mix, bool bc7_mix = false) {
    auto maps = decode_park_room_maps(color, normal, mix, section.color == "mDummyWall_Alb", bc7_mix);
    if (!maps) return;
    file.attach_surface_basis(mesh, section.shape, true);
    scene.textures.reserve(scene.textures.size() + maps->size());
    material.albedo = static_cast<uint32_t>(scene.textures.size());
    material.normal = material.albedo + 1;
    material.mix = material.albedo + 2;
    for (auto& map : *maps) scene.textures.push_back(std::move(map));
    mesh.park_surface = material;
}

}  // namespace

std::optional<Scene> GameAssetArchive::riverbed(std::string_view model, std::string_view shape,
                                              const GameAssetArchive& field) const {
    if (archive_->name != "FldUnitRiver" || field.archive_->name != "FldUnit" || !shape.ends_with("__mRiver"))
        return {};
    auto mesh = ModelFile(model_member(archive_->members)).riverbed(model, shape);
    if (!mesh) return {};

    const auto* albedo = field.archive_->texture("mRiver_Alb");
    const auto* normal = field.archive_->texture("mRiver_Nrm");
    const auto* mix = field.archive_->texture("mRiver_Mix");
    const auto* bed = field.archive_->texture("mRiverBed_Alb");
    const auto* gray = field.archive_->texture("mRiverBed_AlbGry");
    const auto layout = [](const TextureRecord* source, uint32_t encoding, uint32_t channels,
                           uint32_t width, uint32_t mips) {
        if (!source) return false;
        const auto& [file, info, name] = *source;
        return file.u32(info + 0x1c) == encoding && file.u32(info + 0x58) == channels &&
            file.u32(info + 0x24) == width && file.u32(info + 0x28) == 128 &&
            file.u16(info + 0x16) == mips && file.u16(info + 0x18) == 1;
    };
    if (!layout(albedo, 0x1a06, 0x05040302, 512, 10) || !layout(normal, 0x1e02, 0x01000302, 512, 10) ||
        !layout(mix, 0x1a01, 0x04040302, 512, 10) || !layout(bed, 0x0201, 0x01020202, 128, 1)) return {};
    auto normal_map = decode_surface_normal(*normal, true);
    auto gray_map = decode_waterfall_mask(gray);
    if (!normal_map || !gray_map) return {};
    normal_map->anisotropic_4x = true;
    auto bed_map = decode_color(*bed, false);
    bed_map.anisotropic_4x = true;

    Scene scene{};
    scene.meshes.push_back(std::move(*mesh));
    scene.textures.push_back(decode_park_color_blocks(*albedo));
    scene.textures.push_back(std::move(*normal_map));
    scene.textures.push_back(decode_park_color_blocks(*mix));
    scene.textures.push_back(std::move(bed_map));
    scene.textures.push_back(std::move(*gray_map));
    return scene;
}

std::optional<ParkSurfaceInputs> GameAssetArchive::park_surface_inputs(std::string_view model_name,
                                                                    std::string_view shape_name) const {
    const ModelFile file(model_member(archive_->members));
    const auto model = file.model_record(model_name);
    const auto shape = file.shape_record(model, shape_name);
    const auto source = file.park_surface_source(model, shape);
    if (!source) return std::nullopt;
    return decode_park_surface_inputs(file, model, shape, *source, archive_->texture(source->normal), archive_->texture(source->mix));
}

void GameAssetArchive::attach_park_surface(Scene& scene, Mesh& mesh, std::string_view model_name,
                                          std::string_view shape_name, std::string_view albedo_name,
                                          const GameAssetArchive* body_remake,
                                          const GameAssetArchive* fabric_remake) const {
    const bool facility = archive_->name.starts_with("Strc") && model_name.starts_with("Strc");
    const bool house_shell = archive_->name == model_name &&
        (model_name.starts_with("HouseWall") || model_name.starts_with("HouseRoof"));
    const bool plaza = archive_->name == "PlazaA01" && model_name == "PlazaA01";
    const bool board = archive_->name == model_name && bulletin_board(model_name);
    const bool furniture = archive_->name == model_name && model_name.starts_with("Ftr");
    // Furniture edge emission keeps its surface emission entry, whose intensity, UV and edge the indexed
    // Park emissive variant reads per draw, including the producer's motion for its section ordinal.
    const bool edge_emission = furniture && mesh.surface_emission && mesh.surface_emission->edge &&
        !mesh.surface_emission->opacity && !mesh.surface_emission->alpha_mask_color;
    if ((!facility && !house_shell && !plaza && !board && !furniture) || !mesh.texture ||
        *mesh.texture >= scene.textures.size() ||
        mesh.alpha_cutoff || mesh.alpha_blend || mesh.foliage || mesh.emissive ||
        (mesh.surface_emission && !edge_emission &&
                                  (mesh.surface_emission->edge || mesh.surface_emission->opacity ||
                                   mesh.surface_emission->alpha_mask_color ||
                                   // Field emissions carry their section ordinal for motion, which the
                                   // producer sends only for event models and furniture.
                                   (mesh.surface_emission->shape != UINT32_MAX && !facility) ||
                                   mesh.surface_emission->uv_transform != std::array{1.f, 1.f, 0.f, 0.f})))
        return;
    const bool facade = archive_->name == "StrcOfficeA01" && model_name == "StrcOfficeA01" &&
        shape_name == "EntranceParts01_low__mWall";
    if (facade && mesh.indices.size() != 5730) return;
    auto profile = ParkOpaqueProfile::exterior;
    if (plaza) profile = ParkOpaqueProfile::plaza;
    else if (facade) profile = ParkOpaqueProfile::facade;
    else if (furniture) profile = ParkOpaqueProfile::furniture;
    try {
        const ModelFile file(model_member(archive_->members));
        const auto model = file.model_record(model_name), shape = file.shape_record(model, shape_name);
        const bool posed = !mesh.skin.empty();
        if (furniture && ((!posed && !file.skeleton(model, 1)) ||
                          file.has_uncaptured_animations(posed, std::pair{model, shape}))) return;
        auto surface = file.park_opaque_surface(model, shape, albedo_name, profile, posed);
        if (!surface) return;
        // Only the emissive exterior program adds the emission map; other variants have none to add.
        if (edge_emission != (surface->fingerprint == park_opaque_furniture_emissive) ||
            (mesh.surface_emission && mesh.surface_emission->intensity != 0.f && !edge_emission &&
             surface->fingerprint != park_opaque_emissive))
            return;

        const auto original_texture = [&](std::string_view name, uint32_t format, uint32_t swizzle,
                                          uint32_t facade_size, uint32_t facade_levels) -> const TextureRecord* {
            const auto* record = archive_->texture(name);
            const auto* remake = name.starts_with("mReBody_") ? body_remake :
                                 name.starts_with("mReFabric_") ? fabric_remake : nullptr;
            if (remake) {
                if (const auto* active = remake->archive_->texture(name)) {
                    if (!furniture || !posed) return nullptr;
                    record = active;
                }
            }
            if (!record || record->file.u32(record->info + 0x1c) != format ||
                record->file.u32(record->info + 0x58) != swizzle ||
                record->file.u16(record->info + 0x18) != 1)
                return nullptr;
            const auto width = record->file.u32(record->info + 0x24);
            const auto height = record->file.u32(record->info + 0x28);
            const auto levels = record->file.u16(record->info + 0x16);
            if (!width || !height || levels != std::bit_width(std::max(width, height)) ||
                (facade && (width != facade_size || height != facade_size || levels != facade_levels)))
                return nullptr;
            return record;
        };
        const auto* color = original_texture(albedo_name, 0x1a06, 0x05040302, 1024, 11);
        const auto* normal = original_texture(surface->maps.normal, 0x1e02, 0x01000302, 1024, 11);
        const auto* mix = original_texture(surface->maps.mix, 0x1a01, furniture ? 0x04040302 : 0x01040302, 512, 10);
        // Remade furniture bodies can author an RGBA BC7 mix whose alpha is the selected roughness channel.
        const bool bc7_mix = furniture && !mix && (mix = original_texture(surface->maps.mix, 0x2001, 0x05040302, 0, 0));
        if (!color || !normal || !mix) return;
        if (bc7_mix) surface->material.roughness_channel = 3;

        // Park shades RGB for both maps. Keep the original blocks and the
        // already decoded fallback in its original slot.
        if (const auto& tint = surface->material.tint) {
            // Only the live slot the game overwrites differs from the authored material.
            const auto* live = field_material_tint::profile(model_name);
            if (!live || !shape_name.ends_with(live->material) ||
                shape_name.size() < live->material.size() + 2 ||
                shape_name.substr(shape_name.size() - live->material.size() - 2, 2) != "__" ||
                live->parameter != (tint->live_c13 ? "const_color0" : "const_color1"))
                return;
        }
        std::optional<Texture> tint_mask;
        if (!surface->tint_mask.empty()) {
            const auto* record = archive_->texture(surface->tint_mask);
            if (!record || !(tint_mask = decode_park_tint_mask(*record))) return;
        }
        auto albedo = decode_park_color_blocks(*color);
        auto inputs = decode_park_surface_inputs(file, model, shape, surface->maps, normal, mix, true);
        if (!inputs || inputs->basis.positions != mesh.positions || inputs->basis.indices != mesh.indices ||
            inputs->basis.texcoords != mesh.texcoords || !valid_texture_mips(inputs->mix))
            return;

        scene.textures.reserve(scene.textures.size() + 4);
        auto& material = surface->material;
        material.albedo = static_cast<uint32_t>(scene.textures.size());
        material.normal = material.albedo + 1;
        material.mix = material.albedo + 2;
        scene.textures.push_back(std::move(albedo));
        scene.textures.push_back(std::move(inputs->normal));
        scene.textures.push_back(std::move(inputs->mix));
        if (tint_mask) {
            material.tint->mask = static_cast<uint32_t>(scene.textures.size());
            scene.textures.push_back(std::move(*tint_mask));
        } else if (material.tint) {
            mesh.vertex_colors = file.unorm_vertex_colors(shape, mesh.positions.size());
        }
        mesh.surface_normals = std::move(inputs->basis.surface_normals);
        mesh.surface_tangents = std::move(inputs->basis.surface_tangents);
        if (edge_emission) {
            material.emission = mesh.surface_emission->texture;
            material.indexed_emission = true;
        } else if (mesh.surface_emission && mesh.surface_emission->intensity != 0.f) {
            material.emission = mesh.surface_emission->texture;
            material.emission_intensity = mesh.surface_emission->intensity;
            mesh.surface_emission.reset();
        }
        mesh.park_surface = material;
    } catch (const std::invalid_argument&) {
        // Missing or incompatible optional maps leave the fallback draw usable.
    }
}

InlandRiverSurface GameAssetArchive::inland_river_surface() const {
    // WaterModel binds its authored choppy and coarse normals as _ex1 and _ex2.
    constexpr std::array names{"mWater_Nrm", "mWater_NrmOry"};
    constexpr std::array widths{128u, 256u};
    InlandRiverSurface result{};
    ModelFile(model_member(archive_->members)).decode_inland_river_material(result);
    for (size_t i = 0; i < names.size(); ++i) {
        const auto* record = archive_->texture(names[i]);
        auto normal = complete_park_room_texture(record, 0x1e02, 0x01000302) ?
            decode_surface_normal(*record, true) : std::nullopt;
        if (!normal || normal->width != widths[i] || normal->height != widths[i] || !normal->bc5_signed)
            throw std::invalid_argument("invalid original inland river normal map");
        result.normals[i] = std::move(*normal);
    }
    return result;
}

std::optional<Texture> GameAssetArchive::texture(std::string_view name, bool mask) const {
    const auto* found = archive_->texture(name);
    return found ? std::optional{decode_color(*found, mask)} : std::nullopt;
}

bool GameAssetArchive::matches_texture(std::string_view name, uint64_t fingerprint) const {
    const auto* found = archive_->texture(name);
    return found && texture_fingerprint(texture_payload(*found)) == fingerprint;
}

GameAssetArchive GameArchiveCache::open(std::string_view name, uint32_t* preloaded_from) {
    auto result = lookup(name, 0);
    if (preloaded_from) *preloaded_from = result.preloaded_from;
    return std::move(result.archive);
}

size_t GameArchiveCache::preload(std::string_view name, uint32_t source) {
    const auto result = lookup(name, source);
    return result.retained ? result.archive.storage_bytes() : 0;
}

GameArchiveCache::Lookup GameArchiveCache::lookup(std::string_view name, uint32_t preload_source) {
    std::unique_lock lock(mutex_);
    const auto ready = std::ranges::find(ready_, name, &ReadyArchive::name);
    if (ready != ready_.end()) {
        ++stats_.hits;
        ready_.splice(ready_.begin(), ready_, ready);
        const auto preloaded_from = preload_source ? 0 : std::exchange(ready->preloaded_from, 0);
        return {ready->archive, preloaded_from};
    }
    const auto pending = pending_.find(name);
    if (pending != pending_.end()) {
        ++stats_.hits;
        // A demand that waited for the archive cannot count it as ready in advance.
        if (!preload_source) pending->second.preload_source = 0;
        const auto result = pending->second.ready;
        lock.unlock();
        return {result.get()};
    }

    const std::string key(name);
    std::promise<GameAssetArchive> complete;
    const auto flight = pending_.try_emplace(key, PendingArchive{complete.get_future().share(), preload_source}).first;
    ++stats_.opens;
    lock.unlock();
    try {
        const GameAssetArchive archive(romfs_, key);
        const auto bytes = archive.storage_bytes();
        lock.lock();
        const bool retained = bytes <= capacity_;
        if (retained) {
            while (stats_.retained_bytes > capacity_ - bytes) {
                stats_.retained_bytes -= ready_.back().archive.storage_bytes();
                ready_.pop_back();
            }
            ready_.push_front({key, archive, flight->second.preload_source});
            stats_.retained_bytes += bytes;
        }
        complete.set_value(archive);
        pending_.erase(flight);
        return {archive, 0, retained};
    } catch (...) {
        if (!lock.owns_lock()) lock.lock();
        complete.set_exception(std::current_exception());
        pending_.erase(flight);
        throw;
    }
}

GameArchiveCache::Stats GameArchiveCache::stats() const {
    std::lock_guard lock(mutex_);
    return stats_;
}

const GameAssetArchive& GameWorldAssets::archive(const std::string& name) {
    if (cache_) {
        const auto found = archives_.find(name);
        if (found != archives_.end()) return found->second;
        return archives_.emplace(name, cache_->open(name)).first->second;
    }
    return archives_.try_emplace(name, romfs_, name).first->second;
}

std::vector<Texture> GameWorldAssets::textures(const WorldMaterial& material) {
    const auto source = [&](const WorldTextureSource& reference) {
        auto texture = archive(reference.archive).texture(reference.name);
        if (!texture) throw std::invalid_argument("missing world texture " + reference.archive + '/' + reference.name);
        return std::move(*texture);
    };
    if (material.tint) {
        const auto mask = source(*material.opacity);
        Texture color{mask.width, mask.height, std::vector<uint8_t>(mask.rgba.size())};
        for (size_t i = 0; i < color.rgba.size(); i += 4)
            std::ranges::copy(*material.tint, color.rgba.begin() + i);
        return {apply_opacity(std::move(color), mask)};
    }
    if (!material.color) return {};
    auto color = source(*material.color);
    if (material.channel) {
        const auto channel = std::string_view("RGBA").find(material.channel);
        if (channel == std::string_view::npos) throw std::invalid_argument("invalid world texture channel");
        for (size_t i = 0; i < color.rgba.size(); i += 4) {
            const auto value = color.rgba[i + channel];
            std::fill_n(color.rgba.begin() + i, 3, value);
            color.rgba[i + 3] = 255;
        }
    }
    if (!material.gradient) {
        if (material.opacity) color = apply_opacity(std::move(color), source(*material.opacity));
        return {std::move(color)};
    }
    auto gradient = source(*material.gradient);
    gradient.srgb = gradient.clamp = gradient.repeat_v = true;
    std::vector<Texture> result;
    result.reserve(material.opacity ? 3 : 2);
    result.push_back(std::move(color));
    result.push_back(std::move(gradient));
    if (material.opacity) {
        const auto& reference = *material.opacity;
        auto opacity = source(reference);
        using Mask = std::pair<std::string_view, std::string_view>;
        // These original _op0 masks use implicit mip sampling in the directional depth program.
        constexpr Mask verified_masks[]{
            {"PltTreeCedar", "mPltTreeCedarLeaf_OP"},
            {"PltTreePalm", "mPltTreePalmLeaf_OP"},
            {"PltTreePalm", "mPltTreePalmTrunk_OP"},
            {"PltTreeBamboo", "mPltTreeBambooLeaf_OP"},
        };
        if (std::ranges::find(verified_masks, Mask{reference.archive, reference.name}) != std::end(verified_masks)) {
            const auto* record = archive(reference.archive).archive_->texture(reference.name);
            if (complete_park_room_texture(record, 0x1d01, 0x02020202)) {
                attach_authored_mips(opacity, record);
                opacity.anisotropic_4x = !opacity.lower_mips.empty();
            }
        }
        result.push_back(std::move(opacity));
    }
    return result;
}

const TextureRecord* qualified_structure_albedo(std::string_view archive, std::string_view model_name,
                                                const ModelFile& file, uint64_t model, uint64_t shape,
                                                std::string_view color, const TextureRecord* source) {
    if (!archive.starts_with("Strc") || !model_name.starts_with("Strc") ||
        !complete_park_room_texture(source, 0x1a06, 0x05040302) ||
        !file.field_albedo_sampler(model, shape, color))
        return nullptr;
    return source;
}

static std::optional<Texture> decode_structure_albedo(const TextureRecord* source) {
    if (!source) return std::nullopt;
    try {
        auto texture = decode_park_color_blocks(*source);
        // Preserve the existing display-encoded albedo-only draw.
        texture.srgb = false;
        return texture;
    } catch (const std::invalid_argument&) {
        return std::nullopt;
    }
}

std::optional<rigid_bounds::Bounds> GameWorldAssets::bounds(const WorldMeshRecipe& recipe) {
    if (!recipe.bindings.empty()) return std::nullopt;
    return archive(recipe.archive).mesh_bounds(recipe.model, recipe.shape);
}

Scene GameWorldAssets::decode(const WorldMeshRecipe& recipe) {
    const auto& asset = archive(recipe.archive);
    const ModelFile file(model_member(asset.archive_->members));
    const auto model = file.model_record(recipe.model);
    const auto shape = file.shape_record(model, recipe.shape);
    const auto& requested = recipe.material;
    const TextureRecord* packed = nullptr;
    if (block_albedo_ && recipe.faces == WorldFaces::front && !recipe.blend && !recipe.cutoff &&
        requested.color && requested.color->archive == recipe.archive &&
        !requested.opacity && !requested.gradient && !requested.tint && !requested.channel) {
        packed = qualified_structure_albedo(recipe.archive, recipe.model, file, model, shape,
            requested.color->name, asset.archive_->texture(requested.color->name));
    }
    const auto key = std::pair{requested, packed != nullptr};
    auto material = materials_.find(key);
    if (material == materials_.end()) {
        auto color = decode_structure_albedo(packed);
        std::vector<Texture> images;
        if (color) images.push_back(std::move(*color));
        else images = textures(requested);
        material = materials_.emplace(key, std::move(images)).first;
    }
    Scene scene{};
    scene.textures = material->second;
    auto mesh = file.geometry(model, shape, !scene.textures.empty());
    if (recipe.material.gradient) {
        const auto opacity = recipe.material.opacity ? std::optional{2u} : std::nullopt;
        mesh.foliage = FoliageTextures{0, 1, opacity, opacity && scene.textures[*opacity].anisotropic_4x};
    } else if (!scene.textures.empty()) mesh.texture = 0;
    file.world_skin(mesh, model, shape, recipe.bindings);
    mesh.alpha_cutoff = recipe.cutoff;
    mesh.alpha_blend = recipe.blend;
    mesh.front_faces_only = recipe.front_faces_only;
    // The pinned paper and the cork use different tessellation at nearly the same depth.
    mesh.rigid_wave = bulletin_board(recipe.model) ||
        ((recipe.model.starts_with("Fence") || hall_decoration_assembly(recipe.model)) &&
         file.drum_without_wave(model, shape));
    if (mesh.front_faces_only) mesh.vertex_coverage.assign(mesh.positions.size(), 1.0f);
    if (recipe.faces != WorldFaces::front) reverse_blend_faces(mesh.indices, recipe.faces == WorldFaces::both);
    if (park_surfaces_ && recipe.faces == WorldFaces::front && recipe.material.color &&
        recipe.material.color->archive == recipe.archive && !recipe.material.gradient && !recipe.material.opacity &&
        !recipe.material.tint && !recipe.material.channel)
        asset.attach_park_surface(scene, mesh, recipe.model, recipe.shape, recipe.material.color->name);
    if (recipe.foreground && field_plant(recipe.model) && !mesh.joint_count && !mesh.park_surface &&
        !mesh.alpha_blend && (mesh.texture || mesh.foliage)) {
        // Some variants use the tree-wave material option without a compatible pivot stream.
        try {
            mesh.plant_wind = file.field_plant_wind(model, shape, mesh.positions.size());
        } catch (const std::invalid_argument&) {
        }
    }
    scene.meshes.push_back(std::move(mesh));
    return scene;
}

Scene GameWorldAssets::decode_shadow_companions(const WorldMeshRecipe& recipe) {
    if (!recipe.foreground || !recipe.bindings.empty() || !recipe.shape.starts_with("TrunkBottom__") ||
        !recipe.model.starts_with("PltTreeOak") || recipe.model.ends_with("Node") ||
        (recipe.archive != "PltTreeOak" && recipe.archive != "PltTreeOakSakura" && recipe.archive != "PltTreeOakSnow"))
        return {};

    try {
        const auto& asset = archive(recipe.archive);
        const ModelFile file(model_member(asset.archive_->members));
        const auto model = file.model_record(recipe.model);
        return Scene{.meshes = file.oak_shadow_companions(model, file.shape_record(model, recipe.shape))};
    } catch (const std::invalid_argument&) {
        return {};
    } catch (const std::runtime_error&) {
        return {};
    }
}

namespace {

std::string_view layout_string(Bytes data) {
    const auto zero = std::ranges::find(data, uint8_t{});
    if (zero == data.end()) throw std::invalid_argument("unterminated game layout name");
    return {reinterpret_cast<const char*>(data.data()), static_cast<size_t>(zero - data.begin())};
}

Bytes layout_member(Bytes data, std::string_view name) {
    Bytes result;
    for (const auto& member : archive_members(data)) {
        if (member.name != name) continue;
        if (!result.empty() || member.data.empty()) throw std::invalid_argument("invalid game layout member");
        result = member.data;
    }
    if (result.empty()) throw std::invalid_argument("missing game layout member " + std::string(name));
    return result;
}

constexpr std::array<float, 8> full_picture_uv{0, 0, 1, 0, 0, 1, 1, 1};

}  // namespace

Texture read_indoor_projection_texture(const std::filesystem::path& romfs) {
    const auto archive = load_yaz0_asset(romfs / "Env/GameEnv.szs");
    const auto environment = layout_member(archive, "GameEnv.genvb");
    std::vector<TextureRecord> textures;
    scan_textures(layout_member(environment, "collect.genvres"), textures);
    constexpr std::string_view texture_name = "treeshade";
    const auto source = std::ranges::find(textures, texture_name, &TextureRecord::name);
    if (source == textures.end() || std::ranges::count(textures, texture_name, &TextureRecord::name) != 1)
        throw std::invalid_argument("expected one Indoor projection texture");
    const auto& file = source->file;
    const auto info = source->info;
    const auto levels = file.u16(info + 0x16);
    if (file.u32(info + 0x1c) != 0x1d01 || file.u32(info + 0x58) != 0x02020202 ||
        file.u32(info + 0x24) != 2048 || file.u32(info + 0x28) != 2048 || levels != 12 ||
        file.u16(info + 0x18) != 1)
        throw std::invalid_argument("unsupported Indoor projection texture layout");

    // The Indoor prjshd binding samples red, with linear filtering inside the nearest mip and repeat wrapping.
    auto [width, height, blocks] = untile_base_level(*source, 4, 8);
    Texture texture{.width = width, .height = height, .rgba = std::move(blocks), .bc4 = true};
    texture.lower_mips.reserve(levels - 1);
    for (uint32_t level = 1; level < levels; ++level)
        texture.lower_mips.push_back(untile_level(*source, 4, 8, 0, level).bytes);
    return texture;
}

struct GameLayout::Archive {
    Archive(const std::filesystem::path& romfs, std::string_view name)
        : bytes(load_archive(romfs, name, "Layout")), sarc(layout_member(bytes, std::string(name) + ".arc")),
          file(layout_member(sarc, "blyt/" + std::string(name) + ".bflyt")) {
        if (!file.is(0, "FLYT") || file.u16(4) != 0xfeff || file.u16(6) != 20 || file.u32(12) != file.size())
            throw std::invalid_argument("unsupported authored layout header");
        uint64_t offset = 20;
        for (uint32_t i = 0; i < file.u16(16); ++i) {
            const auto size = file.u32(offset + 4);
            if (size < 8) throw std::invalid_argument("invalid authored layout block size");
            blocks.emplace_back(file.bytes(offset, size));
            offset += size;
        }
        if (offset != file.size()) throw std::invalid_argument("invalid authored layout block count");
    }

    BinaryView block(std::string_view tag, std::string_view pane = {}) const {
        std::optional<BinaryView> match;
        constexpr std::string_view pane_tags[]{"pan1", "pic1", "txt1", "prt1", "bnd1", "wnd1"};
        for (const auto& current : blocks) {
            if (!tag.empty() && !current.is(0, tag)) continue;
            if (!pane.empty()) {
                if (!std::ranges::any_of(pane_tags, [&](auto kind) { return current.is(0, kind); })) continue;
                if (layout_string(current.bytes(12, 24)) != pane) continue;
            }
            if (match) throw std::invalid_argument("duplicate authored layout block");
            match = current;
        }
        if (!match) throw std::invalid_argument("missing authored layout block " + std::string(pane.empty() ? tag : pane));
        return *match;
    }

    const std::vector<uint8_t> bytes;
    Bytes sarc;
    BinaryView file;
    std::vector<BinaryView> blocks;
};

static std::vector<uint8_t> read_scalable_font(const std::filesystem::path& romfs, std::string_view font_name,
                                              uint32_t signature) {
    const auto data = load_zstd_asset(romfs / "Font/ScalableFont.sarc.zs");
    const auto members = archive_members(data);
    const auto font = std::ranges::find(members, font_name, &ArchiveMember::name);
    if (font == members.end() || font->data.size() < 12 || font->data.size() % 4)
        throw std::invalid_argument("missing or invalid authored scalable font");
    const BinaryView wrapped(font->data);
    const uint32_t key = wrapped.u32(0) ^ 0x18029a7fu;
    const uint32_t length_word = wrapped.u32(4) ^ key;
    const uint32_t length = ((length_word & 0xff) << 24) | ((length_word & 0xff00) << 8) |
                            ((length_word & 0xff0000) >> 8) | (length_word >> 24);
    if (length < 12 || length > wrapped.size() - 8 || wrapped.size() - 8 - length > 3)
        throw std::invalid_argument("invalid authored scalable font length");
    std::vector<uint8_t> decoded(length);
    for (size_t start = 0; start < length; start += 4) {
        const auto word = wrapped.u32(8 + start) ^ key;
        const auto remaining = std::min<size_t>(4, length - start);
        for (size_t i = 0; i < remaining; ++i) decoded[start + i] = static_cast<uint8_t>(word >> (8 * i));
    }
    if (BinaryView(decoded).u32(0) != signature)
        throw std::invalid_argument("unexpected authored scalable font signature");
    return decoded;
}

std::vector<uint8_t> read_bell_number_font(const std::filesystem::path& romfs) {
    return read_scalable_font(romfs, "nintendoP_Seurat-B.bfttf", 0x00000100u);
}

std::vector<uint8_t> read_dialogue_font(const std::filesystem::path& romfs) {
    return read_scalable_font(romfs, "nintendoP_RodinNTLG-EB_003_Park.bfotf", 0x4f54544fu);  // OTTO
}

std::vector<uint8_t> read_button_guide_font(const std::filesystem::path& romfs) {
    return read_scalable_font(romfs, "ParkExt.bfttf", 0x00000100u);
}

RoadPickerArtwork read_road_picker_artwork(const std::filesystem::path& romfs) {
    const auto panel = load_archive(romfs, "Road", "Layout");
    const auto tiles = load_archive(romfs, "LRoadTex", "Layout");
    const auto permits = load_archive(romfs, "LRoadCreationSelectBtn", "Layout");
    const auto buttons = load_archive(romfs, "LRoadSelectBtn", "Layout");
    const auto cursor = load_archive(romfs, "LCursor", "Layout");
    const auto label = load_archive(romfs, "LPocketBalloonStr", "Layout");
    const auto guide = load_archive(romfs, "LKeyGuideParts", "Layout");
    std::vector<TextureRecord> records;
    scan_textures(layout_member(layout_member(panel, "Road.arc"), "timg/__Combined.bntx"), records);
    scan_textures(layout_member(layout_member(tiles, "LRoadTex.arc"), "timg/__Combined.bntx"), records);
    scan_textures(layout_member(layout_member(permits, "LRoadCreationSelectBtn.arc"), "timg/__Combined.bntx"), records);
    scan_textures(layout_member(layout_member(buttons, "LRoadSelectBtn.arc"), "timg/__Combined.bntx"), records);
    scan_textures(layout_member(layout_member(cursor, "LCursor.arc"), "timg/__Combined.bntx"), records);
    scan_textures(layout_member(layout_member(label, "LPocketBalloonStr.arc"), "timg/__Combined.bntx"), records);
    scan_textures(layout_member(layout_member(guide, "LKeyGuideParts.arc"), "timg/__Combined.bntx"), records);

    const auto texture = [&](std::string_view name, uint32_t encoding, uint32_t swizzle) -> const TextureRecord& {
        const auto record = std::ranges::find(records, name, &TextureRecord::name);
        if (record == records.end() || record->file.u32(record->info + 0x1c) != encoding ||
            record->file.u32(record->info + 0x58) != swizzle || record->file.u16(record->info + 0x18) != 1 ||
            record->file.u32(record->info + 0x24) > 1024 || record->file.u32(record->info + 0x28) > 512)
            throw std::invalid_argument("invalid authored road picker texture " + std::string(name));
        return *record;
    };
    const auto mask = [&](std::string_view name) {
        return tint_opacity(decode_color(texture(name, 0x1d01, 0x02010101), false), {1, 1, 1});
    };
    const auto color = [&](std::string_view name, uint32_t encoding, uint32_t side) {
        auto [width, height, blocks] = untile_base_level(texture(name, encoding, 0x05040302), side, 16);
        Texture result{width, height, std::vector<uint8_t>(size_t(width) * height * 4)};
        if (nx::nvn::astc_decode_image(blocks.data(), width, height, 1, side, side, true, result.rgba.data()))
            throw std::invalid_argument("invalid authored road picker ASTC block " + std::string(name));
        return result;
    };
    const auto gradient = [&](std::string_view name) {
        auto [width, height, source] = untile_base_level(texture(name, 0x0701, 0x01040302), 1, 2);
        Texture result{width, height, std::vector<uint8_t>(size_t(width) * height * 4, 255)};
        for (size_t i = 0; i < size_t(width) * height; ++i) {
            const auto packed = uint32_t(source[2*i]) | (uint32_t(source[2*i+1]) << 8);
            result.rgba[4*i] = uint8_t(((packed >> 11) & 31) * 255 / 31);
            result.rgba[4*i+1] = uint8_t(((packed >> 5) & 63) * 255 / 63);
            result.rgba[4*i+2] = uint8_t((packed & 31) * 255 / 31);
        }
        return result;
    };

    RoadPickerArtwork out{};
    out.panel = mask("RoadBase^s");
    out.tile_mask = mask("RoadMask^s");
    out.permit_base = mask("RoadCreationBaseL^s");
    out.label_cap = mask("ItemBalloonBase^s");
    out.label_beak = mask("BalloonBeakBlur^s");
    out.guide_cap = mask("CmnGuideCorner^s");
    out.locked_dot = mask("Maru64_00^s");
    out.cursor = color("Cursor_00^w", 0x2d06, 4);
    constexpr std::array paths{"mGrass_AlbGry^_A", "mRoadSoil_AlbGry^_A", "RoadTexC^_A", "RoadTexD^_A",
                               "RoadTexE^_A", "RoadTexF^_A", "RoadTexG^_A", "RoadTexH^_A", "RoadTexI^_A",
                               "RoadMyDesignIcon^_A"};
    for (size_t i = 0; i < paths.size(); ++i) out.icons[i] = color(paths[i], 0x3106, 6);
    out.icons[10] = color("RoadCreationIconRiver^w", 0x2d06, 4);
    out.icons[11] = color("RoadCreationIconCriff^w", 0x2d06, 4);
    out.gradients = {gradient("mGrass_Grd^h"), gradient("mRoadSoil_Grd^h")};
    out.occlusion = {decode_color(texture("mGrass_Ocl^r", 0x1d01, 0x01020202), false),
                     decode_color(texture("mRoadSoil_Ocl^r", 0x1d01, 0x01020202), false)};
    return out;
}

NookPhoneArtwork read_nook_phone_artwork(const std::filesystem::path& romfs, std::span<const std::string_view> icons) {
    std::vector<TextureRecord> records;
    // Texture records hold views into these four original archives.
    const std::array archives{load_archive(romfs, "MenuDevice", "Layout"),
                             load_archive(romfs, "LMenuDeviceBtn", "Layout"),
                             load_archive(romfs, "LMenuDeviceIndicator", "Layout"),
                             load_archive(romfs, "LCursor", "Layout")};
    constexpr std::array names{"MenuDevice.arc", "LMenuDeviceBtn.arc", "LMenuDeviceIndicator.arc", "LCursor.arc"};
    for (size_t i = 0; i < archives.size(); ++i)
        scan_textures(layout_member(layout_member(archives[i], names[i]), "timg/__Combined.bntx"), records);

    const auto texture = [&](std::string_view name) -> const TextureRecord& {
        const auto entry = std::ranges::find(records, name, &TextureRecord::name);
        if (entry == records.end() || entry->file.u16(entry->info + 0x18) != 1 ||
            entry->file.u32(entry->info + 0x24) > 600 || entry->file.u32(entry->info + 0x28) > 600)
            throw std::invalid_argument("invalid authored phone texture " + std::string(name));
        return *entry;
    };
    const auto mask = [&](std::string_view name) {
        const auto& record = texture(name);
        if (record.file.u32(record.info + 0x1c) != 0x1d01 || record.file.u32(record.info + 0x58) != 0x02010101)
            throw std::invalid_argument("invalid authored phone mask " + std::string(name));
        return tint_opacity(decode_color(record, false), {1, 1, 1});
    };
    const auto color = [&](std::string_view name) {
        const auto& record = texture(name);
        const auto format = record.file.u32(record.info + 0x1c);
        constexpr std::array<std::array<uint32_t, 2>, 5> block_sizes{{{4, 4}, {5, 4}, {5, 5}, {6, 5}, {6, 6}}};
        if (format < 0x2d06 || format > 0x3106 || (format & 0xff) != 6 ||
            record.file.u32(record.info + 0x58) != 0x05040302)
            throw std::invalid_argument("invalid authored phone color texture " + std::string(name));
        const auto [block_width, block_height] = block_sizes[(format >> 8) - 0x2d];
        auto [width, height, blocks] = untile_base_level(record, block_width, 16, block_height);
        Texture result{width, height, std::vector<uint8_t>(size_t(width) * height * 4)};
        if (nx::nvn::astc_decode_image(blocks.data(), width, height, 1, block_width, block_height, true, result.rgba.data()))
            throw std::invalid_argument("invalid authored phone ASTC block " + std::string(name));
        return result;
    };

    NookPhoneArtwork out{mask("DeviceBase^s"), mask("DeviceBtnBase^s"), color("Cursor_00^w"),
                         color("DeviceBadge^_A"), mask("DevicePict00^s"), mask("DevicePict01^s"),
                         mask("Maru64_00^s"), {}};
    out.icons.reserve(icons.size());
    for (const auto name : icons) out.icons.push_back(color(name));
    return out;
}

PocketArtwork read_pocket_artwork(const std::filesystem::path& romfs) {
    const std::array archives{load_archive(romfs, "PocketMenu", "Layout"),
                             load_archive(romfs, "LPocketBtn", "Layout"),
                             load_archive(romfs, "LCursor", "Layout"),
                             load_archive(romfs, "LPocketSelWinPlayer", "Layout"),
                             load_archive(romfs, "LPocketMenuBellBtn", "Layout"),
                             load_archive(romfs, "LPocketMenuChgClothBtn", "Layout"),
                             load_archive(romfs, "LPocketBalloon", "Layout")};
    constexpr std::array names{"PocketMenu.arc", "LPocketBtn.arc", "LCursor.arc", "LPocketSelWinPlayer.arc",
                               "LPocketMenuBellBtn.arc", "LPocketMenuChgClothBtn.arc", "LPocketBalloon.arc"};
    std::array<std::vector<TextureRecord>, names.size()> textures;
    for (size_t i = 0; i < archives.size(); ++i)
        scan_textures(layout_member(layout_member(archives[i], names[i]), "timg/__Combined.bntx"), textures[i]);

    const auto find = [&](size_t archive, std::string_view name, uint32_t format, uint32_t channels) -> const TextureRecord& {
        const auto& records = textures[archive];
        const auto entry = std::ranges::find(records, name, &TextureRecord::name);
        if (entry == records.end() || entry->file.u16(entry->info + 0x18) != 1 ||
            entry->file.u32(entry->info + 0x1c) != format || entry->file.u32(entry->info + 0x58) != channels ||
            entry->file.u32(entry->info + 0x24) > 640 || entry->file.u32(entry->info + 0x28) > 640)
            throw std::invalid_argument("invalid authored pocket texture " + std::string(name));
        return *entry;
    };
    const auto mask = [&](size_t archive, std::string_view name) {
        return tint_opacity(decode_color(find(archive, name, 0x1d01, 0x02010101), false), {1, 1, 1});
    };
    const auto color = [&](size_t archive, std::string_view name, uint32_t format, uint32_t block) {
        const auto& record = find(archive, name, format, 0x05040302);
        auto [width, height, linear] = untile_base_level(record, block, 16);
        Texture image{width, height, std::vector<uint8_t>(size_t(width) * height * 4)};
        if (nx::nvn::astc_decode_image(linear.data(), width, height, 1, block, block, true, image.rgba.data()))
            throw std::invalid_argument("invalid authored pocket ASTC texture " + std::string(name));
        return image;
    };
    return {{mask(0, "PocketMenuBaseA^s"), mask(0, "PocketMenuBaseC^s"), mask(0, "PocketMenuBaseB^s")},
            mask(1, "Maru128_00^s"), color(1, "PocketMenuEquipIcon^_A", 0x3106, 6),
            color(2, "Cursor_00^w", 0x2d06, 4), mask(3, "SelWinBase4S^s"),
            mask(4, "PocketMenuBellBaseCorner^s"), color(4, "IconBell^w", 0x2d06, 4),
            mask(5, "PocketMenuClthBaseCorner^s"), mask(5, "IconCatClothes^s"), mask(6, "ItemBalloonBase^s")};
}

Texture read_reaction_wheel_atlas(const std::filesystem::path& romfs) {
    using namespace reaction_atlas;
    Texture atlas{width, height, std::vector<uint8_t>(size_t(width) * height * 4), false, true};
    const auto find = [](const std::vector<TextureRecord>& records, std::string_view name, Cell cell,
                         uint32_t format, uint32_t channels) -> const TextureRecord& {
        const auto match = std::ranges::find(records, name, &TextureRecord::name);
        if (match == records.end() || match->file.u16(match->info + 0x18) != 1 ||
            match->file.u32(match->info + 0x1c) != format || match->file.u32(match->info + 0x24) != cell.width ||
            match->file.u32(match->info + 0x28) != cell.height || match->file.u32(match->info + 0x58) != channels)
            throw std::invalid_argument("invalid authored reaction wheel texture " + std::string(name));
        return *match;
    };
    const auto paint = [&](Cell cell, std::span<const uint8_t> pixels) {
        for (size_t y = 0; y < cell.height; ++y) {
            const auto source = pixels.subspan(y * cell.width * 4, cell.width * 4);
            const auto offset = ((cell.y + y) * width + cell.x) * 4;
            std::ranges::copy(source, atlas.rgba.begin() + offset);
        }
    };
    const auto button = load_archive(romfs, "LRingMenuSignsBtn", "Layout");
    std::vector<TextureRecord> button_textures;
    scan_textures(layout_member(layout_member(button, "LRingMenuSignsBtn.arc"), "timg/__Combined.bntx"),
                  button_textures);
    const auto mask = [&](Cell cell, std::string_view name) {
        const auto& record = find(button_textures, name, cell, 0x1d01, 0x02010101);
        paint(cell, tint_opacity(decode_color(record, false), {1, 1, 1}).rgba);
    };
    mask(cloud, "RingMenuSignBase^s");
    mask(empty, "RingMenuSignIconInv^s");
    mask(bubble_dot, "ItemBalloonCircle^s");
    for (unsigned reaction = 0; reaction < names.size(); ++reaction) {
        const auto name = names[reaction];
        if (name.empty()) continue;
        const auto asset = load_archive(romfs, "Layout_ManpuIcon_" + std::string(name));
        std::vector<TextureRecord> records;
        scan_textures(model_member(archive_members(asset)), records);
        const auto cell = icon(reaction);
        const auto& record = find(records, name, cell, 0x2d06, 0x05040302);
        auto [w, h, blocks] = untile_base_level(record, 4, 16);
        std::vector<uint8_t> pixels(size_t(w) * h * 4);
        if (nx::nvn::astc_decode_image(blocks.data(), w, h, 1, 4, 4, true, pixels.data()))
            throw std::invalid_argument("invalid authored reaction icon ASTC block " + std::string(name));
        paint(cell, pixels);
    }
    return atlas;
}

Texture read_reaction_list_atlas(const std::filesystem::path& romfs) {
    using namespace reaction_list_atlas;
    const auto read = [&](std::string_view archive, std::string_view name, uint32_t width, uint32_t height,
                          bool gray_alpha = false) {
        const auto bytes = load_archive(romfs, archive, "Layout");
        const auto nested = layout_member(bytes, std::string(archive) + ".arc");
        std::vector<TextureRecord> textures;
        scan_textures(layout_member(nested, "timg/__Combined.bntx"), textures);
        const auto art = std::ranges::find(textures, name, &TextureRecord::name);
        if (art == textures.end() || art->file.u16(art->info + 0x18) != 1 ||
            art->file.u32(art->info + 0x24) != width || art->file.u32(art->info + 0x28) != height ||
            art->file.u32(art->info + 0x1c) != (gray_alpha ? 0x1e01u : 0x1d01u) ||
            art->file.u32(art->info + 0x58) != (gray_alpha ? 0x03020202u : 0x02010101u))
            throw std::invalid_argument("invalid authored reaction list texture " + std::string(name));
        return decode_color(*art, false);
    };
    Texture atlas{width, height, std::vector<uint8_t>(size_t(width) * height * 4), false, true};
    const auto pixel = [&](Cell cell, unsigned x, unsigned y) {
        return atlas.rgba.begin() + ((size_t(cell.y) + y) * width + cell.x + x) * 4;
    };
    const auto mask = [&](Cell cell, const Texture& source, bool mirror_u = false, bool mirror_v = false) {
        for (unsigned y = 0; y < cell.height; ++y) {
            const auto row = mirror_v ? std::min(y, cell.height - 1 - y) : y;
            for (unsigned x = 0; x < cell.width; ++x) {
                const auto column = mirror_u ? std::min(x, cell.width - 1 - x) : x;
                const std::array<uint8_t, 4> rgba{255, 255, 255, source.rgba[(size_t(row) * source.width + column) * 4]};
                std::ranges::copy(rgba, pixel(cell, x, y));
            }
        }
    };
    const auto badge = [&](Cell cell, const Texture& source, std::array<uint8_t, 3> edge,
                           std::array<uint8_t, 3> fill) {
        for (unsigned y = 0; y < cell.height; ++y) {
            for (unsigned x = 0; x < cell.width; ++x) {
                const auto* channels = &source.rgba[(size_t(y) * source.width + x) * 4];
                auto rgba = pixel(cell, x, y);
                for (size_t c = 0; c < edge.size(); ++c) {
                    const float linear = std::lerp(float(edge[c]), float(fill[c]), channels[0] / 255.f) / 255.f;
                    const float display = linear <= .0031308f ? linear * 12.92f : 1.055f * std::pow(linear, 1.f / 2.4f) - .055f;
                    rgba[c] = uint8_t(std::lround(display * 255.f));
                }
                rgba[3] = channels[1];
            }
        }
    };
    mask(panel, read("ListSigns", "PocketMenuBaseB^s", panel.width / 2, panel.height), true);
    mask(arrow, read("LListSignsLR", "ListSignsArrow^s", arrow.width, arrow.height / 2), false, true);
    for (unsigned y = 0; y < arrow.height; ++y) for (unsigned x = 0; x < arrow.width; ++x)
        std::copy_n(pixel(arrow, arrow.width - 1 - x, y), 4, pixel(left_arrow, x, y));
    mask(empty, read("LListSignsBtn", "Maru64_00^s", empty.width, empty.height));
    mask(cloud_dot, read("ListSigns", "Ef_SmokeSphere^s", cloud_dot.width, cloud_dot.height));
    badge(favorite, read("LListSignsBtn", "PocketMenuFavoriteMark^t", favorite.width, favorite.height, true),
          {255, 255, 255}, {255, 148, 0});
    badge(unread, read("LCmnNewBadge", "DeviceBadge^t", unread.width, unread.height, true),
          {234, 227, 199}, {255, 24, 18});
    return atlas;
}

namespace {
Texture decode_menu_astc(const TextureRecord& record);
}

Texture read_diy_recipe_atlas(const std::filesystem::path& romfs) {
    namespace diy = diy_recipe_atlas;
    using Pixel = std::array<uint8_t, 4>;
    using Rgb = std::array<uint8_t, 3>;
    Texture atlas{diy::width, diy::height, std::vector<uint8_t>(size_t(diy::width) * diy::height * 4), false, true};
    const auto read = [&](std::string_view archive, const auto& visit) {
        const auto bytes = load_archive(romfs, archive, "Layout");
        const auto content = layout_member(bytes, std::string(archive) + ".arc");
        std::vector<TextureRecord> textures;
        scan_textures(layout_member(content, "timg/__Combined.bntx"), textures);
        visit([&](std::string_view name, uint32_t format = 0x1d01) {
            const auto found = std::ranges::find(textures, name, &TextureRecord::name);
            if (found == textures.end() || found->file.u32(found->info + 0x1c) != format ||
                found->file.u16(found->info + 0x18) != 1)
                throw std::invalid_argument("invalid authored DIY texture " + std::string(name));
            return format == 0x2d06 || format == 0x3a06 ? decode_menu_astc(*found) : decode_color(*found, false);
        });
    };
    const auto sample = [](const Texture& src, float u, float v, unsigned channel = 0) {
        const auto x = std::min(unsigned(u * src.width), src.width - 1);
        const auto y = std::min(unsigned(v * src.height), src.height - 1);
        return src.rgba[(size_t(y) * src.width + x) * 4 + channel];
    };
    const auto display = [](Rgb linear, uint8_t alpha) {
        Pixel rgba{0, 0, 0, alpha};
        for (unsigned c = 0; c < linear.size(); ++c) {
            const auto f = linear[c] / 255.f;
            rgba[c] = uint8_t(std::lround(255.f * (f <= .0031308f ? 12.92f * f : 1.055f * std::pow(f, 1.f / 2.4f) - .055f)));
        }
        return rgba;
    };
    const auto paint = [&](diy::Cell cell, const auto& pixel) {
        const int width = cell.width, height = cell.height;
        for (int y = -1; y <= height; ++y) {
            for (int x = -1; x <= width; ++x) {
                const auto value = pixel((std::clamp(x, 0, width - 1) + .5f) / width,
                                         (std::clamp(y, 0, height - 1) + .5f) / height);
                std::ranges::copy(value, atlas.rgba.begin() + ((size_t(cell.y) + y) * diy::width + cell.x + x) * 4);
            }
        }
    };
    const auto paint_mask = [&](diy::Cell cell, const Texture& mask, Rgb color) {
        const auto tint = display(color, 255);
        paint(cell, [&](float u, float v) {
            auto pixel = tint;
            pixel[3] = sample(mask, u, v);
            return pixel;
        });
    };
    const auto paint_mirrored_mask = [&](diy::Cell cell, const Texture& mask) {
        paint(cell, [&](float u, float v) {
            return Pixel{255, 255, 255, sample(mask, 2.f * std::min(u, 1.f - u), v)};
        });
    };
    read("MenuRecipe", [&](const auto& texture) {
        const auto noise = texture("TexPaper^r");
        paint(diy::background, [&](float u, float v) {
            const auto grain = sample(noise, u, v) / 64;
            return display({uint8_t(213 + grain), uint8_t(196 + grain), uint8_t(143 + grain)}, 255);
        });
        paint_mask(diy::paper, noise, {255, 255, 255});
        paint_mask(diy::divider, texture("WorkBenchDotLineBold^s"), {62, 28, 5});
        const auto corner = texture("CmnCategoryBase_L^s");
        const auto center = texture("CmnCategoryBase_C^s");
        const auto tab_color = display({181, 127, 48}, 255);
        paint(diy::tab_bar, [&](float u, float v) {
            const auto mirrored = std::min(u, 1.f - u);
            auto pixel = tab_color;
            pixel[3] = mirrored < .22f ? sample(corner, mirrored / .22f, v) : sample(center, .5f, v);
            return pixel;
        });
    });
    read("LRecipeCategory", [&](const auto& texture) {
        for (unsigned i = 0; i < diy::category_textures.size(); ++i)
            paint_mask(diy::category(i), texture(diy::category_textures[i]), {255, 255, 255});
        const auto corner = texture("CmnGuideCorner^s");
        const auto color = display({255, 241, 195}, 255);
        paint(diy::tab_label, [&](float u, float v) {
            auto pixel = color;
            pixel[3] = sample(corner, 2 * std::min(u, 1.f - u), v);
            return pixel;
        });
    });
    read("LRecipeBtn", [&](const auto& texture) {
        const auto corner = texture("WorkBenchCardCornerR12^s");
        const auto normal = texture("WorkBenchCardPatternA^r");
        const auto cooking = texture("KitchenCardPatternRecipe^r");
        const auto tapestry = texture("WorkBenchCardPatternTapa^r");
        const auto card = [&](diy::Card kind, const Texture& pattern, Rgb color) {
            paint(diy::card(kind), [&](float u, float v) {
                const auto light = sample(pattern, u, v) / 18;
                auto tint = color;
                for (auto& channel : tint) channel = uint8_t(std::min(255, int(channel) + light));
                const auto x = std::min(u, 1.f - u), y = std::min(v, 1.f - v);
                const auto alpha = x < .064f && y < .044f ? sample(corner, x / .064f, y / .044f) : uint8_t{255};
                return display(tint, alpha);
            });
        };
        card(diy::Card::diy, normal, {216, 164, 97});
        card(diy::Card::cooking, cooking, {219, 206, 193});
        card(diy::Card::tapestry, tapestry, {182, 177, 170});
        card(diy::Card::nook, normal, {168, 207, 115});
        paint(diy::workbench_card, [&](float u, float v) {
            const auto x = std::min(u, 1.f - u), y = std::min(v, 1.f - v);
            const auto alpha = x < .064f && y < .044f ? sample(corner, x / .064f, y / .044f) : uint8_t{255};
            const auto grain = uint8_t(238 + sample(normal, u, v) / 18);
            return Pixel{grain, grain, grain, alpha};
        });
        paint_mask(diy::can_make, texture("IconCatCanMake_64^s"), {40, 31, 11});
        paint_mask(diy::can_cook, texture("IconCatCanMakeKitchen_64^s"), {40, 31, 11});
        paint_mask(diy::new_left, texture("WorkBenchNewBaseL^s"), {255, 255, 255});
        paint_mask(diy::new_right, texture("WorkBenchNewBaseR^s"), {255, 255, 255});
        const auto star = texture("PocketMenuFavoriteMark^t", 0x1e01);
        paint(diy::favorite, [&](float u, float v) {
            const auto gray = sample(star, u, v);
            return Pixel{gray, gray, gray, sample(star, u, v, 1)};
        });
    });
    read("WorkBenchBG", [&](const auto& texture) {
        const auto wood = texture("WorkBenchBG^_J", 0x3a06);
        paint(diy::workbench_wood, [&](float u, float v) {
            return Pixel{sample(wood, u, v), sample(wood, u, v, 1), sample(wood, u, v, 2), 255};
        });
        const auto preview = texture("WorkBenchInfoBG2^w", 0x2d06);
        paint(diy::craft_preview, [&](float u, float v) {
            return Pixel{sample(preview, u, v), sample(preview, u, v, 1), sample(preview, u, v, 2), sample(preview, u, v, 3)};
        });
    });
    read("WorkBenchInfo", [&](const auto& texture) {
        const auto corner = texture("WorkBenchInfoCorner100Mask^r");
        paint(diy::craft_detail, [&](float u, float v) {
            const float x = std::min(u, 1.f - u) / .068f, y = std::min(v, 1.f - v) / .121f;
            const auto alpha = x < 1.f && y < 1.f ? sample(corner, x, y) : uint8_t{255};
            return Pixel{255, 255, 255, alpha};
        });
    });
    read("LWorkBenchMakeBtn", [&](const auto& texture) {
        paint_mirrored_mask(diy::craft_button, texture("WorkBenchCraftBtnCorner^s"));
        paint_mirrored_mask(diy::craft_quantity, texture("WorkBenchCraftBtnCornerRplusMask^s"));
    });
    read("CmnDialog", [&](const auto& texture) {
        paint_mirrored_mask(diy::craft_confirm, texture("CmnDialogWinBase^s"));
    });
    read("LBtnListNumInput", [&](const auto& texture) {
        const auto corner = texture("Corner_00^s");
        paint(diy::quantity_picker, [&](float u, float v) {
            const float x = std::min(u, 1.f - u) / .23f, y = std::min(v, 1.f - v) / .21f;
            const auto alpha = x < 1.f && y < 1.f ? sample(corner, x, y) : uint8_t{255};
            return Pixel{255, 255, 255, alpha};
        });
    });
    read("LNumInputArrowBtn", [&](const auto& texture) {
        const auto arrow = texture("BtnListCenterFrameArrow^s");
        paint_mask(diy::quantity_up, arrow, {255, 255, 255});
        paint(diy::quantity_down, [&](float u, float v) {
            return Pixel{255, 255, 255, sample(arrow, u, 1.f - v)};
        });
    });
    const GameLayout cursor_layout(romfs, "LCursor");
    for (const auto& [pane, cell] : std::array{std::pair{"P_Cursor_00", diy::cursor}, std::pair{"P_Side_00", diy::side_cursor}}) {
        const auto cursor = cursor_layout.art(pane, GameLayoutArt::full_map_picture);
        paint(cell, [&](float u, float v) {
            const auto offset = (size_t(v * cursor.height) * cursor.width + unsigned(u * cursor.width)) * 4;
            return Pixel{cursor.rgba[offset], cursor.rgba[offset + 1], cursor.rgba[offset + 2], cursor.rgba[offset + 3]};
        });
    }
    paint(diy::solid, [](float, float) { return Pixel{255, 255, 255, 255}; });
    return atlas;
}

namespace {

Texture decode_menu_astc(const TextureRecord& record) {
    const auto format = record.file.u32(record.info + 0x1c);
    constexpr std::array<std::array<uint32_t, 2>, 14> blocks{{
        {4, 4}, {5, 4}, {5, 5}, {6, 5}, {6, 6}, {8, 5}, {8, 6}, {8, 8},
        {10, 5}, {10, 6}, {10, 8}, {10, 10}, {12, 10}, {12, 12},
    }};
    if (format < 0x2d06 || format > 0x3a06 || (format & 0xff) != 6)
        throw std::invalid_argument("unsupported authored menu ASTC format");
    const auto [block_width, block_height] = blocks[(format >> 8) - 0x2d];
    auto [width, height, bytes] = untile_base_level(record, block_width, 16, block_height);
    Texture texture{width, height, std::vector<uint8_t>(size_t(width) * height * 4), false, true};
    if (nx::nvn::astc_decode_image(bytes.data(), width, height, 1, block_width, block_height, true, texture.rgba.data()))
        throw std::invalid_argument("invalid authored menu ASTC image");
    return texture;
}

void paint_menu_layout_artwork(const std::filesystem::path& romfs, Texture& atlas,
                               std::span<const layout_atlas::Artwork> entries) {
    const auto width = atlas.width, height = atlas.height;
    std::string_view current;
    std::vector<uint8_t> data;
    std::vector<TextureRecord> records;
    for (const auto& artwork : entries) {
        if (current != artwork.archive) {
            current = artwork.archive;
            records.clear();
            data = load_archive(romfs, current, "Layout");
            const auto content = layout_member(data, std::string(current) + ".arc");
            scan_textures(layout_member(content, "timg/__Combined.bntx"), records);
        }
        const auto record = std::ranges::find(records, artwork.name, &TextureRecord::name);
        if (record == records.end() || record->file.u16(record->info + 0x18) != 1)
            throw std::invalid_argument("missing authored menu image " + std::string(artwork.name));
        const auto format = record->file.u32(record->info + 0x1c);
        const auto swizzle = record->file.u32(record->info + 0x58);
        const auto image = format == 0x1a06 || format == 0x1c06 || format == 0x1d01 || format == 0x1e01 || format == 0x0201 ?
            decode_color(*record, false) : decode_menu_astc(*record);
        const auto [x, y, cell_width, cell_height] = artwork.cell;
        if (!x || !y || x + cell_width >= width || y + cell_height >= height)
            throw std::invalid_argument("runtime menu artwork exceeds its atlas");
        for (int row = -1; row <= int(cell_height); ++row) {
            const auto sy = unsigned(std::clamp(row, 0, int(cell_height) - 1)) * image.height / cell_height;
            for (int col = -1; col <= int(cell_width); ++col) {
                auto sample = unsigned(std::clamp(col, 0, int(cell_width) - 1));
                if (artwork.mirrored) sample = cell_width - 1 - sample;
                const auto sx = sample * image.width / cell_width;
                const auto* original = &image.rgba[(size_t(sy) * image.width + sx) * 4];
                auto* pixel = &atlas.rgba[((size_t(y + row) * atlas.width) + x + col) * 4];
                if (artwork.light_paper) {
                    std::fill_n(pixel, 3, uint8_t(240 + original[0] / 18));
                    pixel[3] = 255;
                } else if (artwork.intensity_alpha || swizzle == 0x02010101) {
                    std::fill_n(pixel, 3, 255);
                    pixel[3] = original[0];
                } else if (swizzle == 0x03020202) {
                    std::fill_n(pixel, 3, original[0]);
                    pixel[3] = original[1];
                } else {
                    std::copy_n(original, 4, pixel);
                }
            }
        }
    }
}

Texture read_menu_layout_atlas(const std::filesystem::path& romfs, unsigned width, unsigned height,
                               std::span<const layout_atlas::Artwork> entries) {
    Texture atlas{width, height, std::vector<uint8_t>(size_t(width) * height * 4), false, true};
    paint_menu_layout_artwork(romfs, atlas, entries);
    return atlas;
}

}

void paint_nook_phone_wipe_artwork(const std::filesystem::path& romfs, Texture& atlas) {
    using namespace phone_atlas;
    if (atlas.width != width || atlas.height != height)
        throw std::invalid_argument("invalid phone atlas extent for original device wipe art");
    const auto cell = [](Cell source) {
        return layout_atlas::Cell{source.x, source.y, source.width, source.height};
    };
    std::array<layout_atlas::Artwork, wipe_icons.size() + wipe_effects.size()> entries;
    for (size_t i = 0; i < wipe_icons.size(); ++i)
        entries[i] = {i < 13 ? "WipeDevice" : "WipeDeviceLoad", wipe_icons[i], cell(wipe_icon(static_cast<unsigned>(i)))};
    for (size_t i = 0; i < wipe_effects.size(); ++i)
        entries[wipe_icons.size() + i] = {"WipeDevice", wipe_effects[i], cell(wipe_effect(static_cast<unsigned>(i)))};
    paint_menu_layout_artwork(romfs, atlas, entries);
    for (unsigned row = wipe_solid.y - 1; row <= wipe_solid.y + 1; ++row)
        std::fill_n(atlas.rgba.begin() + (size_t(row) * width + wipe_solid.x - 1) * 4, 12, uint8_t{255});
}

Texture read_critterpedia_atlas(const std::filesystem::path& romfs) {
    namespace book = critterpedia_atlas;
    return read_menu_layout_atlas(romfs, book::width, book::height, book::artwork);
}

namespace {

void mirror_menu_atlas_rows(Texture& atlas, layout_atlas::Cell cell) {
    const auto row = [&](unsigned y) { return atlas.rgba.begin() + ((size_t(y) * atlas.width) + cell.x - 1) * 4; };
    for (unsigned dy = 0; dy < cell.height / 2 + 1; ++dy) {
        const auto top = row(cell.y - 1 + dy);
        const auto bottom = row(cell.y + cell.height - dy);
        std::swap_ranges(top, top + (cell.width + 2) * 4, bottom);
    }
}

}

Texture read_software_keyboard_atlas(const std::filesystem::path& romfs) {
    namespace keyboard = software_keyboard_atlas;
    auto atlas = read_menu_layout_atlas(romfs, keyboard::width, keyboard::height, keyboard::artwork);
    for (const auto cell : {keyboard::board_bl, keyboard::board_br, keyboard::key_bl, keyboard::key_br})
        mirror_menu_atlas_rows(atlas, cell);
    return atlas;
}

Texture read_camera_guide_atlas(const std::filesystem::path& romfs) {
    namespace guide = camera_guide_atlas;
    std::array<layout_atlas::Artwork, guide::pictures.size() + guide::window_art.size()> entries;
    const auto remaining = std::ranges::copy(guide::pictures, entries.begin()).out;
    std::ranges::copy(guide::window_art, remaining);
    auto atlas = read_menu_layout_atlas(romfs, guide::width, guide::height, entries);
    mirror_menu_atlas_rows(atlas, guide::corners[2]);
    mirror_menu_atlas_rows(atlas, guide::corners[3]);
    return atlas;
}

Texture read_wardrobe_atlas(const std::filesystem::path& romfs) {
    return read_menu_layout_atlas(romfs, wardrobe_atlas::width, wardrobe_atlas::height, wardrobe_atlas::artwork);
}

Texture read_home_storage_atlas(const std::filesystem::path& romfs) {
    namespace storage = home_storage_atlas;
    return read_menu_layout_atlas(romfs, storage::width, storage::height, storage::artwork);
}

Texture read_tool_ring_atlas(const std::filesystem::path& romfs) {
    namespace ring = tool_ring_atlas;
    return read_menu_layout_atlas(romfs, ring::width, ring::height, ring::artwork);
}

namespace {
#include "camera_color_operations.inc"
}

Texture read_camera_filter_atlas(const std::filesystem::path& romfs) {
    namespace filter = camera_filter_atlas;
    const auto archive = load_yaz0_asset(romfs / "Env/GameEnv.szs");
    const auto environment = layout_member(archive, "GameEnv.genvb");
    auto atlas = read_menu_layout_atlas(romfs, filter::width, filter::height, filter::artwork);
    GameLayout(romfs, "CameraGuide").paint_camera_filter_plates(atlas);
    constexpr auto extent = filter::lut_extent;
    for (unsigned preset = 0; preset < filter::recipes.size(); ++preset) {
        const auto member = std::string(filter::recipes[preset]) + ".baglccr";
        const auto operations = read_grade_operations(layout_member(environment, member));
        for (unsigned blue = 0; blue < extent; ++blue) {
            for (unsigned green = 0; green < extent; ++green) {
                for (unsigned red = 0; red < extent; ++red) {
                    GradeColor color{float(red) / (extent - 1), float(green) / (extent - 1), float(blue) / (extent - 1)};
                    for (const auto& operation : operations) {
                        color = apply_grade(operation, color);
                        if (!std::ranges::all_of(color, [](float value) { return std::isfinite(value); }))
                            throw std::invalid_argument("nonfinite original Camera grade sample");
                    }
                    const auto row = filter::lut_first_row + preset * extent + green;
                    auto* pixel = &atlas.rgba[4 * (size_t(row) * atlas.width + blue * extent + red)];
                    for (unsigned i = 0; i < color.size(); ++i)
                        pixel[i] = static_cast<uint8_t>(std::lround(255 * std::clamp(color[i], 0.f, 1.f)));
                    pixel[3] = 255;
                }
            }
        }
    }
    return atlas;
}

Texture read_map_facility_atlas(const std::filesystem::path& romfs) {
    namespace facility = map_facility_atlas;
    std::array<layout_atlas::Artwork, facility::pictures.size()> entries;
    for (size_t i = 0; i < entries.size(); ++i) {
        const auto [x, y, width, height] = facility::cell(i);
        entries[i] = {"LMapBtnBuilding", facility::pictures[i],
                      {x, y, i < facility::illustrations ? width : width / 2, height}};
    }
    auto atlas = read_menu_layout_atlas(romfs, facility::width, facility::height, entries);
    // The building button materials mirror their half-width masks horizontally.
    for (size_t i = facility::illustrations; i < entries.size(); ++i) {
        const auto [x, y, width, height] = facility::cell(i);
        for (int row = -1; row <= int(height); ++row) {
            auto* pixels = atlas.rgba.data() + (size_t(y + row) * atlas.width + x) * 4;
            for (uint32_t col = width / 2; col <= width; ++col) {
                const auto source = col < width ? width - col - 1 : 0;
                std::copy_n(pixels + 4 * source, 4, pixels + 4 * col);
            }
        }
    }
    return atlas;
}

Texture read_passport_atlas(const std::filesystem::path& romfs) {
    namespace passport = passport_atlas;
    std::vector entries(passport::artwork.begin(), passport::artwork.end());
    for (unsigned i = 0; i < passport::fruits.size(); ++i)
        entries.push_back({"LProfileBtn", passport::fruits[i], passport::fruit(i)});
    for (unsigned i = 0; i < passport::zodiac.size(); ++i)
        entries.push_back({"LProfileBtn", passport::zodiac[i], passport::birthday(i)});
    auto atlas = read_menu_layout_atlas(romfs, passport::width, passport::height, entries);
    for (const auto cell : {passport::card_bl, passport::card_br, passport::portrait_bl,
                            passport::portrait_br, passport::popup_bl, passport::popup_br, passport::editor_down})
        mirror_menu_atlas_rows(atlas, cell);
    const auto& palm = passport::palm;
    for (unsigned y = palm.y - 1; y <= palm.y + palm.height; ++y) {
        for (unsigned x = palm.x - 1; x <= palm.x + palm.width; ++x) {
            auto* texel = &atlas.rgba[(size_t(y) * atlas.width + x) * 4];
            const auto light = unsigned(texel[0]) + texel[1] + texel[2];
            texel[0] = uint8_t(194 + light * 59 / 765);
            texel[1] = uint8_t(211 + light * 39 / 765);
            texel[2] = uint8_t(165 + light * 57 / 765);
        }
    }
    return atlas;
}

Texture read_nook_miles_atlas(const std::filesystem::path& romfs) {
    namespace miles = nook_miles_atlas;
    std::vector entries(miles::artwork.begin(), miles::artwork.end());
    for (unsigned index = 0; index < miles::stamp_names.size(); ++index)
        entries.push_back({"LResultStamp", miles::stamp_names[index], miles::stamp(index)});
    auto atlas = read_menu_layout_atlas(romfs, miles::width, miles::height, entries);
    for (const auto cell : {miles::detail_arrow_bottom, miles::detail_arrow_mirror_bottom})
        mirror_menu_atlas_rows(atlas, cell);
    return atlas;
}

Texture read_diy_recipe_thumbnail(const std::filesystem::path& romfs, std::string_view archive) {
    const auto data = load_archive(romfs, archive);
    std::vector<TextureRecord> textures;
    scan_textures(model_member(archive_members(data)), textures);
    if (textures.size() != 1) throw std::invalid_argument("invalid DIY thumbnail texture count");
    const auto& record = textures.front();
    const auto format = record.file.u32(record.info + 0x1c);
    const bool critterpedia = menu_icon::is_critterpedia_archive(archive);
    if ((format != 0x2d06 && format != 0x1c06 && !(critterpedia && format == 0x3006)) ||
        record.file.u16(record.info + 0x18) != 1 ||
        record.file.u32(record.info + 0x58) != 0x05040302)
        throw std::invalid_argument("unsupported authored menu image format");
    const auto width = record.file.u32(record.info + 0x24);
    const auto height = record.file.u32(record.info + 0x28);
    const auto max_extent = critterpedia ? 1024u : 256u;
    if (!width || !height || width > max_extent || height > max_extent)
        throw std::invalid_argument("unsupported authored menu image extent");
    if (format == 0x1c06) {
        auto image = decode_color(record, false);
        image.clamp = true;
        return image;
    }
    auto image = decode_menu_astc(record);
    if (archive.starts_with("Layout_DailyQuestIcon_")) {
        const auto center_x = image.width * .5f;
        const auto center_y = image.height * .5f;
        const auto radius = std::min(center_x, center_y) - .5f;
        for (unsigned y = 0; y < image.height; ++y) {
            for (unsigned x = 0; x < image.width; ++x) {
                const float coverage = std::clamp(radius + .5f - std::hypot(x + .5f - center_x, y + .5f - center_y), 0.f, 1.f);
                auto& alpha = image.rgba[(size_t(y) * image.width + x) * 4 + 3];
                alpha = uint8_t(std::lround(alpha * coverage));
            }
        }
    }
    return image;
}

GameLayout::GameLayout(const std::filesystem::path& romfs, std::string_view name)
    : archive_(std::make_shared<const Archive>(romfs, name)) {}

void GameLayout::paint_camera_filter_plates(Texture& atlas) const {
    namespace filter = camera_filter_atlas;
    if (atlas.width != filter::width || atlas.height != filter::height)
        throw std::invalid_argument("invalid Camera filter atlas extent");
    const auto materials = archive_->block("mat1");
    const auto count = materials.u16(8);
    for (unsigned index = 0; index < filter::plates.size(); ++index) {
        const auto pane = archive_->block("pic1", filter::plates[index]);
        const auto slot = pane.u16(100);
        if (slot >= count || pane.size() != 136 || pane.f32(76) != 1920.f || pane.f32(80) != 1080.f)
            throw std::invalid_argument("unsupported Camera filter plate layout");
        const auto offset = materials.u32(12 + 4 * slot);
        const auto limit = slot + 1 < count ? materials.u32(16 + 4 * slot) : materials.size();
        if (offset < 12u + 4u * count || limit < offset + 88ull)
            throw std::invalid_argument("invalid Camera filter plate material");
        const BinaryView material(materials.bytes(offset, limit - offset));
        const bool secondary_texture = material.size() == 164;
        const auto combine = material.u32(secondary_texture ? 128 : 84);
        if (combine != (index < 2 ? 0x00010401u : 0x00080001u))
            throw std::invalid_argument("unsupported Camera filter plate blend");
        auto* row = atlas.rgba.data() + size_t(filter::plate_first_row + index) * atlas.width * 4;
        std::ranges::copy(material.bytes(36, 8), row);
        std::ranges::copy(pane.bytes(84, 16), row + 8);
        row[24] = pane.u8(10);
        for (unsigned axis = 0; axis < 2; ++axis) {
            const auto scale = material.f32((secondary_texture ? 64 : 60) + 4 * axis);
            if (!std::isfinite(scale) || scale < 1 || scale > 3)
                throw std::invalid_argument("invalid Camera filter plate scale");
            row[25 + axis] = static_cast<uint8_t>(std::lround(scale * 64));
        }
    }
}

GameLayoutPane GameLayout::pane(std::string_view name) const {
    const auto pane = archive_->block("", name);
    GameLayoutPane result{{pane.f32(44), pane.f32(48)}, {pane.f32(76), pane.f32(80)}, pane.u8(9)};
    const auto finite = [](float value) { return std::isfinite(value); };
    if (!std::ranges::all_of(result.position, finite) || !std::ranges::all_of(result.extent, finite))
        throw std::invalid_argument("nonfinite authored layout pane");
    return result;
}

Texture GameLayout::art(std::string_view pane, GameLayoutArt kind, uint32_t type) const {
    const bool bell = kind == GameLayoutArt::bell;
    const bool bell_icon = bell && pane == "P_Icon_00";
    const bool sea_pattern = kind == GameLayoutArt::sea_pattern;
    const bool full_map_picture = kind == GameLayoutArt::full_map_picture;
    const bool full_map_marker = kind == GameLayoutArt::full_map_marker;
    const bool marker = kind == GameLayoutArt::minimap_marker || full_map_marker;
    const bool clock_mask = kind == GameLayoutArt::clock_mask;
    const bool dialogue_mask = kind == GameLayoutArt::dialogue_mask;
    const bool dialogue_body = dialogue_mask && pane == "P_Base_00";
    const bool is_picture = kind == GameLayoutArt::picture || sea_pattern || marker || full_map_picture ||
                            ((bell || clock_mask || dialogue_mask) && pane.starts_with("P_"));
    const auto picture = archive_->block(is_picture ? "pic1" : "wnd1", pane);
    uint16_t material_index{};
    if (is_picture) {
        if (picture.size() != (dialogue_body ? 168u : 136u) || picture.u8(102) != (dialogue_body ? 2 : 1) ||
            picture.u32(84) != picture.u32(88) || picture.u32(92) != picture.u32(96))
            throw std::invalid_argument("unsupported authored picture geometry");
        for (size_t i = 0; i < full_picture_uv.size(); ++i)
            if (picture.f32(104 + 4 * i) != full_picture_uv[i] * (dialogue_body && i % 2 == 0 ? 2.f : 1.f) ||
                (dialogue_body && picture.f32(136 + 4 * i) != full_picture_uv[i]))
                throw std::invalid_argument("unsupported authored picture UV");
        material_index = picture.u16(100);
    } else {
        const bool cap = kind == GameLayoutArt::bridge_cap || clock_mask;
        const auto entry = cap ? 136u : 168u;
        if (picture.size() != (cap ? 140u : 172u) || picture.u8(100) != 1 ||
            picture.u8(101) != (cap || bell || dialogue_mask ? 11 : 3) || picture.u32(104) != 112 ||
            picture.u32(108) != entry - 4 || picture.u32(entry - 4) != entry ||
            (kind == GameLayoutArt::bridge_cap && picture.u8(entry + 2) != 0))
            throw std::invalid_argument("unsupported minimap window frame");
        material_index = picture.u16(entry);
    }
    const auto materials = archive_->block("mat1");
    const auto count = materials.u16(8);
    if (material_index >= count) throw std::invalid_argument("invalid minimap material slot");
    const auto offset = materials.u32(12 + 4 * material_index);
    const auto limit = material_index + 1 < count ? materials.u32(16 + 4 * material_index) : materials.size();
    if (offset < 12u + 4u * count || limit < offset + 46ull)
        throw std::invalid_argument("invalid minimap material extent");
    const BinaryView material(materials.bytes(offset, limit - offset));
    const auto textures = archive_->block("txl1");
    const auto texture_index = material.u16(full_map_picture && pane == "P_BtnBase_00" ? 48 : 44);
    const auto texture_count = textures.u16(8);
    if (texture_index >= texture_count) throw std::invalid_argument("invalid minimap texture slot");
    const uint64_t start = 12ull + textures.u32(12 + 4 * texture_index);
    if (start < 12u + 4u * texture_count || start >= textures.size())
        throw std::invalid_argument("invalid minimap texture name");
    std::string name(layout_string(textures.bytes(start, textures.size() - start)));
    if (marker) {
        const bool full_house = full_map_marker && name == "FullMapIconNPC01^t";
        if (pane != "P_Icon_00" || (!name.ends_with("00^t") && !full_house) || type > 2)
            throw std::invalid_argument("invalid minimap marker texture pattern");
        name[name.size() - 3] = char('0' + type);
    } else if (type) {
        throw std::invalid_argument("unexpected layout texture pattern");
    }
    if (kind == GameLayoutArt::frame && (name != "MiniMapBase^t" || !material.is(0, "W_Base_00LT")))
        throw std::invalid_argument("unexpected minimap frame material");
    if (sea_pattern && (!minimap::sea_pattern_pane(pane) || name != "MapBGPattern00^s" || picture.u8(9) != 8 ||
        !minimap::sea_pattern_repeats({picture.f32(76), picture.f32(80)}) || material.size() != 104 ||
        material.u32(28) != 0x8015 || material.u8(46) != 5 || material.u8(47) != 4 ||
        material.f32(48) != .5f || material.f32(52) != .3f || material.f32(56) != 0 ||
        material.f32(60) != 1 || material.f32(64) != 1 || material.u32(68) != 0x400 ||
        picture.u32(84) != UINT32_MAX || picture.u32(92) != UINT32_MAX))
        throw std::invalid_argument("unsupported minimap sea pattern projection");
    if (bell) {
        constexpr std::array<std::pair<std::string_view, std::string_view>, 4> bindings{{
            {"P_Icon_00", "IconBell^w"}, {"P_IconBase_00", "PocketMenuIconBellBase^s"},
            {"W_BaseL_00", "PocketMenuBellBaseCornerL^s"}, {"W_BaseStripe_00", "PocketMenuBellBaseCorner^s"},
        }};
        const auto bound = std::ranges::find(bindings, pane, &decltype(bindings)::value_type::first);
        if (bound == bindings.end() || bound->second != name ||
            (!is_picture && (picture.u16(92) != 128 || picture.u16(94) != 128 ||
                             picture.u16(96) != 128 || picture.u16(98) != 128)))
            throw std::invalid_argument("unexpected authored Bells artwork binding");
    }
    std::array<uint32_t, 2> clock_size{};
    if (clock_mask) {
        if (is_picture) {
            if ((pane != "P_Colon_00" && pane != "P_Colon_01") || name != "ClockColon^s" || material.size() != 92 ||
                material.f32(48) != 0 || material.f32(52) != 0 ||
                material.f32(56) != (pane == "P_Colon_00" ? 0.f : 90.f) ||
                material.f32(60) != 1.7f || material.f32(64) != 1.7f ||
                picture.u32(84) != UINT32_MAX || picture.u32(92) != UINT32_MAX)
                throw std::invalid_argument("unsupported clock colon layout mask");
            clock_size = {20, 20};
        } else {
            if (pane == "W_Line_00" && name == "ClockLineCorner^s") clock_size = {6, 7};
            else if (pane == "W_WeekBase_00_USenEUen" && name == "ClockWeekBase^s") clock_size = {46, 69};
            else throw std::invalid_argument("unexpected authored clock window mask");
            const auto [width, height] = clock_size;
            if (picture.u16(92) != width || picture.u16(94) != width ||
                picture.u16(96) != height || picture.u16(98) != height)
                throw std::invalid_argument("unsupported authored clock window cap");
        }
    }

    std::vector<TextureRecord> records;
    scan_textures(layout_member(archive_->sarc, "timg/__Combined.bntx"), records);
    const auto entry = std::ranges::find(records, name, &TextureRecord::name);
    if (entry == records.end()) throw std::invalid_argument("missing authored minimap texture");
    const auto& [asset, info, label] = *entry;
    const auto format = asset.u32(info + 0x1c);
    if (full_map_picture) {
        if (pane == "P_Base_00" && name == "Noise^r") {
            const auto noise = decode_color(*entry, false);
            double mean = 0;
            for (size_t i = 0; i < noise.rgba.size(); i += 4) mean += noise.rgba[i];
            mean /= 255. * noise.width * noise.height;
            // Use the mean of the authored noise ramp at screen scale. The UI
            // attachment takes display RGB while the ramp is in linear light.
            Texture fill{1, 1, {0, 0, 0, 255}, false, true};
            for (uint32_t channel = 0; channel < 3; ++channel) {
                const auto linear = std::lerp(double(material.u8(36 + channel)), double(material.u8(40 + channel)), mean) / 255.;
                const auto display = linear <= .0031308 ? 12.92 * linear : 1.055 * std::pow(linear, 1. / 2.4) - .055;
                fill.rgba[channel] = static_cast<uint8_t>(std::lround(255. * display));
            }
            return fill;
        }
        if (((pane == "P_Cursor_00" && name == "Cursor_00^w") ||
             (pane == "P_Side_00" && name == "Cursor_04^w")) && format == 0x2d06 &&
            asset.u32(info + 0x24) == 96 && asset.u32(info + 0x28) == 96) {
            auto [width, height, blocks] = untile_base_level(*entry, 4, 16);
            Texture cursor{width, height, std::vector<uint8_t>(size_t(width) * height * 4), false, true};
            if (nx::nvn::astc_decode_image(blocks.data(), width, height, 1, 4, 4, true, cursor.rgba.data()))
                throw std::invalid_argument("invalid authored map cursor");
            return cursor;
        }
        if (format != 0x1d01 || asset.u16(info + 0x16) != 1 || asset.u16(info + 0x18) != 1 ||
            asset.u32(info + 0x58) != 0x02010101u)
            throw std::invalid_argument("unsupported authored full map mask " + std::string(label) +
                                        " format " + std::to_string(format));
        if (name != "MapBGPattern00^s" && name != "MapBtnBase^s" && name != "MapNameBase^s")
            throw std::invalid_argument("unexpected full map picture binding");
        return tint_opacity(decode_color(*entry, false),
                            {material.u8(40) / 255.f, material.u8(41) / 255.f, material.u8(42) / 255.f});
    }
    if (dialogue_mask) {
        std::array<uint32_t, 2> extent{};
        if (dialogue_body && name == "MsgWinBaseBU^s") extent = {700, 420};
        else if (dialogue_body && name == "MsgWinSelfBaseBU^s") extent = {640, 420};
        else if (pane == "W_NameBase_00" && name == "MsgWinNameBase^s") extent = {64, 96};
        else if (pane == "P_pict_00" && name == "MsgWinCursor_00^s") extent = {64, 64};
        if (!extent[0] || format != 0x1d01 || asset.u16(info + 0x16) != 1 || asset.u16(info + 0x18) != 1 ||
            asset.u32(info + 0x58) != 0x02010101u || asset.u32(info + 0x24) != extent[0] ||
            asset.u32(info + 0x28) != extent[1])
            throw std::invalid_argument("unsupported authored dialogue mask binding " + std::string(label));
        return tint_opacity(decode_color(*entry, false), {1, 1, 1});
    }
    if (bell_icon) {
        if (format != 0x2d06 || asset.u16(info + 0x16) != 1 || asset.u16(info + 0x18) != 1 ||
            asset.u32(info + 0x24) != 96 || asset.u32(info + 0x28) != 96 ||
            asset.u32(info + 0x58) != 0x05040302u || picture.u32(84) != 0xffffffffu ||
            picture.u32(92) != 0xffffffffu)
            throw std::invalid_argument("unsupported authored Bells icon channels");
        auto [width, height, linear] = untile_base_level(*entry, 4, 16);
        Texture icon{width, height, std::vector<uint8_t>(size_t{width} * height * 4), false, true};
        if (nx::nvn::astc_decode_image(linear.data(), width, height, 1, 4, 4, true, icon.rgba.data()))
            throw std::invalid_argument("invalid ASTC block in the authored Bells icon");
        return icon;
    }
    const bool gray_alpha = format == 0x1e01;
    if ((format != 0x1d01 && !gray_alpha) || asset.u16(info + 0x16) != 1 || asset.u16(info + 0x18) != 1 ||
        asset.u32(info + 0x58) != (gray_alpha ? 0x03020202u : 0x02010101u) ||
        asset.u32(info + 0x24) > 512 || asset.u32(info + 0x28) > 512 ||
        material.u8(39) != 0 || material.u8(43) != 255)
        throw std::invalid_argument("unsupported authored minimap color channels " + std::string(label));
    auto image = decode_color(*entry, false);
    if (sea_pattern) {
        constexpr auto tile = minimap::sea_pattern_tile_size;
        if (format != 0x1d01 || image.width != tile || image.height != 22)
            throw std::invalid_argument("invalid minimap sea pattern mask");

        // The projected texture repeats horizontally. The bottom of the pane
        // samples halfway down the mask, shifted by the authored V translation.
        const float offset = image.height * (.5f + material.f32(52)) - tile;
        Texture coverage{tile, tile, std::vector<uint8_t>(tile * tile * 4, 255)};
        for (uint32_t y = 0; y < tile; ++y) {
            const auto v = std::clamp(y + offset, 0.f, float(image.height - 1));
            const auto row = static_cast<uint32_t>(v);
            const auto next = std::min(row + 1, image.height - 1);
            for (uint32_t x = 0; x < tile; ++x) {
                const auto texel = [&](uint32_t line) { return image.rgba[(line * tile + x) * 4]; };
                const auto alpha = static_cast<uint8_t>(std::lround(std::lerp(float(texel(row)), float(texel(next)), v - row)));
                std::fill_n(coverage.rgba.begin() + (y * tile + x) * 4, 3, alpha);
            }
        }
        return tint_opacity(coverage, {material.u8(40) / 255.f, material.u8(41) / 255.f, material.u8(42) / 255.f});
    }
    if ((is_picture && (picture.f32(76) != image.width || picture.f32(80) != image.height)) ||
        (bell && !is_picture && (image.width != 128 || image.height != 128)) ||
        (kind == GameLayoutArt::bridge_cap && (picture.u16(92) != image.width || picture.u16(94) != image.width ||
                                             picture.u16(96) != image.height || picture.u16(98) != image.height)))
        throw std::invalid_argument("unexpected authored minimap artwork dimensions");
    if (clock_mask) {
        if (format != 0x1d01 || clock_size != std::array{image.width, image.height})
            throw std::invalid_argument("invalid authored clock alpha mask");
        return tint_opacity(image, {1, 1, 1});
    }
    if (bell) {
        if (format != 0x1d01 || (is_picture && (picture.u32(84) != 0xffffffffu || picture.u32(92) != 0xffffffffu)))
            throw std::invalid_argument("unexpected authored Bells mask format");
        image = tint_opacity(image, {material.u8(40) / 255.f, material.u8(41) / 255.f, material.u8(42) / 255.f});
        image.clamp = true;
        return image;
    }

    for (uint32_t y = 0; y < image.height; ++y) {
        std::array<uint8_t, 4> gradient{255, 255, 255, 255};
        if (is_picture) {
            for (size_t c = 0; c < gradient.size(); ++c)
                gradient[c] = static_cast<uint8_t>(std::nearbyint(std::lerp(
                    double(picture.u8(84 + c)), double(picture.u8(92 + c)), (y + 0.5) / image.height)));
        }
        for (uint32_t x = 0; x < image.width; ++x) {
            auto* pixel = image.rgba.data() + (y * image.width + x) * 4;
            const auto gray = pixel[0], alpha = pixel[gray_alpha ? 1 : 0];
            for (size_t c = 0; c < 3; ++c) {
                const auto low = material.u8(36 + c), high = material.u8(40 + c);
                const auto value = gray_alpha ? std::lround(std::lerp(double(low), double(high), gray / 255.0)) : high;
                pixel[c] = static_cast<uint8_t>(value * gradient[c] / 255);
            }
            pixel[3] = static_cast<uint8_t>(unsigned(alpha) * gradient[3] / 255);
        }
    }
    return image;
}

GameShoreline::GameShoreline(const std::filesystem::path& romfs) : field_(romfs, "FldUnit") {
    const auto data = read_asset_file(romfs / "Bcsv/FieldOutsideParts.bcsv", 64ull << 20);
    const BcsvTable table(data);
    const auto ids = table.column(0x54706054, 2);  // UniqueID
    const auto names = table.column(0x39b5a93d, 32);  // Authored model name
    parts_.reserve(table.count());
    for (uint32_t i = 0; i < table.count(); ++i) {
        const auto row = table.row(i);
        const auto id = row.u16(ids);
        const auto value = row.bytes(names, 32);
        const auto end = std::ranges::find(value, uint8_t{0});
        const std::string_view name(reinterpret_cast<const char*>(value.data()), end - value.begin());
        if (row.u32(0) != table.row_offset(i) || !id || end == value.end() || !archive_name(name) ||
            !name.starts_with("FldOut") || name.size() == 6 || !parts_.try_emplace(id, name).second)
            throw std::invalid_argument("invalid authored shoreline part row");
    }
}

Scene GameShoreline::compose(const ShorelineAcres& acres, std::stop_token stop) const {
    return compose(acres, stop, nullptr);
}

MinimapCoast GameShoreline::minimap(const ShorelineAcres& acres, std::stop_token stop) const {
    MinimapCoast map;
    map.scene = compose(acres, stop, &map);
    return map;
}

Scene GameShoreline::compose(const ShorelineAcres& acres, std::stop_token stop, MinimapCoast* map) const {
    enum class Foam { none, wave, white, white_no_yuragi };
    struct Material {
        std::string_view name, texture;
        std::array<float, 4> color{1, 1, 1, 1};
        WaterSurface water{WaterSurface::none};
        std::array<uint8_t, 4> map_shade{};
        Foam foam{Foam::none};
    };
    constexpr std::array<float, 4> ocean{0.17f, 0.64f, 1.f, 1.f};
    constexpr std::string_view seabed = "mSeabedSand";
    constexpr Material materials[]{
        {"mSand", "mSand_Alb", {1, 1, 1, 1}, {}, {236, 218, 157, 2}},
        {"mBeach", "mSand_Alb", {1, 1, 1, 1}, {}, {230, 218, 163, 3}},
        {"mSandStone", "mSandStone_Alb", {1, 1, 1, 1}, {}, {158, 151, 138, 4}},
        {"mGrass", "", {0.43f, 0.64f, 0.25f, 1}, {}, {68, 116, 78, 1}},
        {"mFldoutReef", "mFldoutReef_Alb", {1, 1, 1, 1}, {}, {104, 115, 124, 5}},
        {"mFldoutSeaReef", "mFldoutSeaReef_Alb"},
        {"mFldOutBridge", "mFldOutBridge_Alb", {1, 1, 1, 1}, {}, {167, 137, 101, 6}},
        {seabed, "mSeabedSand_AlbGry"},
        {"mSeaWave", "", ocean, WaterSurface::ocean},
        {"mSeaWaveXlu", "", ocean, WaterSurface::ocean_translucent},
        {"mWaveFoam", wave_foam_textures.base, {1, 1, 1, 1}, {}, {}, Foam::wave},
        {"mWhiteFoam", white_foam_textures.base, {1, 1, 1, 1}, {}, {}, Foam::white},
        {"mWhiteFoamNoYuragi", white_foam_textures.base, {1, 1, 1, 1}, {}, {}, Foam::white_no_yuragi},
    };
    struct Surface {
        Mesh mesh;
        const Material* material;
        std::array<float, 4> color;
    };
    struct Part {
        std::string_view archive;
        std::vector<Surface> surfaces;
        std::exception_ptr error;
        uint32_t first_mesh{};
        std::optional<StockWaterMaterial> stock_water;
    };
    std::vector<Part> parts;
    std::array<std::optional<size_t>, std::tuple_size_v<ShorelineAcres>> assignments{};
    for (size_t i = 0; i < acres.size(); ++i) {
        if (!acres[i]) continue;
        const auto name = parts_.find(acres[i]);
        if (name == parts_.end())
            throw std::invalid_argument("unknown shoreline acre selector " + std::to_string(acres[i]));
        const auto existing = std::ranges::find(parts, name->second, &Part::archive);
        if (map) map->sea[i] = name->second.starts_with("FldOutSea");
        assignments[i] = static_cast<size_t>(existing - parts.begin());
        if (existing == parts.end()) parts.push_back({name->second});
    }

    std::array<std::shared_ptr<const ShorelineFoamClip>, 4> foam_clips{};
    std::shared_ptr<const ShorelineFoamClip> ocean_clip;
    const auto& romfs = field_.archive_->romfs;
    if (!map && !parts.empty() && !stop.stop_requested() &&
        std::filesystem::is_regular_file(romfs / "Model/FldOutAnim.Nin_NX_NVN.zs")) {
        const GameAssetArchive animation(romfs, "FldOutAnim");
        const BinaryView clip(model_member(animation.archive_->members));
        for (const auto& material : materials) {
            if (material.foam == Foam::none) continue;
            auto decoded = decode_shoreline_foam_clip(clip, material.name);
            if (!decoded) throw std::invalid_argument("missing authored shoreline foam clip " + std::string(material.name));
            foam_clips[static_cast<size_t>(material.foam)] = std::make_shared<ShorelineFoamClip>(std::move(*decoded));
        }
        auto opaque = decode_shoreline_foam_clip(clip, "mSeaWave");
        const auto translucent = decode_shoreline_foam_clip(clip, "mSeaWaveXlu");
        if (opaque && translucent && opaque->frame_count == translucent->frame_count && opaque->translate_v[2] &&
            opaque->translate_v[2] == translucent->translate_v[2])
            ocean_clip = std::make_shared<ShorelineFoamClip>(std::move(*opaque));
    }

    // Each archive is independent. Assemble in acreage order after decoding
    // so placement IDs and material order are stable across worker schedules.
    std::atomic<size_t> next{};
    const auto decode = [&] {
        while (!stop.stop_requested()) {
            const auto index = next.fetch_add(1, std::memory_order_relaxed);
            if (index >= parts.size()) return;
            auto& part = parts[index];
            try {
                const GameAssetArchive asset(romfs, part.archive);
                const ModelFile file(model_member(asset.archive_->members));
                const auto model = file.model_record(part.archive);
                for (const auto& section : file.single_mesh_surfaces(model)) {
                    const auto material = std::ranges::find(materials, section.material_name, &Material::name);
                    if (material == std::end(materials) || (map && !material->map_shade[3])) continue;
                    const auto& foam = foam_clips[static_cast<size_t>(material->foam)];
                    if (material->foam != Foam::none && !foam) continue;
                    const bool textured = !map && !material->texture.empty();
                    if (textured) {
                        const auto refs = file.surface_textures(section);
                        if (std::ranges::find(refs, material->texture) == refs.end())
                            throw std::invalid_argument("missing authored shoreline texture reference");
                    }
                    auto mesh = file.geometry(model, section.shape, textured);
                    mesh.water = material->water;
                    if (mesh.water == WaterSurface::ocean && !part.stock_water)
                        part.stock_water = file.stock_water_material(section.material);
                    const auto color = foam ? file.decode_shoreline_foam(section, mesh, foam) : material->color;
                    if (mesh.water == WaterSurface::ocean_translucent)
                        file.decode_shoreline_coverage(section, mesh);
                    if (ocean_clip && ocean_surface(mesh.water))
                        file.decode_ocean_base_wave(section, mesh);
                    if (textured && material->foam == Foam::none && section.material_name != seabed &&
                        file.decode_submerged_blend(section, mesh)) {
                        mesh.seabed = true;
                        mesh.front_faces_only = true;
                        mesh.alpha_cutoff = 0.f;
                    } else if (section.material_name == seabed) {
                        // SeaBack faces down from the surface. SeaFloor faces up beneath it.
                        mesh.seabed = true;
                        mesh.front_faces_only = true;
                        mesh.alpha_cutoff = 0.f;
                        mesh.vertex_coverage.assign(mesh.positions.size(), 1.f);
                    }
                    part.surfaces.push_back({std::move(mesh), material, color});
                }
            } catch (...) {
                part.error = std::current_exception();
            }
        }
    };
    {
        std::vector<std::jthread> workers;
        for (size_t i = 1; i < std::min<size_t>(3, parts.size()); ++i) workers.emplace_back(decode);
        decode();
    }
    if (stop.stop_requested()) return {};

    Scene scene{};
    bool has_ocean = false;
    std::map<std::string_view, uint32_t> textures;
    const auto texture_slot = [&](std::string_view name, bool foam) {
        const auto [slot, inserted] = textures.try_emplace(name, static_cast<uint32_t>(scene.textures.size()));
        if (!inserted) return slot->second;
        if (foam) {
            const auto* source = field_.archive_->texture(name);
            if (!source) throw std::invalid_argument("missing shoreline foam texture " + std::string(name));
            scene.textures.push_back(decode_shoreline_foam_texture(*source));
        } else {
            auto color = field_.texture(name);
            if (!color) throw std::invalid_argument("missing shoreline albedo " + std::string(name));
            scene.textures.push_back(std::move(*color));
        }
        return slot->second;
    };
    for (auto& part : parts) {
        if (part.error) std::rethrow_exception(part.error);
        if (!map && !scene.ocean_stock_water) scene.ocean_stock_water = part.stock_water;
        part.first_mesh = static_cast<uint32_t>(scene.meshes.size());
        for (auto& surface : part.surfaces) {
            const auto texture = surface.material->texture;
            has_ocean |= ocean_surface(surface.mesh.water);
            if (map) {
                map->materials.push_back(surface.material->map_shade);
            } else if (auto& foam = surface.mesh.shoreline_foam) {
                const auto& source = foam->wave ? wave_foam_textures : white_foam_textures;
                surface.mesh.texture = texture_slot(source.base, true);
                foam->indirection = texture_slot(source.indirection, true);
                if (foam->wave) {
                    foam->origin = texture_slot(source.origin, true);
                    foam->normal = texture_slot(source.normal, true);
                }
            } else if (!texture.empty()) {
                surface.mesh.texture = texture_slot(texture, false);
            }
            if (surface.mesh.seabed && !surface.mesh.vertex_coverage.empty() &&
                std::ranges::any_of(surface.mesh.vertex_coverage, [](float value) { return value > 1.5f; }))
                surface.mesh.seabed_mask = texture_slot(std::string(seabed) + "_AlbGry", false);
            scene.meshes.push_back(std::move(surface.mesh));
        }
    }
    if (has_ocean) {
        constexpr std::array names{"mSeaWater_Nrm", "mSeaWater_NrmOry"};
        std::array<Texture, 2> normals;
        bool complete = true;
        for (size_t i = 0; i < names.size(); ++i) {
            const auto* record = field_.archive_->texture(names[i]);
            auto decoded = complete_park_room_texture(record, 0x1e02, 0x01000302) ?
                decode_surface_normal(*record, true) : std::nullopt;
            if (!decoded || decoded->width != 128 || decoded->height != 128 || !decoded->bc5_signed) {
                complete = false;
                break;
            }
            normals[i] = std::move(*decoded);
        }
        if (complete) {
            const auto first = static_cast<uint32_t>(scene.textures.size());
            scene.ocean_normal_maps = std::array{first, first + 1};
            for (auto& normal : normals) scene.textures.push_back(std::move(normal));
        }
        const auto* base = field_.archive_->texture(ocean_base_normal);
        if (complete && ocean_clip && complete_park_room_texture(base, 0x1e02, 0x01000302) &&
            field_.archive_->texture(wave_foam_textures.normal) &&
            std::ranges::all_of(scene.meshes, [](const auto& mesh) {
                return !ocean_surface(mesh.water) || (!mesh.texcoords.empty() && !mesh.vertex_coverage.empty());
            })) {
            if (auto normal = decode_surface_normal(*base, true)) {
                const auto indirect = texture_slot(wave_foam_textures.normal, true);
                const auto original = static_cast<uint32_t>(scene.textures.size());
                scene.textures.push_back(std::move(*normal));
                scene.ocean_base_wave = OceanBaseWave{{original, indirect}, ocean_base_uv, ocean_indirect_scale, 0.f,
                                                     std::move(ocean_clip)};
            }
        }
    }
    constexpr size_t columns = 9;
    constexpr float spacing = 160;
    for (size_t i = 0; i < assignments.size(); ++i) {
        if (!assignments[i]) continue;
        const auto& part = parts[*assignments[i]];
        const auto x = spacing * (i % columns + 0.5f), z = spacing * (i / columns + 0.5f);
        for (size_t j = 0; j < part.surfaces.size(); ++j) {
            scene.instances.push_back({part.first_mesh + static_cast<uint32_t>(j), part.surfaces[j].color,
                                       {1, 0, 0, x, 0, 1, 0, 0, 0, 0, 1, z}});
        }
    }
    return scene;
}

std::optional<ResidentExpression> GameAssetArchive::resident_expression(std::string_view expression, uint32_t selectors,
                                                                        std::string_view observed_archive,
                                                                        uint64_t albedo_binding,
                                                                        uint64_t mix_binding,
                                                                        uint64_t normal_binding,
                                                                        const ArchiveLookup& lookup) const {
    constexpr std::string_view eye_prefix = "mEye_", mouth_prefix = "mMouth_";
    const bool eye = expression.starts_with(eye_prefix);
    if (archive_->name != "PlayerBody" || selectors > 0xffff || !albedo_binding || !mix_binding ||
        (!eye && !expression.starts_with(mouth_prefix)) ||
        !face_variant(expression.substr((eye ? eye_prefix : mouth_prefix).size()))) return std::nullopt;
    const auto decode = [&](std::string_view name) -> std::optional<ResidentExpression> {
        const auto textures = lookup ? lookup(name) : GameAssetArchive(archive_->romfs, name);
        auto scene = resident_expression_from(textures, expression, selectors, albedo_binding, mix_binding, normal_binding);
        if (!scene) return std::nullopt;
        return ResidentExpression{std::move(*scene), std::string(name)};
    };
    constexpr std::string_view suffix = ".Nin_NX_NVN.zs";
    const auto directory = archive_->romfs / "Model";
    if (face_archive(observed_archive, eye) &&
        std::filesystem::is_regular_file(directory / (std::string(observed_archive) + std::string(suffix)))) {
        if (auto result = decode(observed_archive)) return result;
    }
    std::vector<std::string> candidates;
    for (const auto& entry : std::filesystem::directory_iterator(directory)) {
        const auto filename = entry.path().filename().string();
        if (!filename.ends_with(suffix)) continue;
        const auto name = std::string_view(filename).substr(0, filename.size() - suffix.size());
        if (name != observed_archive && face_archive(name, eye)) candidates.emplace_back(name);
    }
    std::ranges::sort(candidates);
    for (const auto& name : candidates) {
        if (auto result = decode(name)) return result;
    }
    return std::nullopt;
}

std::vector<ResidentExpressionBinding> GameAssetArchive::resident_expression_bindings(bool eye, bool signed_normals) const {
    std::vector<ResidentExpressionBinding> result;
    if (!face_archive(archive_->name, eye)) return result;
    const std::string_view material = eye ? "mEye" : "mMouth";
    const auto prefix = std::string(material) + "_Alb.";
    for (const auto& albedo : archive_->texture_records()) {
        if (!albedo.name.starts_with(prefix)) continue;
        const auto variant = albedo.name.substr(prefix.size());
        if (!face_variant(variant)) continue;
        const auto* mix = archive_->texture(std::string(material) + "_Mix." + std::string(variant));
        if (!mix) continue;
        const auto albedo_digest = face_binding(albedo, eye ? 0x2006 : 0x1a06, eye);
        const auto mix_digest = face_binding(*mix, 0x2001, eye);
        if (!albedo_digest || !mix_digest) continue;
        uint64_t normal_digest = 0;
        if (signed_normals) {
            const auto* normal = archive_->texture(std::string(material) + "_Nrm." + std::string(variant));
            if (!normal || !(normal_digest = face_binding(*normal, 0x1e02, eye))) continue;
        }
        result.push_back({std::string(material) + "_" + std::string(variant), albedo_digest, mix_digest, normal_digest});
    }
    return result;
}

std::optional<Scene> GameAssetArchive::resident_expression_from(const GameAssetArchive& textures,
                                                               std::string_view expression, uint32_t selectors,
                                                               uint64_t albedo_binding, uint64_t mix_binding,
                                                               uint64_t normal_binding) const {
    const auto separator = expression.find('_');
    if (separator == std::string_view::npos || archive_->name != "PlayerBody" || selectors > 0xffff ||
        !albedo_binding || !mix_binding) return std::nullopt;
    const auto material = expression.substr(0, separator), variant = expression.substr(separator + 1);
    const bool eye = material == "mEye";
    if ((!eye && material != "mMouth") || !face_variant(variant) || !face_archive(textures.archive_->name, eye))
        return std::nullopt;
    const auto* albedo = textures.archive_->texture(std::string(material) + "_Alb." + std::string(variant));
    const auto* mix = textures.archive_->texture(std::string(material) + "_Mix." + std::string(variant));
    if (!albedo || !mix || face_binding(*albedo, eye ? 0x2006 : 0x1a06, eye) != albedo_binding ||
        face_binding(*mix, 0x2001, eye) != mix_binding) return std::nullopt;
    std::optional<Texture> normal;
    if (normal_binding) {
        const auto* source = textures.archive_->texture(std::string(material) + "_Nrm." + std::string(variant));
        if (!source || face_binding(*source, 0x1e02, eye) != normal_binding) return std::nullopt;
        normal = decode_surface_normal(*source);
    }

    const auto skin = resident_skin_rgb(archive_->romfs, selectors & 0xff);
    std::optional<std::array<float, 3>> iris;
    if (eye) iris = resident_preset(archive_->romfs / "Bcsv/CharaMakeEyeColorParam.bcsv", selectors >> 8,
                                   {0xa05e5f9f, 0x085e476d, 0x68bed0ef});
    const ModelFile file(model_member(archive_->members));
    auto albedo_pixels = decode_color(*albedo, false);
    auto mix_pixels = decode_color(*mix, false);
    Scene result{};
    std::optional<ResidentFaceMaterial> face;
    if (normal) {
        const auto rim = resident_preset(archive_->romfs / "Bcsv/CharaMakeSkinColorParam.bcsv", selectors & 0xff,
                                        {0x3ab25276, 0x92b24a84, 0x5a52c5f4});
        face = ResidentFaceMaterial{1, 2, 3, skin, rim, iris.value_or(std::array<float, 3>{}), eye};
    }
    auto mesh = file.resident_mesh(material, face);
    auto baked_albedo = mesh.resident_face ? albedo_pixels : std::move(albedo_pixels);
    result.textures.push_back(bake_resident_expression(std::move(baked_albedo), mix_pixels, skin, iris));
    if (mesh.resident_face) {
        albedo_pixels.srgb = true;
        result.textures.push_back(std::move(albedo_pixels));
        result.textures.push_back(std::move(mix_pixels));
        result.textures.push_back(std::move(*normal));
    }
    result.meshes.push_back(std::move(mesh));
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

Scene GameAssetArchive::resident_socks(uint32_t skin, std::string_view texture_archive, const ArchiveLookup& lookup) const {
    if (archive_->name != "PlayerBody" || skin > 0xff ||
        (!texture_archive.empty() && !texture_archive.starts_with("SocksTex")))
        throw std::invalid_argument("invalid resident socks request");
    auto source = texture("mSocks_AlbOry");
    if (!source) throw std::invalid_argument("resident body lacks authored leg albedo");
    auto bare = tint_resident_skin(std::move(*source), resident_skin_rgb(archive_->romfs, skin));
    if (!texture_archive.empty()) {
        const auto textures = lookup ? lookup(texture_archive) : GameAssetArchive(archive_->romfs, texture_archive);
        auto garment = textures.texture("mSocks_Alb");
        if (!garment) throw std::invalid_argument("resident socks lack authored albedo");
        bare = compose_resident_socks(std::move(bare), std::move(*garment));
    }
    const ModelFile file(model_member(archive_->members));
    Scene scene{};
    scene.textures.push_back(std::move(bare));
    scene.meshes.push_back(file.resident_mesh("mSocks"));
    return scene;
}

Scene GameAssetArchive::resident_face_paint(std::span<const uint8_t> pixels) const {
    if (archive_->name != "PlayerBody") throw std::invalid_argument("invalid resident face paint request");
    const ModelFile file(model_member(archive_->members));
    return textured_surface(file.resident_head_mesh("Paint__mPaint", 0, "mPaint"), design_texture(pixels));
}

// Hair takes the Park wearable shading with its authored normal and mix maps and the dye-tinted gray
// albedo, so it is lit by the probe like stock rather than by the generic hemisphere.
template <class Lookup>
static void attach_park_hair(Scene& scene, HairSection& section, const ModelFile& file, uint64_t model,
                             const std::array<float, 3>& dye, const Lookup& texture) {
    try {
        auto surface = file.park_hair_surface(model, section.shape);
        if (!surface) return;
        const auto* gray = texture("mHair_AlbGry");
        const auto* normal = texture(surface->normal);
        const auto* mix = texture(surface->mix);
        if (!gray || !normal || !mix || !complete_park_room_texture(normal, 0x1e02, 0x01000302) ||
            !complete_park_room_texture(mix, 0x2001, mix->file.u32(mix->info + 0x58)) ||
            !complete_park_room_texture(gray, 0x1d01, gray->file.u32(gray->info + 0x58)))
            return;
        auto albedo = tint_hair_albedo(decode_color(*gray, false), dye);
        for (uint32_t level = 1, levels = gray->file.u16(gray->info + 0x16); level < levels; ++level)
            albedo.lower_mips.push_back(tint_hair_albedo(decode_color(*gray, false, level), dye).rgba);
        albedo.srgb = true;  // tint_hair_albedo writes display-encoded bytes.
        auto decoded_normal = decode_surface_normal(*normal, true);
        if (!decoded_normal) return;
        std::array maps{std::move(albedo), std::move(*decoded_normal), decode_park_color_blocks(*mix, true)};
        if (!std::ranges::all_of(maps, valid_texture_mips)) return;
        for (auto& map : maps) map.anisotropic_4x = true;
        auto& mesh = section.mesh;
        file.attach_surface_basis(mesh, section.shape, true);
        auto& material = surface->material;
        material.albedo = static_cast<uint32_t>(scene.textures.size());
        material.normal = material.albedo + 1;
        material.mix = material.albedo + 2;
        for (auto& map : maps) scene.textures.push_back(std::move(map));
        mesh.park_surface = material;
    } catch (const std::invalid_argument&) {
        // Unsupported hair keeps the generic textured draw.
    }
}

DecodedGameModel GameAssetArchive::resident_hair(uint32_t bones, uint32_t coverage, std::string_view hair_color,
                                                std::string_view scalp_colors) const {
    constexpr std::string_view prefix = "PlayerHair";
    if (!archive_->name.starts_with(prefix) || archive_->name.size() == prefix.size() ||
        !bones || bones > 46 || !coverage || coverage > 255 ||
        (scalp_colors.empty() ? coverage > 15 : scalp_colors.size() != 48))
        throw std::invalid_argument("invalid live hair request");
    const auto hair = packed_linear_rgb(hair_color);
    if (!hair) throw std::invalid_argument("invalid live hair dye");
    std::array<float, 3> primary{}, secondary{};
    if (!scalp_colors.empty()) {
        const auto first = packed_linear_rgb(scalp_colors.substr(0, 24));
        const auto second = packed_linear_rgb(scalp_colors.substr(24));
        if (!first || !second) throw std::invalid_argument("invalid live scalp dyes");
        primary = *first;
        secondary = *second;
    }

    const ModelFile file(model_member(archive_->members));
    const auto model = file.model_record(archive_->name);
    const auto skeleton = file.skeleton(model, bones, false);
    if (!skeleton) throw std::invalid_argument("live hair skeleton differs from the authored model");
    DecodedGameModel result{};
    auto sections = file.hair_sections(model, *skeleton, coverage, !scalp_colors.empty(), result.bindings);
    std::map<std::string_view, uint32_t> textures;
    for (auto& section : sections) {
        const auto [slot, fresh] = textures.try_emplace(section.albedo, static_cast<uint32_t>(textures.size()));
        if (fresh) {
            const auto* source = archive_->texture(section.albedo);
            const bool blend = section.albedo == "mHairSkin_Alb";
            if (!source || (!blend && source->file.u32(source->info + 0x1c) != 0x1d01))
                throw std::invalid_argument("missing or unsupported authored hair albedo");
            auto color = decode_color(*source, false);
            result.scene.textures.push_back(blend ? blend_scalp_albedo(std::move(color), primary, secondary) :
                tint_hair_albedo(std::move(color), section.albedo == "mHair_AlbGry" ? *hair : primary));
        }
        section.mesh.texture = slot->second;
        if (section.albedo == "mHair_AlbGry") attach_park_hair(result.scene, section, file, model, *hair,
                                                              [&](std::string_view name) { return archive_->texture(name); });
        result.scene.meshes.push_back(std::move(section.mesh));
    }
    result.attachment = result.bindings.empty() ? 0 : -1;
    return result;
}

Scene GameAssetArchive::resident_detail(std::string_view shape, uint32_t selector, std::string_view skin_color,
                                       std::string_view cheek_color) const {
    const auto skin = packed_linear_rgb(skin_color);
    if (archive_->name != "PlayerBody" || !skin) throw std::invalid_argument("invalid resident face detail");
    const ModelFile file(model_member(archive_->members));
    if (shape == "Body__mCheek") {
        const auto offset = packed_linear_rgb(cheek_color);
        if (selector > 2 || !offset) throw std::invalid_argument("invalid resident cheek preset");
        const auto parameters = read_asset_file(archive_->romfs / "Bcsv/CharaMakeCheekTypeParam.bcsv", 1 << 20);
        const BcsvTable table(parameters);
        const auto row = table.row(selector);
        const auto name = row.bytes(table.column(0xc05200e1, 32), 32);
        const auto end = std::ranges::find(name, uint8_t{0});
        const std::string_view albedo(reinterpret_cast<const char*>(name.data()), end - name.begin());
        if (row.u16(table.column(0x54706054, 2)) != selector || end == name.end() ||
            (albedo != "mCheek_Alb.0" && albedo != "mCheek_Alb.1" && albedo != "mCheek_Alb.2"))
            throw std::invalid_argument("invalid authored resident cheek texture");
        auto color = texture(albedo);
        if (!color) throw std::invalid_argument("resident cheek lacks authored albedo");
        return textured_surface(file.resident_mesh("mCheek"), tint_resident_skin(std::move(*color), *skin, *offset));
    }
    constexpr std::pair<std::string_view, uint16_t> attachments[]{
        {"EarL__mSkin", 2}, {"EarR__mSkin", 3}, {"Nose00__mNose", 4}, {"Nose01__mNose", 5}, {"Nose02__mNose", 6},
    };
    const auto attachment = std::ranges::find_if(attachments, [&](const auto& entry) {
        return entry.first == shape;
    });
    if (attachment == std::end(attachments) || selector || !cheek_color.empty())
        throw std::invalid_argument("invalid resident head section");
    const auto material = shape.substr(shape.find("__") + 2);
    auto color = texture(material == "mSkin" ? "mSkin_Alb" : "mNose_Alb");
    if (!color) throw std::invalid_argument("resident head lacks authored albedo");
    return textured_surface(file.resident_head_mesh(shape, attachment->second, material),
                            tint_resident_skin(std::move(*color), *skin));
}

bool GameAssetArchive::matches_outfit(std::string_view color, std::string_view opacity,
                                     uint64_t color_binding, uint64_t opacity_binding) const {
    return matches_texture(color, color_binding) && (opacity.empty() || matches_texture(opacity, opacity_binding));
}

std::optional<GameAssetArchive> GameAssetArchive::find_outfit_archive(
    std::span<const std::string> opened, std::string_view prefix, std::string_view color, std::string_view opacity,
    uint64_t color_binding, uint64_t opacity_binding, std::string_view species) const {
    std::vector<std::string_view> names(opened.begin(), opened.end());
    std::ranges::sort(names);
    names.erase(std::ranges::unique(names).begin(), names.end());
    for (const auto name : names) {
        if (!archive_name(name) || !name.starts_with(prefix) ||
            (!species.empty() && (name.size() < 5 || name.substr(name.size() - 5, 3) != species)))
            continue;
        const auto path = archive_->romfs / "Model" / (std::string(name) + ".Nin_NX_NVN.zs");
        if (!std::filesystem::is_regular_file(path)) continue;
        GameAssetArchive candidate(archive_->romfs, name);
        if (candidate.matches_outfit(color, opacity, color_binding, opacity_binding)) return candidate;
    }
    return std::nullopt;
}

std::optional<ClothingDisplay> GameAssetArchive::clothing_display(
    std::string_view material, uint32_t shape_mask, uint64_t color_binding, uint64_t opacity_binding,
    std::span<const std::string> opened_outfits) const {
    const bool cap = material == "mCap", socks = material == "mSocks";
    const bool tops = material == "mTops", bottoms = material == "mBottoms";
    if (!(cap || socks || tops || bottoms) || !shape_mask || !color_binding || bool(opacity_binding) != (tops || bottoms))
        return std::nullopt;
    const auto albedo = std::string(material) + "_Alb";
    const auto opacity = opacity_binding ? std::string(material) + "_OP" : std::string{};

    const ModelFile file(model_member(archive_->members));
    const auto model = file.model_record(archive_->name);
    if (!file.skeleton(model, 1)) return std::nullopt;
    const auto sections = file.sections(model, false, shape_mask, socks ? std::string_view(albedo) : std::string_view{});
    bool uses_outfit = false;
    for (const auto& part : sections) {
        if (!part || part->name.empty() || (part->alpha_blend && part->opacity.empty())) return std::nullopt;
        if (part->material != material) continue;
        if (!file.display_material(model, *part, albedo, opacity, socks)) return std::nullopt;
        uses_outfit = true;
    }
    if (!uses_outfit) return std::nullopt;

    std::optional<GameAssetArchive> outfit;
    if (cap) {
        if (!matches_outfit(albedo, opacity, color_binding, opacity_binding)) return std::nullopt;
    } else {
        const auto prefix = tops ? "TopsTex" : bottoms ? "BottomsTex" : "SocksTex";
        outfit = find_outfit_archive(opened_outfits, prefix, albedo, opacity, color_binding, opacity_binding);
        if (!outfit) return std::nullopt;
    }
    const auto& source = outfit ? *outfit : *this;
    ClothingDisplay result{{}, source.archive_->name};
    const auto resolve = [&](std::string_view name, bool mask) {
        return ((mask ? name == opacity : name == albedo) ? source : *this).texture(name, mask);
    };
    std::map<std::tuple<std::string_view, std::string_view, std::optional<std::array<float, 3>>, bool, bool>,
             uint32_t> textures;
    for (const auto& part : sections) {
        const bool authored_mips = (socks || cap) && !part->tint && part->material == material &&
            file.clothing_display_mip_sampler(model, *part, socks);
        const bool separate = (tops || bottoms) && part->material == material &&
            file.clothing_display_separate_opacity(model, *part);
        const auto key = std::tuple{part->color, part->opacity, part->tint, authored_mips, separate};
        const auto [entry, fresh] = textures.try_emplace(key, static_cast<uint32_t>(result.scene.textures.size()));
        if (fresh) {
            auto color = resolve(part->color, false);
            if (!color && !part->tint) return std::nullopt;
            if (!part->opacity.empty()) {
                const auto mask = resolve(part->opacity, true);
                if (!mask) return std::nullopt;
                if (part->tint) {
                    color = tint_opacity(*mask, *part->tint);
                } else {
                    const auto* albedo_source = separate ? source.archive_->texture(albedo) : nullptr;
                    const auto* opacity_source = separate ? source.archive_->texture(opacity) : nullptr;
                    if (albedo_source && opacity_source &&
                        albedo_source->file.u32(albedo_source->info + 0x1c) == 0x2006 &&
                        albedo_source->file.u32(albedo_source->info + 0x58) == 0x05040302 &&
                        opacity_source->file.u32(opacity_source->info + 0x1c) == 0x1d01 &&
                        opacity_source->file.u32(opacity_source->info + 0x58) == 0x02020202) {
                        // Only _op0 supplies coverage. Albedo alpha must not weight its RGB in the fallback resize.
                        color = pack_garment_opacity(std::move(*color), *mask);
                    } else {
                        color = apply_opacity(std::move(*color), *mask);
                    }
                }
            }
            if (authored_mips) {
                const auto* original = source.archive_->texture(albedo);
                if (original && original->file.u32(original->info + 0x1c) == 0x2006 &&
                    original->file.u32(original->info + 0x58) == 0x05040302 &&
                    original->file.u16(original->info + 0x18) == 1) {
                    // For embedded alpha the stock color and coverage use the same sample.
                    attach_authored_mips(*color, original, nullptr, socks ? 3u : 13u);
                    if (!color->lower_mips.empty()) {
                        color->anisotropic_4x = true;
                        color->clamp = cap;
                    }
                }
            }
            result.scene.textures.push_back(std::move(*color));
        }
        auto mesh = file.geometry(model, part->shape, true);
        mesh.texture = entry->second;
        mesh.alpha_cutoff = part->alpha_cutoff;
        mesh.alpha_blend = part->alpha_blend;
        mesh.front_faces_only = part->front_faces_only;
        if (part->front_faces_only) mesh.vertex_coverage.assign(mesh.positions.size(), 1.0f);
        result.scene.meshes.push_back(std::move(mesh));
    }
    return result;
}

std::vector<std::array<uint64_t, 2>> GameAssetArchive::actor_expression_bindings(uint32_t bones, uint32_t shape) const {
    std::vector<std::array<uint64_t, 2>> result;
    const std::string_view name = archive_->name;
    const bool special = name.starts_with("NpcSp");
    if ((!special && !name.starts_with("NpcNml")) || shape > 255) return result;
    const auto member = model_member(archive_->members);
    const ModelFile file(member);
    const auto model = file.model_record(name);
    if (!file.skeleton(model, bones, false)) return result;
    const auto part = file.actor_part(model, shape, ActorAssetKind::body, special);
    if (!part || (part->material != "mEye" && part->material != "mMouth")) return result;

    const auto begin = reinterpret_cast<std::uintptr_t>(member.data());
    const auto binding = [&](const TextureRecord& record) -> uint64_t {
        const auto info = reinterpret_cast<std::uintptr_t>(record.file.bytes(record.info, 1).data());
        return info > begin + model && info - begin < member.size() ? info - begin - model : 0;
    };
    const auto material = std::string(part->material);
    const auto prefix = material + "_Alb.";
    for (const auto& albedo : archive_->texture_records()) {
        if (!albedo.name.starts_with(prefix) || !numbered_texture(albedo.name, "_Alb")) continue;
        if (!part->mix_alpha && albedo.name == part->color) continue;
        const auto color = binding(albedo);
        if (!color) continue;
        uint64_t opacity = 0;
        if (part->mix_alpha) {
            const auto* mix = archive_->texture(material + "_Mix." + std::string(albedo.name.substr(prefix.size())));
            if (!mix || !(opacity = binding(*mix))) continue;
        }
        result.push_back({color, opacity});
    }
    return result;
}

std::optional<DecodedActorSection> GameAssetArchive::actor_section(const ActorAssetRequest& request) const {
    const std::string_view name = archive_->name;
    const bool special = name.starts_with("NpcSp");
    const bool outfit = request.kind == ActorAssetKind::outfit;
    const bool attachment = request.kind == ActorAssetKind::attachment;
    const bool umbrella = attachment && authored_umbrella(name);
    if ((attachment ? !(name.starts_with("Tool") || name.starts_with("Cap") || name.starts_with("Accessory") || umbrella) :
                      !(special || name.starts_with("NpcNml"))) ||
        (outfit && !request.color_binding) || (attachment && request.opacity_binding) || request.shape > 255)
        return std::nullopt;

    const auto member = model_member(archive_->members);
    const ModelFile file(member);
    const auto model = file.model_record(name);
    const auto skeleton = file.skeleton(model, request.bones, false);
    if (!skeleton) return std::nullopt;
    const auto part = file.actor_part(model, request.shape, request.kind, special);
    if (!part || file.attachment_bone(part->shape) >= request.bones) return std::nullopt;

    if (!outfit && (part->mix_alpha ? bool(request.color_binding) != bool(request.opacity_binding)
                                  : bool(request.opacity_binding)))
        return std::nullopt;
    const auto live_face_texture = [&](uint64_t binding, std::string_view role) -> const TextureRecord* {
        if (!binding || binding >= member.size() - model) return nullptr;
        const auto* record = member.data() + model + binding;
        const auto textures = archive_->texture_records();
        const auto match = std::ranges::find_if(textures, [&](const auto& texture) {
            return texture.file.bytes(texture.info, 1).data() == record;
        });
        const auto prefix = std::string(part->material) + std::string(role) + ".";
        return match != textures.end() && match->name.starts_with(prefix) && numbered_texture(match->name, role)
            ? &*match : nullptr;
    };
    auto albedo = part->color;
    const bool expression = !outfit && !attachment && request.color_binding;
    if (expression) {
        if (part->material != "mEye" && part->material != "mMouth") return std::nullopt;
        const auto* match = live_face_texture(request.color_binding, "_Alb");
        if (!match) return std::nullopt;
        albedo = match->name;
    }

    std::optional<GameAssetArchive> maps;
    if (outfit) {
        std::string_view category, species;
        if (special) {
            constexpr std::pair<std::string_view, std::string_view> garments[]{
                {"NpcSpTops", "mTops"}, {"NpcSpBottoms", "mBottoms"}, {"NpcSpShoes", "mShoes"},
            };
            const auto garment = std::ranges::find_if(garments, [&](const auto& entry) {
                return name.starts_with(entry.first);
            });
            if (garment == std::end(garments) || name.size() <= garment->first.size() + 3) return std::nullopt;
            category = garment->second;
            species = name.substr(garment->first.size(), 3);
            if (part->material != category && part->material != "mSoftmesh") return std::nullopt;
        } else {
            if (!name.starts_with("NpcNmlTops") || part->material != "mTops" || part->mode != "mask" ||
                part->opacity.empty()) return std::nullopt;
            category = "mTops";
        }
        const std::string category_name(category);
        if (albedo != category_name + "_Alb" || (!part->opacity.empty() && part->opacity != category_name + "_OP") ||
            (!part->opacity.empty()) != bool(request.opacity_binding)) return std::nullopt;
        if (category == "mShoes") {
            if (!matches_outfit(albedo, part->opacity, request.color_binding, request.opacity_binding))
                return std::nullopt;
        } else {
            const auto prefix = category == "mBottoms" ? "BottomsTex" : "TopsTex";
            maps = find_outfit_archive(request.opened_outfits, prefix, albedo, part->opacity, request.color_binding,
                                       request.opacity_binding, species);
            if (!maps) return std::nullopt;
        }
    } else if (attachment && request.color_binding) {
        if (part->material == "mReBody" && albedo == "mReBody_Alb")
            maps = select_variant({{}, request.color_binding}, "ReBody", true);
        else if (part->material == "mReFabric" && albedo == "mReFabric_Alb")
            maps = select_variant({{}, request.color_binding}, "ReFabric", true);
        else return std::nullopt;
    }

    const auto& source = maps ? *maps : *this;
    std::optional<Texture> color;
    if (request.block_albedo && request.kind == ActorAssetKind::body) {
        try {
            const auto* authored = archive_->texture(albedo);
            if (authored && file.actor_albedo_sampler(model, *part)) color = actor_albedo_blocks(*authored);
        } catch (const std::invalid_argument&) {
            // A missing or unsupported mip keeps the original decoded albedo available.
        }
    }
    if (!color) color = source.texture(albedo);
    if (!color) return std::nullopt;
    if (!part->opacity.empty()) {
        const auto* mask = source.archive_->texture(part->opacity);
        if (!mask && attachment && maps) mask = archive_->texture(part->opacity);
        if (!mask) return std::nullopt;
        color = apply_opacity(std::move(*color), decode_color(*mask, true));
        if (umbrella && part->cutoff)
            attach_authored_mips(*color, source.archive_->texture(albedo), mask);
    } else if (part->mix_alpha) {
        const auto* albedo_record = source.archive_->texture(albedo);
        const auto* mix = expression ? live_face_texture(request.opacity_binding, "_Mix") :
            source.archive_->texture(std::string(part->material) + "_Mix.0");
        if (!albedo_record || albedo_record->file.u32(albedo_record->info + 0x1c) != 0x2006 ||
            albedo_record->file.u32(albedo_record->info + 0x58) != 0x05040302 ||
            !mix || mix->file.u32(mix->info + 0x1c) != 0x2001 || mix->file.u32(mix->info + 0x58) != 0x05040302 ||
            mix->file.u16(mix->info + 0x18) != 1) return std::nullopt;
        const auto mask = decode_color(*mix, false);
        if (color->width != mask.width || color->height != mask.height) return std::nullopt;
        for (size_t i = 3; i < color->rgba.size(); i += 4) color->rgba[i] = mask.rgba[i];
        color->clamp = true;
    }
    if (part->soft_depth)
        for (size_t i = 3; i < color->rgba.size(); i += 4) color->rgba[i] = 255;

    DecodedActorSection result{{}, std::string(part->material), std::string(albedo), source.archive_->name};
    auto mesh = file.geometry(model, part->shape, true);
    if (request.kind == ActorAssetKind::body && !special)
        mesh.rigid_wave = file.drum_without_wave(model, part->shape);
    if (const auto rigid = file.rigid_attachment(part->shape)) {
        result.model.attachment = *rigid;
    } else {
        size_t authored_bindings = 0;
        file.attach_skin(mesh, part->shape, *skeleton, result.model.bindings, authored_bindings);
        mesh.joint_count = static_cast<uint32_t>(result.model.bindings.size());
        result.model.attachment = -1;
    }
    mesh.texture = 0;
    mesh.alpha_cutoff = part->cutoff;
    mesh.alpha_blend = part->blend != BlendFaces::none;
    mesh.soft_depth = part->soft_depth;
    if (part->mix_alpha) {
        mesh.front_faces_only = true;
        mesh.vertex_coverage.assign(mesh.positions.size(), 1.f);
    }
    if (part->blend == BlendFaces::back || part->blend == BlendFaces::both)
        reverse_blend_faces(mesh.indices, part->blend == BlendFaces::both);
    result.model.scene.textures.push_back(std::move(*color));
    const bool park_outfit = outfit && !special && mesh.alpha_cutoff && !mesh.skin.empty();
    const bool park_attachment = attachment && part->mode == "opaque" && part->opacity.empty();
    if (request.park_surfaces && (park_outfit || park_attachment)) {
        // Keep the actor's evaluated placement and the archive selected by its live texture bindings.
        const ModelSection section{.shape = part->shape, .material = part->material, .color = albedo,
                                   .opacity = part->opacity, .alpha_cutoff = part->cutoff};
        if (file.single_mesh(section))
            attach_park_equipment_maps(result.model.scene, mesh, file, model, section,
                                       [&](std::string_view slot) { return source.archive_->texture(slot); });
    }
    result.model.scene.meshes.push_back(std::move(mesh));
    return result;
}

std::optional<DecodedGameModel> GameAssetArchive::room_surface(std::string_view model, uint32_t bones, uint32_t shape,
                                                             std::string_view finish, bool park_surfaces,
                                                             const ArchiveLookup& lookup) const {
    if (!model.starts_with("RoomMdl") || (!finish.empty() && !finish.starts_with("RoomTex")))
        return std::nullopt;
    const ModelFile file(model_member(archive_->members));
    const auto record = file.model_record(model);
    const auto skeleton = file.skeleton(record, bones);
    if (!skeleton) return std::nullopt;
    const auto section = file.room_section(record, shape, bones > 1);
    if (!section || section->name.empty()) return std::nullopt;
    const auto room_archive = [&](std::string_view name) {
        return lookup ? lookup(name) : GameAssetArchive(archive_->romfs, name);
    };
    std::optional<GameAssetArchive> shared;
    const auto room_texture = [&](std::string_view name, bool mask) {
        if (auto found = texture(name, mask)) return found;
        if (!shared) shared.emplace(room_archive("RoomTexShareTexture"));
        return shared->texture(name, mask);
    };
    auto color = section->color.empty() ? std::nullopt : texture(section->color);
    std::optional<GameAssetArchive> finish_archive;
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
        finish_archive.emplace(room_archive(finish));
        if (const auto* albedo = finish_archive->archive_->texture(std::string(finish) + "_Alb")) {
            color = decode_color(*albedo, false);
            if (const auto address_v = file.room_finish_address_v(record, *section)) {
                attach_authored_mips(*color, albedo);
                color->anisotropic_4x = true;
                color->clamp_v = *address_v == SamplerAddress::clamp;
            }
        }
    }
    if (!color && finish.empty() && !section->color.empty()) color = room_texture(section->color, false);
    if (!color && !section->tint) return std::nullopt;
    if (!section->opacity.empty()) {
        const auto opacity = room_texture(section->opacity, true);
        if (!opacity) return std::nullopt;
        color = section->tint ? tint_opacity(*opacity, *section->tint) : apply_opacity(std::move(*color), *opacity);
    }
    DecodedGameModel result{};
    auto mesh = file.geometry(record, section->shape, true);
    size_t authored_bindings = 0;
    file.attach_skin(mesh, section->shape, *skeleton, result.bindings, authored_bindings);
    mesh.joint_count = static_cast<uint32_t>(result.bindings.size());
    mesh.texture = 0;
    mesh.alpha_cutoff = section->alpha_cutoff;
    mesh.front_faces_only = section->front_faces_only;
    mesh.alpha_blend = section->alpha_blend;
    if (mesh.front_faces_only) mesh.vertex_coverage.assign(mesh.positions.size(), 1.0f);
    result.scene.textures.push_back(std::move(*color));
    if (park_surfaces && finish_archive) {
        try {
            if (const auto material = file.park_room_surface(record, *section)) {
                const auto source = [&](std::string_view suffix) {
                    return finish_archive->archive_->texture(std::string(finish).append(suffix));
                };
                attach_park_room_maps(result.scene, mesh, file, *section, *material, source("_Alb"), source("_Nrm"),
                                      source("_Mix"));
            }
        } catch (const std::invalid_argument&) {
            // A finish without the supported Park inputs still has its ordinary color draw.
        }
    }
    result.scene.meshes.push_back(std::move(mesh));
    return result;
}

std::optional<HomeRoomProbeEnvironmentSource> GameAssetArchive::home_room_probe_environment(uint32_t binding) const {
    if (archive_->name != room_environment::archive) return {};
    const auto slots = room_environment::textures(binding);
    if (std::ranges::any_of(slots, [](auto slot) { return slot >= room_environment::texture_count; })) return {};
    try {
        const ModelFile file(model_member(archive_->members));
        HomeRoomProbeEnvironmentSource backdrop{.mesh = file.home_probe_environment()};
        for (const auto slot : slots) {
            if (std::ranges::find(backdrop.images, slot, &std::pair<uint8_t, Texture>::first) != backdrop.images.end())
                continue;
            const auto* source = archive_->texture(room_environment::texture_name(slot));
            if (!complete_park_room_texture(source, 0x1a06, 0x05040302)) return {};
            auto image = decode_park_color_blocks(*source);
            if (image.width != 512 || image.height != 256 || !valid_texture_mips(image)) return {};
            backdrop.images.emplace_back(slot, std::move(image));
        }
        return backdrop;
    } catch (const std::invalid_argument&) {
        return {};
    }
}

std::optional<HomeRoomProbeSurface> GameAssetArchive::home_room_probe_surface(const HomeRoomProbeSurfaceKey& key,
                                                                            const GameAssetArchive& finish,
                                                                            const GameAssetArchive& shared_textures) const {
    if (!valid_home_room_probe_size(key.room_size)) return {};
    // Floors with a 10-unit side have separate Main and Sub materials.
    const bool floor = std::ranges::max(key.room_size) <= 8 && home_room_probe_sized_model(key, "RoomMdlFloor");
    const bool wall = (key.model == "RoomMdlWall" && key.shape == 0) ||
                      (key.model == "RoomMdlWindowWallSquare2m" && key.shape == 1) ||
                      (key.model == "RoomMdlEntranceNml2m" && key.shape == 4);
    if ((!floor && !wall) || key.model != archive_->name ||
        key.finish != finish.archive_->name || !key.finish.starts_with(floor ? "RoomTexFloor" : "RoomTexWall") ||
        shared_textures.archive_->name != "RoomTexShareTexture" || finish.archive_->romfs != archive_->romfs ||
        shared_textures.archive_->romfs != archive_->romfs)
        return {};
    const auto room_ao = home_room_probe_occlusion(key, floor);
    if (!room_ao) return {};

    try {
        const ModelFile file(model_member(archive_->members));
        const auto model = file.model_record(key.model);
        const auto section = file.room_section(model, key.shape, false);
        if (!section || section->color != (floor ? "mDummyFloor_Alb" : "mDummyWall_Alb")) return {};
        auto surface = file.park_room_surface(model, *section);
        const auto material = file.park_room_probe_material(model, *section);
        if (!surface || !material) return {};

        const auto texture = [&](std::string_view suffix) {
            return finish.archive_->texture(std::string(key.finish).append(suffix));
        };
        auto maps = decode_park_room_maps(texture("_Alb"), texture("_Nrm"), texture("_Mix"), wall);
        if (!maps) return {};
        const auto shared_map = [&](std::string_view name) { return shared_textures.archive_->texture(name); };
        auto occlusion = decode_park_room_bc4(shared_map(room_ao->texture), room_ao->width, room_ao->height, wall);
        if (!occlusion) return {};
        auto detail = floor ? decode_park_room_bc4(shared_map("RoomTexShareTextureFloor_FlrGrd"), 512, 512, false) :
                              decode_park_room_bc4(texture("_Hgt"), (*maps)[0].width, (*maps)[0].height, true);
        if (!detail) return {};

        auto mesh = file.geometry(model, section->shape, true);
        file.attach_surface_basis(mesh, section->shape, true);
        mesh.front_faces_only = true;
        mesh.texture = 0;
        surface->albedo = 0;
        surface->normal = 1;
        surface->mix = 2;
        mesh.park_surface = *surface;
        return HomeRoomProbeSurface{std::move(mesh), std::move(*maps), *material, std::move(*occlusion),
                                    floor ? std::move(detail) : std::nullopt, wall ? std::move(detail) : std::nullopt};
    } catch (const std::invalid_argument&) {
        return {};
    }
}

std::optional<RoomProbeWindowAsset> GameAssetArchive::room_probe_windows(const GameAssetArchive& shared) const {
    if (archive_->name != room_probe_window_archive || shared.archive_->name != room_probe_window_texture_archive ||
        archive_->romfs != shared.archive_->romfs) return {};
    try {
        const ModelFile file(model_member(archive_->members));
        RoomProbeWindowAsset asset;
        for (size_t section = 0; section < asset.sections.size(); ++section) {
            auto geometry = file.room_probe_window_section(section);
            if (!geometry) return {};
            asset.sections[section] = std::move(*geometry);
        }
        const auto* gradient = shared.archive_->texture("mWindowEnvColor_Grd");
        const auto* mask = shared.archive_->texture("mWindowEnv_Emm");
        const auto matches = [](const TextureRecord* record, uint32_t format, uint32_t swizzle,
                                uint32_t width, uint32_t height, uint16_t mips) {
            if (!record) return false;
            const auto& [file, info, name] = *record;
            return file.u32(info + 0x1c) == format && file.u32(info + 0x58) == swizzle &&
                file.u32(info + 0x24) == width && file.u32(info + 0x28) == height &&
                file.u32(info + 0x2c) == 1 && file.u32(info + 0x30) == 1 &&
                file.u16(info + 0x16) == mips && file.u16(info + 0x18) == 1;
        };
        if (!matches(gradient, 0x0b06, 0x01040302, 64, 16, 1) ||
            !matches(mask, 0x1d01, 0x02020202, asset.mask_extent, asset.mask_extent,
                     static_cast<uint16_t>(asset.emission_mask.size()))) return {};
        asset.gradient = decode_color(*gradient, false);
        asset.gradient.srgb = true;
        asset.gradient.clamp = true;
        asset.gradient.anisotropic_4x = true;
        for (size_t i = 3; i < asset.gradient.rgba.size(); i += 4) asset.gradient.rgba[i] = 255;
        for (uint32_t level = 0; level < asset.emission_mask.size(); ++level)
            asset.emission_mask[level] = untile_level(*mask, 4, 8, 0, level).bytes;
        return asset;
    } catch (const std::invalid_argument&) {
        return {};
    }
}

std::optional<RoomProbeSubmeshes> GameAssetArchive::room_probe_submeshes(std::string_view model_name,
                                                                        uint32_t ordinal, uint32_t lod) const {
    try {
        const ModelFile file(model_member(archive_->members));
        return file.room_probe_submeshes(file.model_record(model_name), ordinal, lod);
    } catch (const std::invalid_argument&) {
        return {};
    }
}

std::array<Texture, 4> GameAssetArchive::park_grass_textures(const RoomProbeArchiveLookup& lookup, bool include_mix) const {
    struct Source {
        std::string_view name;
        uint32_t format, swizzle, width, height, levels;
    };
    constexpr std::array sources{
        Source{"mGrass_Nrm", 0x1e02, 0x01000302, 256, 256, 9},
        Source{"mGrass_Mix", 0x2001, 0x05040302, 256, 256, 9},
        Source{"mGrass_Grd", 0x0b06, 0x05040302, 64, 48, 1},
        Source{"mGrass_GrdEdge", 0x0b06, 0x01040302, 32, 48, 1},
    };
    std::array<Texture, sources.size()> textures{};
    for (size_t i = 0; i < sources.size(); ++i) {
        if (i == 1 && !include_mix) continue;
        const auto& spec = sources[i];
        const std::string sidecar = archive_->name + "_Tex_" + std::string(spec.name);
        if (!lookup && !std::filesystem::is_regular_file(archive_->romfs / "Model" / (sidecar + ".Nin_NX_NVN.zs")))
            throw std::invalid_argument("missing indoor Park grass sidecar " + sidecar);
        const auto owner = lookup ? lookup(sidecar) : GameAssetArchive(archive_->romfs, sidecar);
        if (owner.archive_->romfs != archive_->romfs || owner.archive_->name != sidecar)
            throw std::invalid_argument("unexpected indoor Park grass texture owner " + sidecar);
        const auto* source = owner.archive_->texture(spec.name);
        if (!source || source->file.u32(source->info + 0x1c) != spec.format ||
            source->file.u32(source->info + 0x58) != spec.swizzle || source->file.u16(source->info + 0x18) != 1 ||
            source->file.u16(source->info + 0x16) != spec.levels ||
            source->file.u32(source->info + 0x24) != spec.width || source->file.u32(source->info + 0x28) != spec.height)
            throw std::invalid_argument("unexpected indoor Park grass texture layout " + std::string(spec.name));
        auto& texture = textures[i];
        if (spec.format == 0x1e02) {
            auto normal = decode_surface_normal(*source, true);
            if (!normal) throw std::invalid_argument("invalid indoor Park grass signed normal");
            texture = std::move(*normal);
        } else if (spec.format == 0x2001) {
            texture = decode_park_color_blocks(*source, true);
        } else {
            texture = decode_color(*source, false);
            if (!apply_park_texture_alpha(texture, spec.swizzle))
                throw std::invalid_argument("invalid indoor Park grass gradation channels");
            texture.srgb = texture.clamp = true;
        }
        texture.anisotropic_4x = true;
        if (!valid_texture_mips(texture) || texture.lower_mips.size() + 1 != spec.levels)
            throw std::invalid_argument("incomplete indoor Park grass mip chain");
    }
    return textures;
}

std::optional<RoomProbeGrassSource> GameAssetArchive::room_probe_grass(
    std::string_view model_name, uint32_t ordinal, const RoomProbeArchiveLookup& lookup) const {
    if (ordinal >= 32 || !(room_probe_grass_shape_mask(archive_->name, model_name) & (1u << ordinal))) return {};
    try {
        const ModelFile file(model_member(archive_->members));
        const auto model = file.model_record(model_name);
        auto submeshes = file.room_probe_submeshes(model, ordinal, 0);
        auto geometry = file.park_grass(model, file.shape_record(model, ordinal));
        if (!geometry || geometry->indices.size() != submeshes.index_count) return {};
        return RoomProbeGrassSource{std::move(*geometry), std::move(submeshes), park_grass_textures(lookup)};
    } catch (const std::invalid_argument&) {
        return {};
    } catch (const std::filesystem::filesystem_error&) {
        return {};
    }
}

std::optional<RoomProbeGrassXluSource> GameAssetArchive::room_probe_grass_xlu(
    std::string_view model_name, uint32_t ordinal, const RoomProbeArchiveLookup& lookup) const {
    if (!room_probe_grass_xlu_shape(archive_->name, model_name, ordinal)) return {};
    try {
        const ModelFile file(model_member(archive_->members));
        const auto model = file.model_record(model_name);
        const auto shape = file.shape_record(model, ordinal);
        const auto material = file.room_probe_grass_xlu_material(model, shape);
        if (!material) return {};
        RoomProbeGrassXluSource result{};
        result.material = *material;
        if (!file.room_probe_grass_xlu_geometry(model, shape, result)) return {};
        result.submeshes = file.room_probe_submeshes(model, ordinal, 0);
        if (result.submeshes.index_count != result.geometry.indices.size()) return {};

        const auto read = [&](std::string_view name, uint32_t format, uint32_t swizzle,
                              const auto& decode) -> std::optional<Texture> {
            const auto sidecar = archive_->name + "_Tex_" + std::string(name);
            const auto owner = lookup ? lookup(sidecar) : GameAssetArchive(archive_->romfs, sidecar);
            if (owner.archive_->romfs != archive_->romfs || owner.archive_->name != sidecar) return {};
            const auto* texture = owner.archive_->texture(name);
            if (!texture || texture->file.u32(texture->info + 0x1c) != format ||
                texture->file.u32(texture->info + 0x58) != swizzle || texture->file.u16(texture->info + 0x18) != 1 ||
                texture->file.u32(texture->info + 0x24) != 128 || texture->file.u32(texture->info + 0x28) != 256 ||
                texture->file.u16(texture->info + 0x16) != 9) return {};
            auto decoded = decode(*texture);
            if (!decoded || !valid_texture_mips(*decoded) || decoded->lower_mips.size() != 8) return {};
            decoded->anisotropic_4x = true;
            return decoded;
        };
        auto detail = read("mGrassXlu_Nrm", 0x1e02, 0x01000302, [](const TextureRecord& texture) {
            return decode_surface_normal(texture, true);
        });
        auto opacity = read("mGrassXlu_OP", 0x1d01, 0x02020202,
            [](const TextureRecord& texture) -> std::optional<Texture> {
                auto [width, height, blocks] = untile_base_level(texture, 4, 8);
                Texture result{.width = width, .height = height, .rgba = std::move(blocks), .bc4 = true};
                result.lower_mips.reserve(8);
                for (uint32_t level = 1; level < 9; ++level)
                    result.lower_mips.push_back(untile_level(texture, 4, 8, 0, level).bytes);
                return result;
            });
        if (!detail || !opacity) return {};
        auto original = park_grass_textures(lookup);
        result.textures = {std::move(original[0]), std::move(*detail), std::move(original[1]), std::move(*opacity),
                           std::move(original[2]), std::move(original[3])};
        return result;
    } catch (const std::invalid_argument&) {
        return {};
    } catch (const std::filesystem::filesystem_error&) {
        return {};
    }
}

std::optional<RoomProbeProcGrassSource> GameAssetArchive::room_probe_proc_grass(
    std::string_view model_name, uint32_t ordinal, const RoomProbeArchiveLookup& lookup) const {
    if (!room_probe_proc_grass_section(archive_->name, model_name, ordinal)) return {};
    try {
        const ModelFile file(model_member(archive_->members));
        const auto model = file.model_record(model_name);
        auto source = file.room_probe_proc_grass(model, file.shape_record(model, ordinal));
        if (!source) return {};
        source->submeshes = file.room_probe_submeshes(model, ordinal, 0);
        if (source->indices.size() != source->submeshes.index_count) return {};
        auto maps = park_grass_textures(lookup, false);
        source->maps = {std::move(maps[0]), std::move(maps[2]), std::move(maps[3])};
        return source;
    } catch (const std::invalid_argument&) {
        return {};
    } catch (const std::filesystem::filesystem_error&) {
        return {};
    }
}

std::optional<RoomProbeCliffFringeSource> GameAssetArchive::room_probe_cliff_fringe(
    std::string_view model_name, uint32_t ordinal, const RoomProbeArchiveLookup& lookup) const {
    const auto expected = room_probe_cliff_fringe_shape(archive_->name, model_name, ordinal);
    if (expected.empty()) return {};
    try {
        const ModelFile file(model_member(archive_->members));
        const auto model = file.model_record(model_name);
        const auto shape = file.shape_record(model, ordinal);
        auto material = file.room_probe_cliff_fringe_material(model, shape, expected);
        if (!material) return {};
        auto geometry = file.room_probe_cliff_fringe_geometry(model, shape);
        auto submeshes = file.room_probe_submeshes(model, ordinal, 0);
        if (!geometry || submeshes.index_count != geometry->indices.size()) return {};

        struct Map { std::string_view name; uint32_t format, swizzle, width, height, mips; };
        constexpr std::array maps{
            Map{"mGrassCliffXlu_AlbGry", 0x1d01, 0x02020202, 1024, 32, 11},
            Map{"mGrassCliffXlu_Nrm", 0x1e02, 0x01000302, 1024, 32, 11},
            Map{"mGrassCliffXlu_Mix", 0x1a01, 0x04040302, 1024, 32, 11},
            Map{"mGrassCliffXlu_OP", 0x1d01, 0x02020202, 1024, 32, 11},
            Map{"mGrass_Grd", 0x0b06, 0x05040302, 64, 48, 1},
            Map{"mGrass_GrdEdge", 0x0b06, 0x01040302, 32, 48, 1},
        };
        RoomProbeCliffFringeSource result{std::move(*geometry), std::move(submeshes), *material, {}};
        for (size_t i = 0; i < maps.size(); ++i) {
            const auto& map = maps[i];
            const auto name = archive_->name + "_Tex_" + std::string(map.name);
            const auto owner = lookup ? lookup(name) : GameAssetArchive(archive_->romfs, name);
            if (owner.archive_->romfs != archive_->romfs || owner.archive_->name != name) return {};
            const auto* original = owner.archive_->texture(map.name);
            if (!original || original->file.u32(original->info + 0x1c) != map.format ||
                original->file.u32(original->info + 0x58) != map.swizzle ||
                original->file.u32(original->info + 0x24) != map.width ||
                original->file.u32(original->info + 0x28) != map.height ||
                original->file.u16(original->info + 0x18) != 1 ||
                original->file.u16(original->info + 0x16) != map.mips) return {};
            auto& texture = result.textures[i];
            switch (map.format) {
            case 0x1d01: {
                auto [width, height, blocks] = untile_base_level(*original, 4, 8);
                texture = {.width = width, .height = height, .rgba = std::move(blocks), .bc4 = true};
                texture.lower_mips.reserve(map.mips - 1);
                for (uint32_t level = 1; level < map.mips; ++level)
                    texture.lower_mips.push_back(untile_level(*original, 4, 8, 0, level).bytes);
                break;
            }
            case 0x1e02: {
                auto normal = decode_surface_normal(*original, true);
                if (!normal) return {};
                texture = std::move(*normal);
                break;
            }
            case 0x1a01:
                texture = decode_park_color_blocks(*original);
                break;
            case 0x0b06:
                texture = decode_color(*original, false);
                if (!apply_park_texture_alpha(texture, map.swizzle)) return {};
                texture.clamp = texture.srgb = true;
                break;
            default:
                return {};
            }
            texture.clamp_v = !texture.clamp;
            texture.anisotropic_4x = true;
            if (!valid_texture_mips(texture)) return {};
        }
        return result;
    } catch (const std::invalid_argument&) {
        return {};
    } catch (const std::filesystem::filesystem_error&) {
        return {};
    }
}

std::optional<RoomProbeSoilRoadSource> GameAssetArchive::room_probe_soil_road(
    std::string_view model_name, uint32_t ordinal, const RoomProbeArchiveLookup& lookup) const {
    if (!room_probe_soil_road_key(archive_->name, model_name, ordinal)) return {};
    try {
        const ModelFile file(model_member(archive_->members));
        const auto model = file.model_record(model_name);
        const auto shape = file.shape_record(model, ordinal);
        auto material = file.room_probe_soil_road_material(model, shape);
        if (!material) return {};
        auto geometry = file.room_probe_soil_road_geometry(model, shape);
        auto submeshes = file.room_probe_submeshes(model, ordinal, 0);
        if (!geometry || submeshes.index_count != geometry->indices.size()) return {};

        struct Map {
            std::string_view name;
            uint32_t format, swizzle, width, height, mips;
        };
        constexpr std::array maps{
            Map{"mRoadSoil_Nrm", 0x1e02, 0x01000302, 256, 256, 9},
            Map{"mRoadSoil_NrmOry", 0x1e02, 0x01000302, 256, 256, 9},
            Map{"mRoadSoil_Mix", 0x2001, 0x05040302, 256, 256, 9},
            Map{"mRoadSoil_Grd", 0x0b06, 0x01040302, 64, 48, 1},
        };
        RoomProbeSoilRoadSource result{std::move(*geometry), std::move(submeshes), *material, {}};
        for (size_t i = 0; i < maps.size(); ++i) {
            const auto& spec = maps[i];
            const auto name = archive_->name + "_Tex_" + std::string(spec.name);
            const auto owner = lookup ? lookup(name) : GameAssetArchive(archive_->romfs, name);
            if (owner.archive_->romfs != archive_->romfs || owner.archive_->name != name) return {};
            const auto* original = owner.archive_->texture(spec.name);
            if (!original || original->file.u32(original->info + 0x1c) != spec.format ||
                original->file.u32(original->info + 0x58) != spec.swizzle ||
                original->file.u32(original->info + 0x24) != spec.width ||
                original->file.u32(original->info + 0x28) != spec.height ||
                original->file.u16(original->info + 0x18) != 1 ||
                original->file.u16(original->info + 0x16) != spec.mips) return {};
            auto& texture = result.textures[i];
            if (spec.format == 0x1e02) {
                auto normal = decode_surface_normal(*original, true);
                if (!normal) return {};
                texture = std::move(*normal);
            } else if (spec.format == 0x2001) {
                texture = decode_park_color_blocks(*original, true);
            } else {
                texture = decode_color(*original, false);
                if (!apply_park_texture_alpha(texture, spec.swizzle)) return {};
                texture.srgb = texture.clamp = true;
            }
            texture.anisotropic_4x = true;
            if (!valid_texture_mips(texture)) return {};
        }
        return result;
    } catch (const std::invalid_argument&) {
        return {};
    } catch (const std::filesystem::filesystem_error&) {
        return {};
    }
}

std::optional<RoomProbeOpaqueSource> GameAssetArchive::room_probe_opaque(
    std::string_view model_name, uint32_t ordinal, std::optional<RoomProbeOpaqueProfile> requested,
    const RoomProbeArchiveLookup& lookup) const {
    const bool greenhouse = archive_->name == "IdrMuseumInsect_0";
    const bool nameboard = archive_->name == model_name &&
        (model_name == "IdrObjNameBoardMuseumInsect0MetalPlate01" || model_name == "IdrObjNameBoardMuseumInsect0MetalPlate02");
    if (!greenhouse && !nameboard) return {};
    if (requested && *requested > RoomProbeOpaqueProfile::room_detail && !greenhouse) return {};

    try {
        const ModelFile file(model_member(archive_->members));
        const auto model = file.model_record(model_name);
        uint64_t shape = 0;
        std::array<std::string_view, 4> names{};
        const auto material = file.room_probe_opaque_material(model, ordinal, requested, shape, names);
        if (!material) return {};

        std::array<std::string, 3> owners;
        std::array<Texture, 3> maps;
        std::optional<RoomProbeOpacity> opacity;
        const bool foliage = material->profile == RoomProbeOpaqueProfile::cutout_foliage;
        constexpr std::array<uint32_t, 4> formats{0x1a06, 0x1e02, 0x1a01, 0x1d01};
        const std::array<uint32_t, 4> swizzles{0x05040302, 0x01000302, foliage ? 0x01000302u : 0x04040302u, 0x02020202};
        const size_t slots = foliage ? 4 : 3;
        for (size_t i = 0; i < slots; ++i) {
            // Stock opens each greenhouse texture sidecar by FMAT name. Both
            // nameboard models embed their own copies in their original BFRES.
            auto owner_name = greenhouse ? archive_->name + "_Tex_" + std::string(names[i]) : archive_->name;
            auto owner = archive_;
            if (greenhouse) {
                owner = lookup ? lookup(owner_name).archive_ : std::make_shared<Archive>(archive_->romfs, owner_name);
                if (!owner || owner->name != owner_name || owner->romfs != archive_->romfs) return {};
            }
            const auto* record = owner->texture(names[i]);
            if (!record) return {};
            const auto& [data, info, name] = *record;
            const auto width = data.u32(info + 0x24), height = data.u32(info + 0x28);
            const auto levels = data.u16(info + 0x16);
            if (data.u32(info + 0x1c) != formats[i] || data.u32(info + 0x58) != swizzles[i] ||
                data.u16(info + 0x12) != 0 || data.u16(info + 0x18) != 1 || data.u32(info + 0x2c) != 1 ||
                data.u32(info + 0x30) != 1 || !width || !height || levels != std::bit_width(std::max(width, height)))
                return {};
            if (i == 3) {
                opacity.emplace(RoomProbeOpacity{.width = width, .height = height, .texture_archive = std::move(owner_name)});
                opacity->mips.reserve(levels);
                for (uint32_t level = 0; level < levels; ++level)
                    opacity->mips.push_back(untile_level(*record, 4, 8, 0, level).bytes);
                continue;
            }
            owners[i] = std::move(owner_name);
            if (i == 1) {
                auto normal = decode_surface_normal(*record, true);
                if (!normal) return {};
                maps[i] = std::move(*normal);
                maps[i].anisotropic_4x = true;
            } else {
                maps[i] = decode_park_color_blocks(*record);
            }
            if (!valid_texture_mips(maps[i]) || maps[i].rgba.size() != texture_payload_bytes(maps[i])) return {};
        }
        auto geometry = file.geometry(model, shape, true);
        file.attach_surface_basis(geometry, shape);
        auto colors = material->profile == RoomProbeOpaqueProfile::wall_surface
            ? file.room_probe_wall_colors(shape, geometry.positions.size()) : std::vector<std::array<float, 4>>{};
        auto second_uv = material->profile == RoomProbeOpaqueProfile::wood_fence
            ? file.room_probe_fence_uv1(shape, geometry.positions.size()) : std::vector<std::array<float, 2>>{};
        return RoomProbeOpaqueSource{std::move(geometry), *material, std::move(maps[0]), std::move(maps[1]),
                                     std::move(maps[2]), std::move(owners), std::move(opacity), std::move(colors),
                                     std::move(second_uv)};
    } catch (const std::invalid_argument&) {
        return {};
    } catch (const std::filesystem::filesystem_error&) {
        return {};
    }
}

std::optional<HomeRoomProbeShellSource> GameAssetArchive::home_room_probe_shell(const HomeRoomProbeShellKey& key,
                                                                              const GameAssetArchive* shared_textures,
                                                                              const GameAssetArchive* finish,
                                                                              const GameAssetArchive* ceiling_finish) const {
    const auto& section = key.section;
    if (!valid_home_room_probe_size(section.room_size) || section.model != archive_->name) return {};
    const auto spec = std::ranges::find_if(home_probe_shells, [&](const HomeProbeShellSpec& candidate) {
        return candidate.ordinal == section.shape && (candidate.profile == HomeRoomProbeShellProfile::ceiling ?
            home_room_probe_sized_model(section, candidate.model) : candidate.model == section.model);
    });
    if (spec == std::end(home_probe_shells)) return {};

    const bool ceiling = spec->finish == HomeProbeFinish::ceiling_and_wall;
    const auto room_ao = home_room_probe_occlusion(section, ceiling);
    if (!room_ao) return {};
    const bool curtain = spec->finish == HomeProbeFinish::curtain;
    const bool glass = spec->profile == HomeRoomProbeShellProfile::window_glass;
    const bool stairs = spec->finish == HomeProbeFinish::stairs;
    const auto match = [&](const GameAssetArchive* source, std::string_view name, std::string_view prefix) {
        return source && source->archive_->romfs == archive_->romfs && name == source->archive_->name && name.starts_with(prefix);
    };
    const auto finish_prefix = curtain ? "RoomTexCurtain" : stairs ? "RoomTexStairs" : "RoomTexWall";
    if (spec->finish == HomeProbeFinish::embedded ? (finish || !section.finish.empty()) :
        !match(finish, section.finish, finish_prefix)) return {};
    if (ceiling ? !match(ceiling_finish, key.ceiling_finish, "RoomTexCeling") :
        (ceiling_finish || !key.ceiling_finish.empty())) return {};
    if ((ceiling || spec->profile == HomeRoomProbeShellProfile::landing) &&
        !match(shared_textures, "RoomTexShareTexture", "RoomTexShareTexture")) return {};

    try {
        const ModelFile file(model_member(archive_->members));
        const auto model = file.model_record(section.model);
        const auto decoded = file.home_probe_shell_section(model, *spec);
        if (!decoded) return {};
        constexpr std::array<std::string_view, 3> suffixes{"_Alb", "_Nrm", "_Mix"};
        std::array<const TextureRecord*, 3> textures{};
        for (size_t i = 0; i < textures.size(); ++i) {
            const auto* owner = ceiling && i ? ceiling_finish : finish;
            textures[i] = owner ? owner->archive_->texture(std::string(owner->archive_->name).append(suffixes[i])) :
                                  archive_->texture(decoded->maps[i].texture);
        }
        auto maps = decode_park_room_maps(textures[0], textures[1], textures[2], false, curtain);
        if (!maps) return {};
        for (size_t i = 0; i < maps->size(); ++i) (*maps)[i].clamp_v = decoded->maps[i].clamp_v;

        HomeRoomProbeShellSource result{.profile = spec->profile, .maps = std::move(*maps),
            .material = decoded->material, .tex_srt0_and_1 = decoded->tex_srt0_and_1,
            .dielectric_f0 = decoded->dielectric_f0, .roughness = decoded->roughness};
        if (const auto auxiliary = decoded->auxiliary) {
            auto blocks = glass ? decode_park_room_bc4(archive_->texture(auxiliary->texture),
                                                       result.maps[0].width, result.maps[0].height, auxiliary->clamp_v) :
                decode_park_room_bc4(shared_textures->archive_->texture(room_ao->texture),
                                     room_ao->width, room_ao->height, auxiliary->clamp_v);
            if (!blocks) return {};
            (glass ? result.opacity : result.occlusion) = std::move(blocks);
        }

        auto& mesh = result.mesh;
        mesh = file.geometry(model, decoded->shape, true);
        file.attach_surface_basis(mesh, decoded->shape, true);
        mesh.front_faces_only = true;
        mesh.alpha_blend = glass;
        mesh.texture = 0;
        if (ceiling) result.secondary_texcoords = file.home_probe_shell_uv1(decoded->shape, mesh.positions.size());
        if (spec->profile == HomeRoomProbeShellProfile::entrance_ceiling || spec->profile == HomeRoomProbeShellProfile::landing ||
            stairs)
            result.vertex_colors = file.home_probe_shell_colors(decoded->shape, mesh.positions.size());
        if (curtain) {
            const auto skeleton = file.skeleton(model, spec->bones);
            if (!skeleton) return {};
            size_t authored_bindings = 0;
            file.attach_skin(mesh, decoded->shape, *skeleton, result.bindings, authored_bindings);
            mesh.joint_count = static_cast<uint32_t>(result.bindings.size());
            if (!mesh.joint_count || mesh.skin.size() != mesh.positions.size()) return {};
        }
        return result;
    } catch (const std::invalid_argument&) {
        return {};
    }
}

std::optional<DecodedGameModel> GameAssetArchive::furniture(std::string_view model, uint32_t bones,
                                                           GameMaterialVariant body, GameMaterialVariant fabric,
                                                           bool park_surfaces, const ArchiveLookup& lookup) const {
    if (!model.starts_with("Ftr") || !archive_->name.starts_with("Ftr")) return std::nullopt;
    return assemble_model(model, bones, {.use = ModelUse::furniture, .body = body, .fabric = fabric,
                                         .park_surfaces = park_surfaces}, lookup);
}

static bool valid_animated_texture(const TextureRecord& record, const AnimatedTextureProfile& profile) {
    const auto& [file, info, name] = record;
    const auto channels = file.u32(info + 0x58);
    return file.u32(info + 0x1c) == 0x1a06 && (channels == 0x05040302 || (profile.emission() && channels == 0x01040302)) &&
        file.u32(info + 0x24) == profile.size && file.u32(info + 0x28) == profile.size &&
        file.u16(info + 0x16) == std::bit_width(profile.size) &&
        file.u16(info + 0x18) == 1 && file.u32(info + 0x2c) == 1 && file.u32(info + 0x30) == 1;
}

std::vector<AnimatedTextureBinding> GameAssetArchive::animated_texture_bindings(std::string_view model, uint32_t shape) const {
    const auto* profile = animated_texture_profile(model);
    if (model != archive_->name || !profile || shape != profile->shape) return {};
    const ModelFile file(model_member(archive_->members));
    auto sequence = file.animated_texture_names(*profile);
    if (!sequence) return {};
    if (std::ranges::find(sequence->names, sequence->initial) == sequence->names.end() && archive_->texture(sequence->initial))
        sequence->names.push_back(sequence->initial);
    std::vector<AnimatedTextureBinding> result;
    for (const auto name : sequence->names) {
        const auto* source = archive_->texture(name);
        if (!source || !valid_animated_texture(*source, *profile)) return {};
        const AnimatedTextureBinding binding{shape, profile->sampler, texture_fingerprint(texture_payload(*source))};
        if (!binding.fingerprint) return {};
        if (std::ranges::find(result, binding) == result.end()) result.push_back(binding);
    }
    return result;
}

std::optional<Texture> GameAssetArchive::animated_texture(std::string_view model, const AnimatedTextureBinding& binding) const {
    if (model != archive_->name || !valid_animated_texture_binding(model, binding)) return {};
    const auto& profile = *animated_texture_profile(model);
    const ModelFile file(model_member(archive_->members));
    auto sequence = file.animated_texture_names(profile);
    if (!sequence) return {};
    if (std::ranges::find(sequence->names, sequence->initial) == sequence->names.end())
        sequence->names.push_back(sequence->initial);
    for (const auto name : sequence->names) {
        const auto* source = archive_->texture(name);
        if (!source || !valid_animated_texture(*source, profile) ||
            texture_fingerprint(texture_payload(*source)) != binding.fingerprint) continue;
        auto texture = decode_park_color_blocks(*source);
        texture.clamp = !profile.emission();
        if (valid_texture_mips(texture) && texture.lower_mips.size() + 1 == std::bit_width(profile.size)) return texture;
    }
    return {};
}

uint64_t GameAssetArchive::television_program_signature(uint32_t frames) const {
    using namespace television_program;
    if (!archive_->name.starts_with(prefix) || !frames || frames > max_frames) return 0;
    uint64_t signature = initial_signature;
    for (uint32_t i = 0; i < frames; ++i) {
        const auto* image = archive_->texture(std::string(texture_prefix) + std::to_string(i));
        if (!image || image->file.u32(image->info + 0x1c) != 0x1a06 ||
            image->file.u32(image->info + 0x24) != width || image->file.u32(image->info + 0x28) != height)
            return 0;
        signature = include_frame(signature, texture_fingerprint(texture_payload(*image)));
    }
    return archive_->texture(std::string(texture_prefix) + std::to_string(frames)) ? 0 : signature;
}

std::optional<DecodedGameModel> GameAssetArchive::television(const GameAssetArchive& program, uint32_t frames,
                                                           uint32_t bones, GameMaterialVariant body) const {
    using namespace television_program;
    if (!model(archive_->name) || !program.television_program_signature(frames)) return {};
    auto decoded = furniture(archive_->name, bones, body, {});
    if (!decoded) return {};
    const ModelFile file(model_member(archive_->members));
    const auto record = file.model_record(archive_->name);
    constexpr std::array<std::string_view, 1> names{"mTv"};
    const auto screen = file.material_surface(record, names);
    const auto sections = file.sections(record, bones > 1, 0);
    const auto found = std::ranges::find_if(sections, [&](const auto& part) { return part && part->shape == screen.shape; });
    if (found == sections.end() || !*found || (*found)->alpha_cutoff || (*found)->alpha_blend ||
        (*found)->color != "mTv_Alb") return {};
    size_t mesh_index = 0;
    for (auto part = sections.begin(); part != found; ++part) mesh_index += !(*part)->name.empty();
    if (mesh_index >= decoded->scene.meshes.size()) return {};

    // Each authored frame gets a one-pixel gutter so the screen can sample its edge without bleeding.
    Texture atlas{frames * stride, height, std::vector<uint8_t>(size_t(frames) * stride * height * 4), true, true};
    for (uint32_t i = 0; i < frames; ++i) {
        const auto* source = program.archive_->texture(std::string(texture_prefix) + std::to_string(i));
        const auto image = decode_surface_emission(*source);
        if (!image) return {};
        for (uint32_t row = 0; row < height; ++row) {
            const auto src = image->rgba.begin() + row * width * 4;
            const auto dest = atlas.rgba.begin() + (row * atlas.width + i * stride) * 4;
            std::copy_n(src, 4, dest);
            std::copy_n(src, width * 4, dest + 4);
            std::copy_n(src + (width - 1) * 4, 4, dest + (stride - 1) * 4);
        }
    }
    auto& mesh = decoded->scene.meshes[mesh_index];
    mesh.surface_emission = SurfaceEmission{static_cast<uint32_t>(decoded->scene.textures.size()), frame_uv(0, frames),
                                            1.f, false, (*found)->ordinal};
    decoded->scene.textures.push_back(std::move(atlas));
    return decoded;
}

std::optional<DecodedGameModel> GameAssetArchive::field_model(std::string_view model, uint32_t bones,
                                                            GameMaterialVariant body, GameMaterialVariant fabric,
                                                            uint32_t shape_mask, bool park_surfaces, bool greenhouse_grass,
                                                            bool block_albedo) const {
    if (const auto* tree = interactive_tree(model)) {
        if (archive_->name != tree->archive || bones != tree->bones || !body.archive.empty() ||
            body.fingerprint || !fabric.archive.empty() || fabric.fingerprint) return {};
        const ModelFile file(model_member(archive_->members));
        const auto record = file.model_record(model);
        const auto skeleton = file.skeleton(record, bones, false);
        if (!skeleton) return {};
        DecodedGameModel result;
        result.attachment = -1;
        size_t authored_bindings{};
        for (const auto& section : file.interactive_tree_sections(record, shape_mask)) {
            if (section.alpha_blend || section.tint) continue;
            auto color = texture(section.color);
            const auto* mask = section.opacity.empty() ? nullptr : archive_->texture(section.opacity);
            if (!color || (section.alpha_cutoff.value_or(0.f) > 0.f && !mask)) return {};
            auto mesh = file.geometry(record, section.shape, true);
            file.attach_skin(mesh, section.shape, *skeleton, result.bindings, authored_bindings);
            mesh.alpha_cutoff = section.alpha_cutoff;
            mesh.front_faces_only = section.front_faces_only;
            if (mesh.front_faces_only) mesh.vertex_coverage.assign(mesh.positions.size(), 1.f);
            const auto first = static_cast<uint32_t>(result.scene.textures.size());
            if (tree->graded) {
                auto gradient = texture(file.field_gradient(record, section, "2"));
                if (!gradient) return {};
                gradient->srgb = gradient->clamp = gradient->repeat_v = true;
                result.scene.textures.push_back(std::move(*color));
                result.scene.textures.push_back(std::move(*gradient));
                mesh.foliage = FoliageTextures{first, first + 1, std::nullopt};
                if (mask) {
                    auto opacity = decode_color(*mask, false);
                    if (complete_park_room_texture(mask, 0x1d01, 0x02020202)) attach_authored_mips(opacity, mask);
                    opacity.anisotropic_4x = !opacity.lower_mips.empty();
                    mesh.foliage->opacity = first + 2;
                    mesh.foliage->authored_shadow_mips = opacity.anisotropic_4x;
                    result.scene.textures.push_back(std::move(opacity));
                }
            } else {
                mesh.texture = first;
                if (mask) color = apply_opacity(std::move(*color), decode_color(*mask, true));
                result.scene.textures.push_back(std::move(*color));
            }
            result.scene.meshes.push_back(std::move(mesh));
        }
        if (result.scene.meshes.empty() || result.bindings.empty()) return {};
        for (auto& mesh : result.scene.meshes) mesh.joint_count = static_cast<uint32_t>(result.bindings.size());
        return result;
    }
    const auto excavation = field_excavation::archive(model);
    if (!excavation.empty()) {
        if (archive_->name != excavation || bones != 1 || shape_mask || !body.archive.empty() ||
            body.fingerprint || !fabric.archive.empty() || fabric.fingerprint) return {};
        return assemble_field(model, bones, {}, {}, nullptr, 0, park_surfaces, greenhouse_grass, block_albedo);
    }
    const auto museum = museum_rooms::archive(model);
    if (!field_resource(archive_->name) || !archive_name(model) || !field_resource(model) ||
        (shape_mask && !field_section_mask_model(model)) || (!museum.empty() && archive_->name != museum))
        return std::nullopt;
    if ((tree_fruit_model(model) || harvested_produce_model(model)) &&
        (archive_->name != model || bones != 1 || !body.archive.empty() || body.fingerprint ||
         !fabric.archive.empty() || fabric.fingerprint)) return {};
    if (model == field_wisp_model) {
        if (archive_->name != model || bones != 2 || shape_mask > 3 || !body.archive.empty() || body.fingerprint ||
            !fabric.archive.empty() || fabric.fingerprint) return std::nullopt;
        const ModelFile file(model_member(archive_->members));
        const auto record = file.model_record(model);
        const auto skeleton = file.skeleton(record, bones, false);
        if (!skeleton) return std::nullopt;
        DecodedGameModel result;
        result.attachment = 1;
        for (uint32_t shape = 0; shape < 2; ++shape) {
            if (shape_mask && !(shape_mask & (1u << shape))) continue;
            const bool inner = shape == 0;
            auto mesh = file.wisp_shell(record, *skeleton, inner);
            const auto* color_source = archive_->texture(inner ? "mYutaro_Alb" : "mYutaroOut_Alb");
            const auto* normal_source = archive_->texture(inner ? "mYutaro_Nrm" : "mYutaroOut_Nrm");
            if (!mesh || !color_source || !normal_source) return std::nullopt;
            auto color = decode_surface_emission(*color_source);
            auto normal = decode_surface_normal(*normal_source);
            if (!color || !normal || color->width != 256 || color->height != 256 ||
                normal->width != 256 || normal->height != 256) return std::nullopt;
            mesh->texture = static_cast<uint32_t>(result.scene.textures.size());
            result.scene.textures.push_back(std::move(*color));
            mesh->wisp->normal = static_cast<uint32_t>(result.scene.textures.size());
            result.scene.textures.push_back(std::move(*normal));
            if (!inner) {
                const auto* source = archive_->texture("mYutaroOut_Ocl");
                if (!source || source->file.u32(source->info + 0x1c) != 0x1d01) return std::nullopt;
                mesh->wisp->occlusion = static_cast<uint32_t>(result.scene.textures.size());
                result.scene.textures.push_back(decode_color(*source, true));
            }
            result.scene.meshes.push_back(std::move(*mesh));
        }
        return result;
    }
    if (model == field_feather_model) {
        if (archive_->name != model || bones != 2 || shape_mask > 1 || !body.archive.empty() || body.fingerprint ||
            !fabric.archive.empty() || fabric.fingerprint) return std::nullopt;
        const ModelFile file(model_member(archive_->members));
        const auto record = file.model_record(model);
        const auto skeleton = file.skeleton(record, bones, false);
        if (!skeleton) return std::nullopt;
        auto mesh = file.feather_mesh(record, *skeleton);
        const auto* gray = archive_->texture("mFeather_AlbGry");
        const auto* grade = archive_->texture("mFeatherColor_Grd");
        if (!mesh || !gray || !grade || gray->file.u32(gray->info + 0x1c) != 0x1d01 ||
            grade->file.u32(grade->info + 0x1c) != 0x0b06) return std::nullopt;
        auto palette = decode_color(*grade, false);
        if (palette.width != 64 || palette.height != 16) return std::nullopt;
        palette.srgb = palette.clamp = palette.repeat_v = true;
        DecodedGameModel result;
        result.attachment = 1;
        result.scene.meshes.push_back(std::move(*mesh));
        result.scene.textures.push_back(decode_color(*gray, false));
        result.scene.textures.push_back(std::move(palette));
        return result;
    }
    return assemble_field(model, bones, body, fabric, nullptr, shape_mask, park_surfaces, greenhouse_grass, block_albedo);
}

std::optional<DecodedGameModel> GameAssetArchive::museum_exhibit(const GameMuseumExhibits& exhibits,
                                                                std::string_view model, uint32_t bones,
                                                                uint32_t shape_mask) const {
    if (archive_->name != museum_exhibits::archive_for_model(model) || !exhibits.contains(model) ||
        !bones || bones > 256 || !shape_mask)
        return std::nullopt;
    return assemble_field(model, bones, {}, {}, nullptr, shape_mask, false);
}

std::optional<DecodedGameModel> GameAssetArchive::localized_sign(std::string_view model, uint32_t bones, uint32_t shape,
                                                               GameMaterialVariant locale) const {
    if (archive_->name != model || !model.starts_with("Strc") || !locale.fingerprint || shape > 255)
        return std::nullopt;
    const ModelFile file(model_member(archive_->members));
    const auto albedo = file.sign_albedo(file.model_record(model), shape);
    if (albedo.empty()) return std::nullopt;

    const std::string prefix = std::string(model) + '_';
    const auto valid_locale = [&](std::string_view name) {
        if (!name.starts_with(prefix) || name.size() != prefix.size() + 4) return false;
        const auto code = name.substr(prefix.size());
        const auto upper = [](char ch) { return ch >= 'A' && ch <= 'Z'; };
        const auto lower = [](char ch) { return ch >= 'a' && ch <= 'z'; };
        return upper(code[0]) && upper(code[1]) && lower(code[2]) && lower(code[3]);
    };
    std::vector<std::string> candidates;
    if (!locale.archive.empty()) {
        if (!valid_locale(locale.archive)) return std::nullopt;
        candidates.emplace_back(locale.archive);
    } else {
        constexpr std::string_view suffix = ".Nin_NX_NVN.zs";
        for (const auto& entry : std::filesystem::directory_iterator(archive_->romfs / "Model")) {
            const auto filename = entry.path().filename().string();
            if (!filename.ends_with(suffix)) continue;
            const auto name = std::string_view(filename).substr(0, filename.size() - suffix.size());
            if (valid_locale(name)) candidates.emplace_back(name);
        }
        std::ranges::sort(candidates);
    }
    for (const auto& name : candidates) {
        if (!std::filesystem::is_regular_file(archive_->romfs / "Model" / (name + ".Nin_NX_NVN.zs"))) continue;
        const GameAssetArchive resource(archive_->romfs, name);
        if (!resource.matches_texture(albedo, locale.fingerprint)) continue;
        const FieldSign sign{shape, albedo, resource};
        auto result = assemble_field(model, bones, {}, {}, &sign);
        if (result) result->variants[0] = name;
        return result;
    }
    return std::nullopt;
}

std::optional<DecodedGameModel> GameAssetArchive::assemble_field(std::string_view model, uint32_t bones,
                                                                GameMaterialVariant body, GameMaterialVariant fabric,
                                                                const FieldSign* sign, uint32_t shape_mask,
                                                                bool park_surfaces, bool greenhouse_grass, bool block_albedo) const {
    const ModelFile file(model_member(archive_->members));
    const auto record = file.model_record(model);
    const auto skeleton = file.skeleton(record, bones, false);
    if (!skeleton) return std::nullopt;
    if (const auto* water = museum_rooms::water(model)) {
        if (bones != 1 || sign || !body.archive.empty() || body.fingerprint || !fabric.archive.empty() || fabric.fingerprint)
            return {};
        DecodedGameModel result;
        for (uint32_t visible = shape_mask ? shape_mask & water->shape_mask : water->shape_mask;
             visible; visible &= visible - 1) {
            auto surface = file.museum_water(record, std::countr_zero(visible));
            if (!surface) return {};
            result.scene.meshes.push_back(std::move(*surface));
        }
        if (result.scene.meshes.empty()) return {};
        for (const auto normal : {"mWater_Nrm", "mWater_NrmOry"}) {
            const auto sidecar = archive_->name + "_Tex_" + normal;
            if (!std::filesystem::is_regular_file(archive_->romfs / "Model" / (sidecar + ".Nin_NX_NVN.zs"))) return {};
            const GameAssetArchive source(archive_->romfs, sidecar);
            const auto* original = source.archive_->texture(normal);
            if (!original) return {};
            auto pixels = decode_surface_normal(*original, true);
            if (!pixels) return {};
            result.scene.textures.push_back(std::move(*pixels));
        }
        return result;
    }
    if (swimming_fish_model(model)) {
        if (!body.archive.empty() || body.fingerprint || !fabric.archive.empty() || fabric.fingerprint || sign ||
            (shape_mask && shape_mask != 1)) return std::nullopt;
        return file.fish_water_mask(record, *skeleton);
    }
    const bool construction = construction_model(model);
    const bool use_material_wave_setting = construction || hall_decoration_assembly(model) || bulletin_bird_model(model) ||
                                           wild_insect_model(model) || seasonal_collectible_model(model) || snowball_field_model(model);
    const auto sections = file.field_sections(record, bones > 1, model.starts_with("Idr"),
        sign ? std::optional{sign->shape} : std::nullopt, sign ? sign->albedo : std::string_view{}, shape_mask,
        construction && shape_mask);
    const auto body_archive = select_variant(body, "ReBody", false);
    const auto fabric_archive = select_variant(fabric, "ReFabric", false);
    const bool indoor = archive_->name.starts_with("Idr");
    const bool museum_lobby = park_surfaces && !sign && !body_archive && !fabric_archive &&
        museum_rooms::archive(model) == archive_->name &&
        (archive_->name == "IdrMuseumEnt01" || archive_->name == "IdrMuseumEnt02" || archive_->name == "IdrMuseumEnt03");

    enum class FieldTexture { color, opacity, emission };
    const auto load = [](const GameAssetArchive& owner, std::string_view name, FieldTexture usage) {
        if (usage != FieldTexture::emission) return owner.texture(name, usage == FieldTexture::opacity);
        const auto* source = owner.archive_->texture(name);
        return source ? decode_surface_emission(*source) : std::nullopt;
    };
    std::map<std::string, std::optional<GameAssetArchive>> supplemental;
    const auto external_archive = [&](const std::string& name) -> const GameAssetArchive* {
        const auto [entry, inserted] = supplemental.try_emplace(name);
        if (inserted && std::filesystem::is_regular_file(archive_->romfs / "Model" / (name + ".Nin_NX_NVN.zs")))
            entry->second.emplace(archive_->romfs, name);
        return entry->second ? &*entry->second : nullptr;
    };
    const auto external = [&](const std::string& name, std::string_view texture, FieldTexture usage) {
        const auto* owner = external_archive(name);
        return owner ? load(*owner, texture, usage) : std::nullopt;
    };
    const auto resolve = [&](std::string_view name, FieldTexture usage) -> std::optional<Texture> {
        if (body_archive && name.starts_with("mReBody_")) return load(*body_archive, name, usage);
        if (fabric_archive && name.starts_with("mReFabric_")) return load(*fabric_archive, name, usage);
        if (sign && name == sign->albedo) return load(sign->resource, name, usage);
        if (auto found = load(*this, name, usage)) return found;
        if (auto found = external(archive_->name + "_Tex_" + std::string(name), name, usage)) return found;
        if (!archive_->name.starts_with("Strc") || !localized_albedo(name)) {
            if (auto found = external(archive_->name + "_USen", name, usage)) return found;
        }
        if (indoor) {
            if (auto found = external("IdrShareTexture", name, usage)) return found;
        } else {
            if (event_field_model(model))
                if (auto found = external("EvtobjShareTexture", name, usage)) return found;
            if (auto found = external("BridgeShareTexture", name, usage)) return found;
            if (auto found = external("StrcShareTexture", name, usage)) return found;
        }
        return sign ? external("RoomTexShareTexture", name, usage) : std::nullopt;
    };

    std::map<std::tuple<std::string_view, std::string_view, std::optional<std::array<float, 3>>, bool, bool>,
             uint32_t> materials;
    const auto block_color = [&](const ModelSection& section) -> const TextureRecord* {
        if (!block_albedo || sign || body_archive || fabric_archive || section.alpha_blend ||
            section.alpha_cutoff || !section.opacity.empty() || section.tint) return nullptr;
        return qualified_structure_albedo(archive_->name, model, file, record, section.shape,
                                          section.color, archive_->texture(section.color));
    };
    std::map<std::string_view, uint32_t> emission_textures;
    DecodedGameModel result{};
    std::map<std::string_view, ParkSurfaceMaterial> lobby_materials;
    std::array<std::optional<uint32_t>, 2> lobby_skylights;
    const auto attach_lobby_material = [&](Mesh& mesh, const ModelSection& section) {
        try {
            const auto park = file.park_room_surface(record, section, true);
            if (!park) return;
            auto colors = park->indoor_skylight ? file.unorm_vertex_colors(section.shape, mesh.positions.size()) :
                                                 std::vector<std::array<uint8_t, 4>>{};
            auto light_uv = park->indoor_light_mask ? file.lobby_light_mask_uv(section.shape, mesh.positions.size()) :
                                                    std::vector<std::array<uint16_t, 2>>{};
            if (const auto ready = lobby_materials.find(section.material); ready != lobby_materials.end()) {
                file.attach_surface_basis(mesh, section.shape, true);
                mesh.park_surface = ready->second;
                mesh.vertex_colors = std::move(colors);
                mesh.indoor_light_uv = std::move(light_uv);
                return;
            }
            const auto sidecar = [&](const std::string& name) -> const TextureRecord* {
                const auto* owner = external_archive(archive_->name + "_Tex_" + name);
                return owner ? owner->archive_->texture(name) : nullptr;
            };
            std::optional<Texture> skylight;
            const bool clamp_skylight = section.material != "mEntranceInteriorEnt3";
            auto& skylight_slot = lobby_skylights[clamp_skylight];
            if (park->indoor_skylight && !skylight_slot) {
                const auto* source = sidecar("mSkylight_Alb");
                if (!complete_park_room_texture(source, 0x1a06, 0x05040302) ||
                    source->file.u32(source->info + 0x24) != 1024 || source->file.u32(source->info + 0x28) != 1024)
                    return;
                skylight = decode_park_color_blocks(*source);
                if (!valid_texture_mips(*skylight)) return;
                skylight->clamp = clamp_skylight;
            }
            const std::string prefix(section.material);
            attach_park_room_maps(result.scene, mesh, file, section, *park, sidecar(prefix + "_Alb"),
                                  sidecar(prefix + "_Nrm"), sidecar(prefix + "_Mix"),
                                  section.material == "mWainscot" || park->indoor_light_mask);
            if (!mesh.park_surface) return;
            mesh.indoor_light_uv = std::move(light_uv);
            if (auto& projection = mesh.park_surface->indoor_skylight) {
                if (skylight) {
                    skylight_slot = static_cast<uint32_t>(result.scene.textures.size());
                    result.scene.textures.push_back(std::move(*skylight));
                }
                projection->texture = *skylight_slot;
                mesh.vertex_colors = std::move(colors);
            }
            lobby_materials.emplace(section.material, *mesh.park_surface);
        } catch (const std::invalid_argument&) {
            // Keep the lobby's albedo draw when a mapped input is unavailable.
        }
    };
    std::optional<uint32_t> grass_texture_base;
    const auto load_grass_textures = [&] {
        struct Source {
            std::string_view name;
            uint32_t format, swizzle, width, height, levels;
        };
        constexpr std::array sources{
            Source{"mGrass_Nrm", 0x1e02, 0x01000302, 256, 256, 9},
            Source{"mGrass_Mix", 0x2001, 0x05040302, 256, 256, 9},
            Source{"mGrass_Grd", 0x0b06, 0x05040302, 64, 48, 1},
            Source{"mGrass_GrdEdge", 0x0b06, 0x01040302, 32, 48, 1},
        };
        std::array<Texture, sources.size()> textures{};
        for (size_t i = 0; i < sources.size(); ++i) {
            const auto& spec = sources[i];
            const std::string sidecar = archive_->name + "_Tex_" + std::string(spec.name);
            if (!std::filesystem::is_regular_file(archive_->romfs / "Model" / (sidecar + ".Nin_NX_NVN.zs")))
                throw std::invalid_argument("missing indoor Park grass sidecar " + sidecar);
            const GameAssetArchive owner(archive_->romfs, sidecar);
            const auto* source = owner.archive_->texture(spec.name);
            if (!source || source->file.u32(source->info + 0x1c) != spec.format ||
                source->file.u32(source->info + 0x58) != spec.swizzle || source->file.u16(source->info + 0x18) != 1 ||
                source->file.u16(source->info + 0x16) != spec.levels ||
                source->file.u32(source->info + 0x24) != spec.width || source->file.u32(source->info + 0x28) != spec.height)
                throw std::invalid_argument("unexpected indoor Park grass texture layout " + std::string(spec.name));
            auto& texture = textures[i];
            if (spec.format == 0x1e02) {
                auto normal = decode_surface_normal(*source, true);
                if (!normal) throw std::invalid_argument("invalid indoor Park grass signed normal");
                texture = std::move(*normal);
            } else if (spec.format == 0x2001) {
                texture = decode_park_color_blocks(*source, true);
            } else {
                texture = decode_color(*source, false);
                if (!apply_park_texture_alpha(texture, spec.swizzle))
                    throw std::invalid_argument("invalid indoor Park grass gradation channels");
                texture.srgb = texture.clamp = true;
            }
            texture.anisotropic_4x = true;
            if (!valid_texture_mips(texture) || texture.lower_mips.size() + 1 != spec.levels)
                throw std::invalid_argument("incomplete indoor Park grass mip chain");
        }
        grass_texture_base = static_cast<uint32_t>(result.scene.textures.size());
        for (auto& texture : textures) result.scene.textures.push_back(std::move(texture));
    };
    const auto load_emission = [&](const ModelSection& section) -> std::optional<SurfaceEmission> {
        try {
            auto source = file.surface_emission(record, section);
            if (!source) return std::nullopt;
            auto cached = emission_textures.find(source->name);
            if (cached == emission_textures.end()) {
                auto pixels = resolve(source->name, FieldTexture::emission);
                if (!pixels) return std::nullopt;
                cached = emission_textures.emplace(source->name, static_cast<uint32_t>(result.scene.textures.size())).first;
                result.scene.textures.push_back(std::move(*pixels));
            }
            source->material.texture = cached->second;
            return source->material;
        } catch (const std::invalid_argument&) {
            // Keep the original opaque surface if its optional emission map is unavailable.
            return std::nullopt;
        }
    };
    size_t authored_bindings = 0;
    bool used_body = false, used_fabric = false;
    for (const auto& section : sections) {
        if (sign && section.color != sign->albedo) continue;
        if (section.alpha_blend && section.opacity.empty() && !sign) continue;
        try {
            if (section.park_grass) {
                if (!greenhouse_grass || archive_->name != "IdrMuseumInsect_0" || sign || bones != 1 ||
                    !body.archive.empty() || body.fingerprint || !fabric.archive.empty() || fabric.fingerprint) continue;
                auto mesh = file.park_grass(record, section.shape);
                if (!mesh) continue;
                if (!grass_texture_base) load_grass_textures();
                auto& grass = *mesh->park_grass;
                grass.normal += *grass_texture_base;
                grass.mix += *grass_texture_base;
                grass.gradation += *grass_texture_base;
                grass.edge_gradation += *grass_texture_base;
                result.scene.meshes.push_back(std::move(*mesh));
                continue;
            }
            const bool snow = section.material == "mWinterSnow";
            const bool excavated = !field_excavation::archive(model).empty();
            const auto* packed = snow || excavated ? nullptr : block_color(section);
            const auto key = std::tuple{snow ? section.material : section.color, section.opacity, section.tint,
                                        section.anisotropic_cutout, packed != nullptr};
            auto material = materials.find(key);
            std::optional<Texture> pixels;
            if (material == materials.end()) {
                pixels = decode_structure_albedo(packed);
                if (snow) pixels = file.construction_snow_color(record, section.shape);
                else if (!pixels && !section.color.empty()) pixels = resolve(section.color, FieldTexture::color);
                if (!pixels && !section.tint) continue;
                if (excavated && pixels) {
                    // Decode the authored albedo so its display texels can take the dig color.
                    // The grass attribute (0) is the lawn where the producer places holes.
                    const auto* source = archive_->texture(section.color);
                    if (!source) continue;
                    auto decoded = decode_color(*source, false);
                    decoded.srgb = pixels->srgb;
                    decoded.clamp = pixels->clamp;
                    decoded.repeat_v = pixels->repeat_v;
                    decoded.clamp_v = pixels->clamp_v;
                    const auto tint = ground_dig_color(archive_->romfs, 0);
                    tint_display_texels(decoded.rgba, tint);
                    const uint32_t levels = source->file.u16(source->info + 0x16);
                    for (uint32_t level = 1; level < levels; ++level) {
                        auto lower = decode_color(*source, false, level);
                        tint_display_texels(lower.rgba, tint);
                        decoded.lower_mips.push_back(std::move(lower.rgba));
                    }
                    pixels = std::move(decoded);
                }
                if (!section.opacity.empty()) {
                    const auto opacity = resolve(section.opacity, FieldTexture::opacity);
                    if (!opacity) continue;
                    pixels = section.tint ? tint_opacity(*opacity, *section.tint) : apply_opacity(std::move(*pixels), *opacity);
                    const bool masked_garland = (model == "EvtobjChristmasDecorations" || model == "EvtobjChristmasGarland") &&
                        section.alpha_cutoff && (section.material == "mLeaf" || section.material == "mEvtobjChristmasGarland");
                    if (masked_garland) {
                        if (const auto* source = archive_->texture(section.opacity))
                            attach_authored_mips(*pixels, archive_->texture(section.color), source);
                        pixels->anisotropic_4x = section.anisotropic_cutout && !pixels->lower_mips.empty();
                    }
                } else if (pixels && model == "EvtobjChristmasGarland" && section.material == "mEvtobjChristmasKazari") {
                    attach_authored_mips(*pixels, archive_->texture(section.color));
                }
            }
            auto mesh = file.geometry(record, section.shape, true);
            auto bindings = result.bindings;
            auto source_count = authored_bindings;
            file.attach_skin(mesh, section.shape, *skeleton, bindings, source_count);
            if (material == materials.end()) {
                material = materials.emplace(key, static_cast<uint32_t>(result.scene.textures.size())).first;
                result.scene.textures.push_back(std::move(*pixels));
            }
            mesh.texture = material->second;
            mesh.alpha_cutoff = section.alpha_cutoff;
            mesh.alpha_blend = section.alpha_blend;
            mesh.front_faces_only = section.front_faces_only;
            if (mesh.front_faces_only) mesh.vertex_coverage.assign(mesh.positions.size(), 1.0f);
            if (!sign) mesh.surface_emission = load_emission(section);
            // The countdown display and pinned notes sit close to their backing geometry.
            // Draw each assembly with the drum bend alone to preserve the intended depth ordering.
            mesh.rigid_wave = model == "EvtobjCountdownStall" || bulletin_board(model) ||
                (use_material_wave_setting && file.drum_without_wave(record, section.shape));
            if (museum_lobby) attach_lobby_material(mesh, section);
            else if (park_surfaces && !sign && !body_archive && !fabric_archive && !section.tint && section.opacity.empty())
                attach_park_surface(result.scene, mesh, model, section.name, section.color);
            result.scene.meshes.push_back(std::move(mesh));
            result.bindings = std::move(bindings);
            authored_bindings = source_count;
            used_body |= section.color.starts_with("mReBody_") || section.opacity.starts_with("mReBody_");
            used_fabric |= section.color.starts_with("mReFabric_") || section.opacity.starts_with("mReFabric_");
        } catch (const std::invalid_argument&) {
            // Skip unavailable sections without changing the other parts or their bindings.
        }
    }
    if (result.scene.meshes.empty() || (body_archive && !used_body) || (fabric_archive && !used_fabric))
        return std::nullopt;
    for (auto& mesh : result.scene.meshes)
        if (!mesh.skin.empty()) mesh.joint_count = static_cast<uint32_t>(result.bindings.size());
    if (!result.bindings.empty()) result.attachment = -1;
    if (body_archive) result.variants[0] = body_archive->archive_->name;
    if (fabric_archive) result.variants[1] = fabric_archive->archive_->name;
    return result;
}

std::optional<DecodedGameModel> GameAssetArchive::held_tool(std::string_view model, uint32_t bones,
                                                           uint16_t shape_mask, uint64_t body, uint64_t fabric,
                                                           bool park_surfaces, const ArchiveLookup& lookup) const {
    const bool umbrella = authored_umbrella(archive_->name) && model == archive_->name;
    if ((!archive_->name.starts_with("Tool") && !umbrella) || !bones || bones > 46 || (!shape_mask && (body || fabric)))
        return std::nullopt;
    return assemble_model(model, bones, {.use = ModelUse::tool, .mask = shape_mask, .body = {{}, body},
                                         .fabric = {{}, fabric}, .park_surfaces = park_surfaces}, lookup);
}

std::optional<DecodedGameModel> GameAssetArchive::wearable(std::string_view model, uint32_t bones,
                                                          std::string_view hair_color, bool park_surfaces) const {
    if (model != archive_->name || !bones || bones > 46 ||
        !(model.starts_with("Cap") || model.starts_with("Shoes") || model.starts_with("Bag") ||
          (model.starts_with("Accessory") && bones == 1))) return std::nullopt;
    return assemble_model(model, bones, {.use = ModelUse::wearable, .hair_color = hair_color, .park_surfaces = park_surfaces});
}

std::optional<DecodedGameModel> GameAssetArchive::garment(std::string_view model, uint32_t bones,
                                                         std::string_view material, std::string_view texture_archive,
                                                         std::span<const uint8_t> design, bool park_surfaces,
                                                         const ArchiveLookup& lookup) const {
    constexpr uint32_t design_side = 32;
    const bool custom = !design.empty();
    if (model != archive_->name || (material != "mTops" && material != "mBottoms") || !bones || bones > 46 ||
        (custom && (design.size() != design_side * design_side * 4 || material != "mTops" || bones != 18 ||
                    model != "PlayerTopsTopYshirtsmydesignN" || texture_archive != "TopsTexTopYshirtsmydesignNNormal")))
        return std::nullopt;
    const ModelFile file(model_member(archive_->members));
    const auto record = file.model_record(model);
    const auto skeleton = file.skeleton(record, bones, false);
    if (!skeleton) return std::nullopt;
    const auto section = file.garment_section(record, material, custom);
    if (!section) return std::nullopt;

    const auto maps = lookup ? lookup(texture_archive) : GameAssetArchive(archive_->romfs, texture_archive);
    const auto* mask = maps.archive_->texture(section->opacity);
    if (!mask || mask->file.u32(mask->info + 0x1c) != 0x1d01) return std::nullopt;
    auto color = custom ? std::optional{Texture{design_side, design_side, {design.begin(), design.end()}}}
                        : maps.texture(section->color);
    if (!color) return std::nullopt;

    DecodedGameModel result{};
    auto mesh = file.geometry(record, section->shape, true);
    size_t authored_bindings = 0;
    file.attach_skin(mesh, section->shape, *skeleton, result.bindings, authored_bindings);
    if (mesh.skin.empty() || result.bindings.size() > 30) return std::nullopt;
    mesh.joint_count = static_cast<uint32_t>(result.bindings.size());
    mesh.texture = 0;
    mesh.alpha_cutoff = section->alpha_cutoff;
    result.attachment = -1;
    result.scene.textures.push_back(pack_garment_opacity(std::move(*color), decode_color(*mask, true)));
    if (park_surfaces && !custom)
        attach_park_equipment_maps(result.scene, mesh, file, record, *section,
                                  [&](std::string_view name) { return maps.archive_->texture(name); });
    result.scene.meshes.push_back(std::move(mesh));
    return result;
}

std::optional<GameAssetArchive> GameAssetArchive::select_variant(GameMaterialVariant request, std::string_view tag,
                                                                bool first_match, const ArchiveLookup& lookup) const {
    const auto prefix = archive_->name + std::string(tag);
    const auto valid_variant = [&](std::string_view name) {
        if (!name.starts_with(prefix)) return false;
        name.remove_prefix(prefix.size());
        return !name.empty() && name.find_first_not_of("0123456789") == std::string_view::npos;
    };
    const auto open_variant = [&](std::string_view name) {
        return lookup ? lookup(name) : GameAssetArchive(archive_->romfs, name);
    };
    const auto albedo = "m" + std::string(tag) + "_Alb";
    if (!request.archive.empty()) {
        if (!valid_variant(request.archive)) throw std::invalid_argument("remake archive differs from the model");
        auto witnessed = open_variant(request.archive);
        if (!request.fingerprint || witnessed.matches_texture(albedo, request.fingerprint)) return witnessed;
    }
    if (!request.fingerprint || matches_texture(albedo, request.fingerprint)) return std::nullopt;
    constexpr std::string_view suffix = ".Nin_NX_NVN.zs";
    std::vector<std::string> variants;
    for (const auto& entry : std::filesystem::directory_iterator(archive_->romfs / "Model")) {
        const auto filename = entry.path().filename().string();
        if (!filename.ends_with(suffix)) continue;
        const auto name = std::string_view(filename).substr(0, filename.size() - suffix.size());
        if (valid_variant(name)) variants.emplace_back(name);
    }
    if (first_match) std::ranges::sort(variants);
    std::optional<GameAssetArchive> selected;
    for (const auto& name : variants) {
        auto candidate = open_variant(name);
        if (!candidate.matches_texture(albedo, request.fingerprint)) continue;
        if (first_match) return candidate;
        if (selected) throw std::invalid_argument("ambiguous remake fingerprint");
        selected = std::move(candidate);
    }
    if (!selected) throw std::invalid_argument("missing remake fingerprint");
    return selected;
}

std::optional<DecodedGameModel> GameAssetArchive::assemble_model(std::string_view model, uint32_t bones,
                                                                const Assembly& assembly, const ArchiveLookup& lookup) const {
    const auto mask = assembly.mask;
    const bool is_tool = assembly.use == ModelUse::tool, legacy_tool = is_tool && !mask;
    const bool umbrella = is_tool && authored_umbrella(archive_->name);
    const bool is_wearable = assembly.use == ModelUse::wearable;
    const bool headwear = is_wearable && model.starts_with("Cap");
    const bool door_ornament = assembly.use == ModelUse::furniture && model.starts_with("FtrDoorOrnament");
    const ModelFile file(model_member(archive_->members));
    if (is_tool && !file.tool_assembly(archive_->name, model, mask != 0)) return std::nullopt;
    const bool aquarium = assembly.use == ModelUse::furniture && model == archive_->name && model.starts_with("FtrFish");
    const bool insect_cage = assembly.use == ModelUse::furniture && model == archive_->name &&
                             model.starts_with("FtrInsect") && !model.ends_with("Toy") && !model.ends_with("Face");
    const auto record = file.model_record(model);
    const auto skeleton = file.skeleton(record, bones, !is_tool);
    if (!skeleton) return std::nullopt;
    const auto use = aquarium ? SectionUse::aquarium : insect_cage ? SectionUse::insect_cage :
        assembly.use == ModelUse::furniture ? SectionUse::furniture : SectionUse::standard;
    const auto sections = file.sections(record, is_tool || bones > 1, mask, {}, use);
    if (std::ranges::any_of(sections, [&](const auto& section) {
        return !section || ((is_tool || is_wearable) && section->name.empty()) ||
               (is_wearable && !file.single_mesh(*section)) ||
               (section->alpha_blend && section->opacity.empty());
    })) return std::nullopt;
    auto body = assembly.body;
    std::string legacy_variant;
    if (legacy_tool) {
        if (sections.size() != 1 || !file.legacy_tool_part(*sections.front())) return std::nullopt;
        if (sections.front()->material == "mReBody") {
            legacy_variant = archive_->name + "ReBody0";
            body.archive = legacy_variant;
        }
    }
    const auto body_archive = select_variant(body, "ReBody", is_tool, lookup);
    const auto fabric_archive = select_variant(assembly.fabric, "ReFabric", is_tool, lookup);
    bool used_body = false, used_fabric = false;
    const auto texture_owner = [&](std::string_view name) -> const GameAssetArchive& {
        if (body_archive && name.starts_with("mReBody_") && body_archive->archive_->texture(name)) return *body_archive;
        if (fabric_archive && name.starts_with("mReFabric_") && fabric_archive->archive_->texture(name)) return *fabric_archive;
        // Some remakes replace only the albedo. The opacity and other maps can stay in the model archive.
        return *this;
    };
    const auto texture_archive = [&](std::string_view name) -> const GameAssetArchive& {
        const auto& source = texture_owner(name);
        used_body |= body_archive && &source == &*body_archive;
        used_fabric |= fabric_archive && &source == &*fabric_archive;
        return source;
    };
    const auto resolve = [&](std::string_view name, bool mask) {
        return texture_archive(name).texture(name, mask);
    };
    std::map<std::tuple<std::string_view, std::string_view, std::optional<std::array<float, 3>>, bool, bool, bool>,
             uint32_t> materials;
    std::map<std::tuple<std::string_view, std::string_view, std::string_view, bool>,
             std::pair<uint32_t, uint32_t>> surface_maps;
    DecodedGameModel result{};
    const auto attach_emission = [&](Mesh& mesh, const ModelSection& section, bool animated) {
        if (section.alpha_cutoff) return;
        try {
            auto source = file.surface_emission(record, section, true);
            if (!source) return;
            const auto& resource = animated ? *this : texture_archive(section.color);
            const bool alpha_mask = source->material.alpha_mask_color.has_value();
            const auto key = std::tuple{std::string_view(resource.archive_->name), source->name, source->normal, alpha_mask};
            auto maps = surface_maps.find(key);
            if (maps == surface_maps.end()) {
                const auto* emission_source = resource.archive_->texture(source->name);
                if (!emission_source) return;
                std::optional<Texture> emission;
                if (alpha_mask) {
                    if (!complete_park_room_texture(emission_source, 0x2001, 0x05040302)) return;
                    emission = decode_park_color_blocks(*emission_source, true);
                } else {
                    emission = decode_surface_emission(*emission_source);
                }
                if (!emission) return;
                std::optional<Texture> normal;
                if (source->material.edge) {
                    const auto* normal_source = resource.archive_->texture(source->normal);
                    if (!normal_source || !(normal = decode_surface_normal(*normal_source))) return;
                    file.attach_surface_basis(mesh, section.shape);
                }
                const auto index = static_cast<uint32_t>(result.scene.textures.size());
                maps = surface_maps.emplace(key, std::pair{index, index + 1}).first;
                result.scene.textures.push_back(std::move(*emission));
                if (normal) result.scene.textures.push_back(std::move(*normal));
            } else if (source->material.edge) {
                file.attach_surface_basis(mesh, section.shape);
            }
            source->material.texture = maps->second.first;
            if (source->material.edge) source->material.edge->normal = maps->second.second;
            mesh.surface_emission = source->material;
        } catch (const std::invalid_argument&) {
            // A missing or unsupported emission input keeps the original base surface.
        }
    };
    size_t authored_bindings = 0;
    for (const auto& section : sections) {
        if (section->name.empty()) continue;
        const auto append_shape = [&](Mesh mesh) {
            if (assembly.use == ModelUse::furniture) mesh.furnishing_shape = section->ordinal;
            result.scene.meshes.push_back(std::move(mesh));
        };
        if (use == SectionUse::furniture && section->alpha_cutoff && !section->tint) {
            try {
                if (auto source = file.surface_emission(record, *section, true)) {
                    const auto* color = texture_archive(section->color).archive_->texture(section->color);
                    const auto* glow = texture_archive(source->name).archive_->texture(source->name);
                    const auto* opacity = texture_archive(section->opacity).archive_->texture(section->opacity);
                    if (complete_park_room_texture(color, 0x1a06, 0x05040302) &&
                        complete_park_room_texture(glow, 0x1a06, 0x01040302) &&
                        complete_park_room_texture(opacity, 0x1d01, 0x02020202)) {
                        auto albedo = decode_color(*color, false);
                        auto emission = decode_color(*glow, false);
                        auto mask = decode_color(*opacity, true);
                        albedo.srgb = emission.srgb = true;
                        albedo.anisotropic_4x = emission.anisotropic_4x = mask.anisotropic_4x = true;
                        attach_authored_mips(albedo, color);
                        attach_authored_mips(emission, glow);
                        const auto levels = opacity->file.u16(opacity->info + 0x16);
                        mask.lower_mips.reserve(levels - 1);
                        for (uint32_t level = 1; level < levels; ++level)
                            mask.lower_mips.push_back(decode_color(*opacity, true, level).rgba);
                        auto mesh = file.geometry(record, section->shape, true);
                        file.attach_skin(mesh, section->shape, *skeleton, result.bindings, authored_bindings);
                        mesh.alpha_cutoff = section->alpha_cutoff;
                        mesh.front_faces_only = true;
                        mesh.vertex_coverage.assign(mesh.positions.size(), 1.f);
                        const auto first = static_cast<uint32_t>(result.scene.textures.size());
                        mesh.texture = first;
                        source->material.texture = first + 1;
                        source->material.opacity = first + 2;
                        mesh.surface_emission = source->material;
                        result.scene.textures.push_back(std::move(albedo));
                        result.scene.textures.push_back(std::move(emission));
                        result.scene.textures.push_back(std::move(mask));
                        append_shape(std::move(mesh));
                        continue;
                    }
                }
            } catch (const std::invalid_argument&) {
                // Unsupported maps keep the existing masked furniture surface.
            }
        }
        if (use == SectionUse::furniture && section->material == "mWater" && section->color.empty()) {
            auto water = file.furnishing_water(record, section->shape);
            if (!water) return {};
            const auto* first_source = archive_->texture(water->normal);
            const auto* second_source = archive_->texture(water->second_normal);
            if (!first_source || !second_source) return {};
            auto first = decode_surface_normal(*first_source);
            auto second = decode_surface_normal(*second_source);
            if (!first || !second) return {};
            auto mesh = file.geometry(record, section->shape, true);
            file.attach_surface_basis(mesh, section->shape);
            file.attach_skin(mesh, section->shape, *skeleton, result.bindings, authored_bindings);
            mesh.texture = static_cast<uint32_t>(result.scene.textures.size());
            result.scene.textures.push_back(std::move(*first));
            water->material.second_normal = static_cast<uint32_t>(result.scene.textures.size());
            result.scene.textures.push_back(std::move(*second));
            if (!water->fog_ramp.empty()) {
                const auto* source = archive_->texture(water->fog_ramp);
                if (!source || source->file.u32(source->info + 0x1c) != 0x1a06 ||
                    source->file.u32(source->info + 0x58) != 0x05040302) return {};
                auto ramp = decode_color(*source, false);
                if (ramp.height != 1) return {};
                ramp.srgb = ramp.clamp = true;
                water->material.fog_ramp = static_cast<uint32_t>(result.scene.textures.size());
                result.scene.textures.push_back(std::move(ramp));
            }
            mesh.furnishing_water = water->material;
            append_shape(std::move(mesh));
            continue;
        }
        if (use == SectionUse::furniture && section->color.empty() && section->opacity.empty()) {
            auto gradient = file.furnishing_gradient(record, *section);
            if (!gradient) return {};
            const auto* grade_source = texture_archive(gradient->grade).archive_->texture(gradient->grade);
            const auto* normal_source = texture_archive(gradient->normal).archive_->texture(gradient->normal);
            const auto* mix_source = texture_archive(gradient->mix).archive_->texture(gradient->mix);
            if (!grade_source || !normal_source || !mix_source ||
                grade_source->file.u32(grade_source->info + 0x1c) != 0x0b06 ||
                grade_source->file.u32(grade_source->info + 0x58) != 0x01040302 ||
                grade_source->file.u16(grade_source->info + 0x16) != 1 ||
                grade_source->file.u16(grade_source->info + 0x18) != 1 ||
                mix_source->file.u32(mix_source->info + 0x1c) != 0x1a01 ||
                mix_source->file.u32(mix_source->info + 0x58) != 0x01040302 ||
                mix_source->file.u16(mix_source->info + 0x18) != 1)
                return {};
            auto grade = decode_color(*grade_source, false);
            auto normal = decode_surface_normal(*normal_source, true);
            if (!normal) return {};
            auto mix = decode_park_color_blocks(*mix_source);
            if (!valid_texture_mips(*normal) || !valid_texture_mips(mix)) return {};
            grade.srgb = grade.clamp = grade.anisotropic_4x = normal->anisotropic_4x = true;
            for (size_t i = 3; i < grade.rgba.size(); i += 4) grade.rgba[i] = 255;

            auto mesh = file.geometry(record, section->shape, true);
            file.attach_surface_basis(mesh, section->shape);
            file.attach_skin(mesh, section->shape, *skeleton, result.bindings, authored_bindings);
            const auto texture = static_cast<uint32_t>(result.scene.textures.size());
            mesh.texture = texture;
            gradient->material.normal = texture + 1;
            gradient->material.mix = texture + 2;
            mesh.furnishing_gradient = gradient->material;
            result.scene.textures.push_back(std::move(grade));
            result.scene.textures.push_back(std::move(*normal));
            result.scene.textures.push_back(std::move(mix));
            append_shape(std::move(mesh));
            continue;
        }
        if (aquarium && section->material == "mWater") {
            const auto water = file.aquarium_water(record, section->shape);
            if (!water) return {};
            auto mesh = file.geometry(record, section->shape, true);
            file.attach_skin(mesh, section->shape, *skeleton, result.bindings, authored_bindings);
            const auto byte = [](float value) { return static_cast<uint8_t>(std::lround(value * 255.f)); };
            mesh.alpha_blend = true;
            mesh.texture = static_cast<uint32_t>(result.scene.textures.size());
            mesh.soft_depth = SoftDepthMaterial{.fade_range = water->fog_end - water->fog_start,
                                                .alpha_reference = 0.f, .unlit_pigment = true,
                                                .fade_start = water->fog_start, .square_depth_fade = true};
            result.scene.textures.push_back({.width = 1, .height = 1,
                .rgba = {byte(water->fog_color[0]), byte(water->fog_color[1]), byte(water->fog_color[2]), byte(water->fog_alpha)}});
            append_shape(std::move(mesh));
            continue;
        }
        const auto glass = aquarium || insect_cage ?
            file.enclosure_glass(record, *section, aquarium ? "mGlass" : "mGlassOut") : std::nullopt;
        const auto tint = glass ? std::optional{glass->diffuse} : section->tint;
        const auto pigment = insect_cage ? file.insect_cage_pigment(record, *section) : std::nullopt;
        const auto* animated = animated_texture_profile(model);
        const bool animated_section = animated && model == archive_->name && section->ordinal == animated->shape &&
            section->name == animated->section && section->material == animated->material &&
            !section->alpha_blend && !section->alpha_cutoff && file.animated_texture_names(*animated).has_value();
        const bool animated_albedo = animated_section && !animated->emission();
        const bool animated_emission = animated_section && animated->emission();
        const auto* texture_motion = furnishing_texture_motion_profile(model);
        const bool animated_uv = use == SectionUse::furniture && texture_motion && model == archive_->name &&
            bones == texture_motion->bones && section->ordinal == texture_motion->shape &&
            section->name == texture_motion->section &&
            section->material == texture_motion->material && !section->alpha_blend && !section->color.empty() &&
            texture_motion->cutout == section->alpha_cutoff.has_value() &&
            texture_motion->cutout == !section->opacity.empty() && file.animated_furnishing_uv(record, *section);
        const bool animated_cutout = animated_uv && texture_motion->cutout;
        if (animated_albedo && !archive_->texture(section->color)) {
            // Retain the authored geometry and UVs even when the FMAT has no default image.
            auto mesh = file.geometry(record, section->shape, true);
            file.attach_skin(mesh, section->shape, *skeleton, result.bindings, authored_bindings);
            mesh.animated_texture_shape = animated->shape;
            mesh.animated_texture_unbound = true;
            append_shape(std::move(mesh));
            continue;
        }
        const auto [material, added] = materials.try_emplace(
            std::tuple{section->color, section->opacity, tint, section->anisotropic_cutout,
                       section->embedded_albedo_alpha, animated_cutout},
            static_cast<uint32_t>(result.scene.textures.size()));
        if (added) {
            auto color = section->color.empty() || glass ? std::nullopt : resolve(section->color, false);
            if ((animated_albedo || animated_uv) && color) {
                if (const auto* source = texture_owner(section->color).archive_->texture(section->color)) {
                    attach_authored_mips(*color, source);
                    color->clamp = animated_albedo;
                    color->anisotropic_4x = true;
                }
            }
            if (!color && !tint) return std::nullopt;
            if (section->embedded_albedo_alpha) {
                const auto* source = texture_archive(section->color).archive_->texture(section->color);
                if (!source || source->file.u32(source->info + 0x1c) != 0x1a06 ||
                    source->file.u32(source->info + 0x58) != 0x05040302 || source->file.u16(source->info + 0x18) != 1)
                    return std::nullopt;
                attach_authored_mips(*color, source);
                color->anisotropic_4x = true;
            }
            if (headwear && section->material == "mCapHairSkin") return std::nullopt;
            if (headwear && (section->material == "mCapHair" || section->material == "mCap1")) {
                const auto hair = packed_linear_rgb(assembly.hair_color);
                const auto* source = archive_->texture(section->color);
                if (!hair || !color || !source || source->file.u32(source->info + 0x1c) != 0x1d01 ||
                    !file.tinted_headwear(record, *section)) return std::nullopt;
                color = tint_hair_albedo(std::move(*color), *hair);
            }
            if (!section->opacity.empty() && !animated_cutout) {
                const auto opacity = resolve(section->opacity, true);
                if (!opacity) return std::nullopt;
                if (pigment)
                    color = tint_enclosure_albedo(std::move(*color), *opacity, *pigment);
                else
                    color = tint ? tint_opacity(*opacity, *tint) : apply_opacity(std::move(*color), *opacity);
                if ((door_ornament || umbrella) && section->alpha_cutoff && !section->alpha_blend && !tint) {
                    if (const auto* source = texture_archive(section->opacity).archive_->texture(section->opacity))
                        attach_authored_mips(*color, texture_archive(section->color).archive_->texture(section->color), source);
                    color->anisotropic_4x = section->anisotropic_cutout && !color->lower_mips.empty();
                }
            }
            result.scene.textures.push_back(std::move(*color));
        }
        const auto uv = assembly.use == ModelUse::furniture ? file.furniture_uv(record, *section) : "_u0";
        auto mesh = file.geometry(record, section->shape, true, uv);
        const auto rigid = legacy_tool ? file.rigid_attachment(section->shape) : std::nullopt;
        if (rigid) {
            if (*rigid >= bones) return std::nullopt;
            result.attachment = *rigid;
        } else {
            file.attach_skin(mesh, section->shape, *skeleton, result.bindings, authored_bindings);
        }
        mesh.texture = material->second;
        mesh.alpha_cutoff = pigment ? (section->front_faces_only ? std::optional{0.f} : std::nullopt) : section->alpha_cutoff;
        mesh.front_faces_only = section->front_faces_only;
        mesh.alpha_blend = section->alpha_blend;
        if (animated_uv) mesh.furnishing_uv = texture_motion->motion;
        if (animated_cutout) {
            const auto* source = texture_archive(section->opacity).archive_->texture(section->opacity);
            if (!complete_park_room_texture(source, 0x1d01, 0x02020202)) return {};
            auto opacity = decode_color(*source, true);
            for (uint32_t level = 1, levels = source->file.u16(source->info + 0x16); level < levels; ++level)
                opacity.lower_mips.push_back(decode_color(*source, true, level).rgba);
            opacity.anisotropic_4x = true;
            mesh.furnishing_opacity = static_cast<uint32_t>(result.scene.textures.size());
            result.scene.textures.push_back(std::move(opacity));
        }
        mesh.rigid_wave = door_ornament && file.drum_without_wave(record, section->shape);
        if (glass) mesh.soft_depth = SoftDepthMaterial{.fade_range = 0.f, .alpha_reference = 0.f,
                                                      .unlit_pigment = true, .fresnel_alpha_bias = glass->fresnel_alpha_bias};
        if (use == SectionUse::furniture && uv == "_u0" && section->alpha_blend) {
            try {
                if (auto view = file.view_glass(record, *section)) {
                    const auto* source = texture_archive(view->normal).archive_->texture(view->normal);
                    const auto* opacity = texture_archive(section->opacity).archive_->texture(section->opacity);
                    if (source && opacity && opacity->file.u32(opacity->info + 0x1c) == 0x1d01 &&
                        opacity->file.u32(opacity->info + 0x58) == 0x02020202) {
                        if (auto normal = decode_surface_normal(*source, true)) {
                            file.attach_surface_basis(mesh, section->shape);
                            normal->anisotropic_4x = true;
                            view->material.normal = static_cast<uint32_t>(result.scene.textures.size());
                            result.scene.textures.push_back(std::move(*normal));
                            mesh.soft_depth = SoftDepthMaterial{.view_glass = view->material};
                        }
                    }
                }
            } catch (const std::invalid_argument&) {
                // Unsupported material inputs keep the original straight-alpha surface.
            }
        }
        const auto back_mix = aquarium ? file.aquarium_back_mix(record, *section) : std::string_view{};
        if (!back_mix.empty()) {
            const auto mix = resolve(back_mix, false);
            if (!mix || mix->rgba.size() < 4 || mix->srgb) return {};
            const auto reflectance = mix->rgba[1];
            for (size_t i = 5; i < mix->rgba.size(); i += 4)
                if (mix->rgba[i] != reflectance) return {};
            mesh.aquarium_back_reflectance = reflectance / 255.f;
        }
        if (mesh.front_faces_only) mesh.vertex_coverage.assign(mesh.positions.size(), 1.0f);
        if (assembly.use == ModelUse::furniture) attach_emission(mesh, *section, animated_emission);
        if (animated_albedo || (animated_emission && mesh.surface_emission)) mesh.animated_texture_shape = animated->shape;
        if (assembly.park_surfaces && uv == "_u0" && !tint && section->opacity.empty()) {
            if (is_tool || is_wearable)
                attach_park_equipment_maps(result.scene, mesh, file, record, *section, [&](std::string_view name) {
                    return texture_owner(name).archive_->texture(name);
                });
            else
                attach_park_surface(result.scene, mesh, model, section->name, section->color,
                                    body_archive ? &*body_archive : nullptr, fabric_archive ? &*fabric_archive : nullptr);
        }
        append_shape(std::move(mesh));
    }
    if (result.scene.meshes.empty() || (!is_tool && ((body_archive && !used_body) || (fabric_archive && !used_fabric))) ||
        (legacy_tool && result.bindings.size() > 30))
        return std::nullopt;
    if ((is_tool || is_wearable) && !result.bindings.empty() &&
        std::ranges::any_of(result.scene.meshes, [](const auto& mesh) { return mesh.skin.empty(); })) {
        const auto root = std::ranges::find_if(result.bindings, [](const auto& bind) {
            return bind.bone == 0 && bind.inverse == identity_bind;
        });
        const auto slot = static_cast<size_t>(root - result.bindings.begin());
        if (root == result.bindings.end()) {
            if (result.bindings.size() >= 256) return std::nullopt;
            result.bindings.push_back({0, identity_bind});
        }
        const SkinInfluence rigid{{static_cast<uint8_t>(slot), 0, 0, 0}, {255, 0, 0, 0}};
        for (auto& mesh : result.scene.meshes)
            if (mesh.skin.empty()) mesh.skin.assign(mesh.positions.size(), rigid);
    }
    for (auto& mesh : result.scene.meshes)
        if (!mesh.skin.empty()) mesh.joint_count = static_cast<uint32_t>(result.bindings.size());
    if (!result.bindings.empty()) result.attachment = -1;
    if (is_tool && archive_->name.starts_with("ToolFishingrod")) {
        if (model == "Sub") result.fishing_float_bone = file.named_bone(*skeleton, "Root_Sub");
        else result.fishing_rod_tip = file.fishing_rod_tip(*skeleton, result);
    }
    if (body_archive) result.variants[0] = body_archive->archive_->name;
    if (fabric_archive) result.variants[1] = fabric_archive->archive_->name;
    return result;
}

}  // namespace native_scene
