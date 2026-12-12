#include "game_material.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace native_scene {
namespace {

using Pixel = std::array<uint8_t, 4>;
constexpr int coefficient_bits = 22;
constexpr int coefficient_scale = 1 << coefficient_bits;

struct Filter {
    uint32_t first;
    std::vector<int> coefficients;
};

std::vector<Filter> bilinear_filters(uint32_t input, uint32_t output) {
    const double scale = double(input) / output;
    const double support = std::max(1.0, scale);
    std::vector<Filter> filters;
    filters.reserve(output);
    for (uint32_t i = 0; i < output; ++i) {
        const double center = (i + 0.5) * scale;
        const int first = std::max(0, static_cast<int>(center - support + 0.5));
        const int end = std::min(static_cast<int>(input), static_cast<int>(center + support + 0.5));
        std::vector<double> weights;
        double total = 0;
        for (int sample = first; sample < end; ++sample) {
            const double weight = std::max(0.0, 1.0 - std::abs((sample - center + 0.5) / support));
            weights.push_back(weight);
            total += weight;
        }
        Filter filter{static_cast<uint32_t>(first), {}};
        for (const auto weight : weights)
            filter.coefficients.push_back(static_cast<int>(weight / total * coefficient_scale + 0.5));
        filters.push_back(std::move(filter));
    }
    return filters;
}

std::vector<Pixel> resample(std::span<const Pixel> input, uint32_t width, uint32_t height, uint32_t output_size,
                            bool horizontal) {
    const auto source_size = horizontal ? width : height;
    const auto filters = bilinear_filters(source_size, output_size);
    const auto output_width = horizontal ? output_size : width;
    const auto output_height = horizontal ? height : output_size;
    const auto stride = horizontal ? 1u : width;
    std::vector<Pixel> output(size_t{output_width} * output_height);
    for (uint32_t y = 0; y < output_height; ++y) {
        for (uint32_t x = 0; x < output_width; ++x) {
            const auto& filter = filters[horizontal ? x : y];
            const size_t start = horizontal ? size_t{y} * width + filter.first
                                            : size_t{filter.first} * width + x;
            std::array<int, 4> accumulators{};
            accumulators.fill(coefficient_scale / 2);
            for (size_t i = 0; i < filter.coefficients.size(); ++i) {
                for (size_t c = 0; c < 4; ++c)
                    accumulators[c] += input[start + i * stride][c] * filter.coefficients[i];
            }
            auto& pixel = output[size_t{y} * output_width + x];
            for (size_t c = 0; c < 4; ++c)
                pixel[c] = static_cast<uint8_t>(std::min(255, accumulators[c] >> coefficient_bits));
        }
    }
    return output;
}

void resize_albedo(Texture& color, uint32_t width, uint32_t height) {
    if (color.width == width && color.height == height) return;
    // Filter premultiplied color and alpha together before replacing alpha
    // with the authored mask. This keeps transparent texels at cutout edges
    // from contributing their RGB to the bilinear samples.
    std::vector<Pixel> source(size_t{color.width} * color.height);
    for (size_t i = 0; i < source.size(); ++i) {
        const auto* rgba = color.rgba.data() + i * 4;
        auto& pixel = source[i];
        pixel[3] = rgba[3];
        for (size_t channel = 0; channel < 3; ++channel) {
            const int product = rgba[channel] * pixel[3] + 128;
            pixel[channel] = static_cast<uint8_t>(((product >> 8) + product) >> 8);
        }
    }
    auto rows = color.width == width ? std::move(source) : resample(source, color.width, color.height, width, true);
    auto pixels = color.height == height ? std::move(rows) : resample(rows, width, color.height, height, false);
    color.width = width;
    color.height = height;
    color.rgba.resize(pixels.size() * 4);
    for (size_t i = 0; i < pixels.size(); ++i) {
        const auto& pixel = pixels[i];
        color.rgba[i * 4 + 3] = pixel[3];
        for (size_t channel = 0; channel < 3; ++channel) {
            const int value = pixel[3] ? std::min(255, 255 * pixel[channel] / pixel[3]) : pixel[channel];
            color.rgba[i * 4 + channel] = static_cast<uint8_t>(value);
        }
    }
}

const std::array<double, 256>& linear_channels() {
    static const auto channels = [] {
        std::array<double, 256> table{};
        for (size_t i = 0; i < table.size(); ++i) {
            const double value = double(i) / 255;
            table[i] = value <= 0.04045 ? value / 12.92 : std::pow((value + 0.055) / 1.055, 2.4);
        }
        return table;
    }();
    return channels;
}

uint8_t srgb_byte(double linear) {
    linear = std::clamp(linear, 0.0, 1.0);
    const double value = 255 * (linear <= 0.0031308 ? 12.92 * linear :
        1.055 * std::pow(linear, 1.0 / 2.4) - 0.055);
    const auto low = static_cast<unsigned>(value);
    const double fraction = value - low;
    return static_cast<uint8_t>(low + (fraction > 0.5 || (fraction == 0.5 && (low & 1))));
}

}  // namespace

Texture apply_opacity(Texture color, const Texture& opacity) {
    resize_albedo(color, opacity.width, opacity.height);
    for (size_t i = 0; i < opacity.rgba.size(); i += 4) {
        const auto* mask = opacity.rgba.data() + i;
        const int luminance = (mask[0] * 19595 + mask[1] * 38470 + mask[2] * 7471 + 32768) >> 16;
        color.rgba[i + 3] = static_cast<uint8_t>(luminance);
    }
    return color;
}

Texture tint_opacity(const Texture& opacity, const std::array<float, 3>& tint) {
    Texture color{opacity.width, opacity.height, std::vector<uint8_t>(opacity.rgba.size())};
    std::array<uint8_t, 3> rgb{};
    std::ranges::transform(tint, rgb.begin(), srgb_byte);
    for (size_t i = 0; i < color.rgba.size(); i += 4)
        std::ranges::copy(rgb, color.rgba.begin() + i);
    return apply_opacity(std::move(color), opacity);
}

Texture tint_enclosure_albedo(Texture albedo, const Texture& mask, const std::array<float, 4>& pigment) {
    auto result = apply_opacity(std::move(albedo), mask);
    const auto& linear = linear_channels();
    for (size_t i = 0; i < result.rgba.size(); i += 4) {
        // Park UBER uses this threshold to select the tinted plastic, not to cut away geometry.
        if (result.rgba[i + 3] / 255.f < pigment[3])
            for (size_t channel = 0; channel < 3; ++channel)
                result.rgba[i + channel] = srgb_byte(linear[result.rgba[i + channel]] * pigment[channel]);
        result.rgba[i + 3] = 255;
    }
    return result;
}

Texture pack_garment_opacity(Texture albedo, const Texture& opacity) {
    for (size_t i = 3; i < albedo.rgba.size(); i += 4) albedo.rgba[i] = 255;
    return apply_opacity(std::move(albedo), opacity);
}

Texture tint_hair_albedo(Texture gray, const std::array<float, 3>& tint) {
    std::array<std::array<uint8_t, 256>, 3> table{};
    for (size_t channel = 0; channel < tint.size(); ++channel)
        for (size_t value = 0; value < table[channel].size(); ++value)
            table[channel][value] = srgb_byte(double(value) * tint[channel] / 255);
    for (size_t i = 0; i < gray.rgba.size(); i += 4) {
        const auto intensity = gray.rgba[i];
        for (size_t channel = 0; channel < tint.size(); ++channel)
            gray.rgba[i + channel] = table[channel][intensity];
    }
    return gray;
}

Texture blend_scalp_albedo(Texture albedo, const std::array<float, 3>& primary,
                           const std::array<float, 3>& secondary) {
    const auto& linear = linear_channels();
    for (size_t i = 0; i < albedo.rgba.size(); i += 4) {
        const double ratio = double(albedo.rgba[i + 3]) / 255;
        for (size_t channel = 0; channel < primary.size(); ++channel) {
            const double tint = primary[channel] * (1 - ratio) + secondary[channel] * ratio;
            albedo.rgba[i + channel] = srgb_byte(linear[albedo.rgba[i + channel]] * tint);
        }
        // The texture alpha mixes dye colors. The vertex channels supply the cutout.
        albedo.rgba[i + 3] = 255;
    }
    return albedo;
}

Texture compose_shock_particle(Texture silhouette, Texture watercolor, Texture falloff,
                               const std::array<float, 3>& base, const std::array<float, 3>& highlight) {
    resize_albedo(watercolor, silhouette.width, silhouette.height);
    resize_albedo(falloff, silhouette.width, silhouette.height);
    std::array<int, 3> first{}, second{};
    for (size_t channel = 0; channel < first.size(); ++channel) {
        if (!(base[channel] >= 0 && base[channel] <= 1 && highlight[channel] >= 0 && highlight[channel] <= 1))
            throw std::invalid_argument("invalid shock particle palette");
        first[channel] = static_cast<int>(std::nearbyint(255.0 * base[channel]));
        second[channel] = static_cast<int>(std::nearbyint(255.0 * highlight[channel]));
    }
    for (size_t i = 0; i < silhouette.rgba.size(); i += 4) {
        const int mix = watercolor.rgba[i] * falloff.rgba[i] / 255;
        silhouette.rgba[i + 3] = silhouette.rgba[i];
        for (size_t channel = 0; channel < first.size(); ++channel)
            silhouette.rgba[i + channel] = static_cast<uint8_t>(((255 - mix) * first[channel] + mix * second[channel] + 127) / 255);
    }
    silhouette.clamp = true;
    return silhouette;
}

Texture bake_resident_expression(Texture albedo, const Texture& mix, const std::array<float, 3>& skin,
                                 const std::optional<std::array<float, 3>>& iris) {
    if (albedo.width != mix.width || albedo.height != mix.height ||
        albedo.rgba.size() != mix.rgba.size() || albedo.rgba.size() != texture_payload_bytes(albedo))
        throw std::invalid_argument("resident expression texture grids differ");
    const auto& linear = linear_channels();
    for (size_t i = 0; i < albedo.rgba.size(); i += 4) {
        const double factor = double(mix.rgba[i]) / 255;
        const double alpha = double(albedo.rgba[i + 3]) / 255;
        for (size_t channel = 0; channel < skin.size(); ++channel) {
            const double color = linear[albedo.rgba[i + channel]];
            const double base = iris ? std::clamp(color + alpha * (*iris)[channel], 0.0, 1.0)
                                     : color * (1 - factor);
            albedo.rgba[i + channel] = srgb_byte(base + factor * skin[channel]);
        }
        albedo.rgba[i + 3] = 255;
    }
    return albedo;
}

Texture tint_resident_skin(Texture albedo, const std::array<float, 3>& skin, const std::array<float, 3>& additive) {
    const auto& linear = linear_channels();
    std::array<std::array<uint8_t, 256>, 3> tinted{};
    for (size_t channel = 0; channel < skin.size(); ++channel) {
        if (!std::isfinite(skin[channel]) || skin[channel] < 0 ||
            !std::isfinite(additive[channel]) || additive[channel] < 0 || additive[channel] > 1)
            throw std::invalid_argument("invalid resident skin preset");
        for (size_t i = 0; i < linear.size(); ++i)
            tinted[channel][i] = srgb_byte((linear[i] + additive[channel]) * skin[channel]);
    }
    for (size_t i = 0; i < albedo.rgba.size(); i += 4)
        for (size_t channel = 0; channel < skin.size(); ++channel)
            albedo.rgba[i + channel] = tinted[channel][albedo.rgba[i + channel]];
    return albedo;
}

Texture compose_resident_socks(Texture bare, Texture garment) {
    resize_albedo(bare, garment.width, garment.height);
    const auto& linear = linear_channels();
    for (size_t i = 0; i < garment.rgba.size(); i += 4) {
        const double coverage = double(garment.rgba[i + 3]) / 255;
        for (size_t channel = 0; channel < 3; ++channel) {
            const auto at = i + channel;
            garment.rgba[at] = srgb_byte(linear[garment.rgba[at]] * coverage + linear[bare.rgba[at]] * (1 - coverage));
        }
        garment.rgba[i + 3] = 255;
    }
    return garment;
}

}  // namespace native_scene
