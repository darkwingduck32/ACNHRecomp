#pragma once

#include "snapshot.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace native_scene {

struct TextureUploadRows {
    size_t source_offset, byte_count;
    uint32_t texel_y, texel_width, texel_height, next_row;
    bool mip_complete;
};

// The cursor counts compressed block rows or uncompressed texel rows. The
// offset is relative to the selected mip's payload, including for small mips.
inline std::optional<TextureUploadRows> plan_texture_upload_rows(
    const Texture& texture, uint32_t mip, uint32_t first_row, size_t byte_budget) {
    if (!texture.width || !texture.height || !valid_texture_encoding(texture) ||
        mip >= std::bit_width(std::max(texture.width, texture.height)) || mip > texture.lower_mips.size())
        return std::nullopt;

    const auto& payload = mip ? texture.lower_mips[mip - 1] : texture.rgba;
    const uint32_t width = std::max(1u, texture.width >> mip);
    const uint32_t height = std::max(1u, texture.height >> mip);
    const auto block_bytes = texture_block_bytes(texture);
    const uint32_t unit = block_bytes ? 4 : 1;
    const uint32_t columns = (width - 1) / unit + 1;
    const uint32_t rows = (height - 1) / unit + 1;
    const uint64_t row_bytes = uint64_t(columns) * (block_bytes ? block_bytes : 4);
    if (first_row >= rows || payload.size() / row_bytes != rows || payload.size() % row_bytes)
        return std::nullopt;

    const auto count = std::min<uint64_t>(rows - first_row, byte_budget / row_bytes);
    if (!count) return std::nullopt;

    const auto next_row = first_row + static_cast<uint32_t>(count);
    const uint32_t y = first_row * unit;
    const auto texel_height = std::min<uint64_t>(height - y, count * unit);
    return TextureUploadRows{
        .source_offset = static_cast<size_t>(first_row * row_bytes),
        .byte_count = static_cast<size_t>(count * row_bytes),
        .texel_y = y,
        .texel_width = width,
        .texel_height = static_cast<uint32_t>(texel_height),
        .next_row = next_row,
        .mip_complete = next_row == rows,
    };
}

struct TextureUploadMipRows {
    TextureUploadRows rows;
    uint32_t mip;
    size_t buffer_offset;
};

struct TextureUploadBatch {
    std::array<TextureUploadMipRows, 32> copies;
    uint32_t copy_count, next_mip, next_row;
    size_t byte_count;
    bool complete;
};

inline std::optional<TextureUploadBatch> plan_texture_upload_batch(
    const Texture& texture, uint32_t mip, uint32_t first_row, size_t byte_budget) {
    // Validate the entire chain before reporting any progress. The row planner
    // checks the base payload without multiplying its full image dimensions.
    if (!byte_budget || !plan_texture_upload_rows(texture, 0, 0, SIZE_MAX) || !valid_texture_mips(texture))
        return std::nullopt;

    const auto mip_count = 1u + static_cast<uint32_t>(texture.lower_mips.size());
    TextureUploadBatch batch{};
    batch.next_mip = mip;
    batch.next_row = first_row;
    while (batch.next_mip < mip_count && batch.byte_count < byte_budget) {
        const auto rows = plan_texture_upload_rows(texture, batch.next_mip, batch.next_row,
                                                   byte_budget - batch.byte_count);
        if (!rows) break;
        // Whole encoded rows in the same image preserve format block alignment.
        batch.copies[batch.copy_count++] = {*rows, batch.next_mip, batch.byte_count};
        batch.byte_count += rows->byte_count;
        if (!rows->mip_complete) {
            batch.next_row = rows->next_row;
            break;
        }
        ++batch.next_mip;
        batch.next_row = 0;
    }
    if (!batch.copy_count) return std::nullopt;
    batch.complete = batch.next_mip == mip_count;
    return batch;
}

}  // namespace native_scene
