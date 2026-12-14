// Used by the original archive reader after BinaryView is defined.

constexpr uint32_t color_grade_key(std::string_view name) {
    uint32_t crc = 0xffffffffu;
    for (const unsigned char ch : name) {
        crc ^= ch;
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320u : 0u);
    }
    return ~crc;
}

class ColorGradeRecipe {
public:
    explicit ColorGradeRecipe(Bytes bytes) : file_(bytes) {
        if (!file_.is(0, "AAMP") || file_.u32(4) != 2 || file_.u32(8) != 3 ||
            file_.u32(12) != file_.size() || !file_.is(0x30, "aglccr"))
            throw std::invalid_argument("unsupported original color correction recipe");
        const auto root = 0x30ull + file_.u32(0x14);
        if (file_.u16(root + 6)) throw std::invalid_argument("nested original color correction recipe");
        first_ = root + 4ull * file_.u16(root + 8);
        end_ = first_ + 8ull * file_.u16(root + 10);
        file_.bytes(first_, end_ - first_);
    }

    uint64_t object(std::string_view name) const {
        const auto key = color_grade_key(name);
        for (auto row = first_; row < end_; row += 8) {
            if (file_.u32(row) == key) return row;
        }
        throw std::invalid_argument("missing original color correction object");
    }

    BinaryView parameter(uint64_t object, std::string_view name, uint8_t kind, uint64_t bytes) const {
        const auto key = color_grade_key(name);
        const auto start = object + 4ull * file_.u16(object + 4);
        const auto end = start + 8ull * file_.u16(object + 6);
        file_.bytes(start, end - start);
        for (auto row = start; row < end; row += 8) {
            const auto type = file_.u32(row + 4);
            if (file_.u32(row) == key && type >> 24 == kind)
                return BinaryView(file_.bytes(row + 4ull * (type & 0xffffff), bytes));
        }
        throw std::invalid_argument("missing original color correction parameter");
    }

    int32_t integer(uint64_t object, std::string_view name, uint8_t kind = 2) const {
        return std::bit_cast<int32_t>(parameter(object, name, kind, 4).u32(0));
    }

private:
    BinaryView file_;
    uint64_t first_{}, end_{};
};

using GradeColor = std::array<float, 3>;
using GradeVector = std::array<float, 4>;
enum class GradeKind { hsv, gamma, lift, saturation, contrast, gain, curves, luminance_bands, hue_bands };

struct GradeOperation {
    GradeKind kind;
    std::array<GradeVector, 12> rows{};
};

constexpr auto color_cube_extent = camera_filter_atlas::lut_extent;

void read_grade_curves(BinaryView group, GradeOperation& operation) {
    // A single AAMP Curve4 parameter stores four consecutive 128-byte curves.
    for (unsigned channel = 0; channel < 3; ++channel) {
        const BinaryView curve(group.bytes(channel * 128, 128));
        const auto used = curve.u32(0), mode = curve.u32(4);
        if ((mode != 7 && mode != 10) || used < 6 || used > 30 || used % 3)
            throw std::invalid_argument("unsupported original color correction curve");
        std::array<GradeColor, 10> knots{};
        const auto count = used / 3;
        for (unsigned i = 0; i < count; ++i) {
            const auto offset = 8 + i * 12;
            knots[i] = {curve.f32(offset), curve.f32(offset + 4), curve.f32(offset + 8)};
            if (!std::ranges::all_of(knots[i], [](float value) { return std::isfinite(value); }) ||
                (i && knots[i][0] <= knots[i - 1][0]))
                throw std::invalid_argument("invalid original color correction curve knots");
        }
        const auto evaluate = [&](float input) {
            if (input <= knots.front()[0]) return knots.front()[1];
            for (unsigned i = 1; i < count; ++i) {
                const auto [x0, y0, m0] = knots[i - 1];
                const auto [x1, y1, m1] = knots[i];
                if (input >= x1) continue;
                const float span = x1 - x0, t = (input - x0) / span;
                const float t2 = t * t, t3 = t2 * t;
                // In type 10 the tangents are slopes in input coordinates.
                const float scale = mode == 10 ? span : 1.f;
                return (2 * t3 - 3 * t2 + 1) * y0 + (-2 * t3 + 3 * t2) * y1 +
                       scale * ((t3 - 2 * t2 + t) * m0 + (t3 - t2) * m1);
            }
            return knots[count - 1][1];
        };
        for (unsigned sample = 0; sample < color_cube_extent; ++sample)
            operation.rows[sample][channel] = evaluate(float(sample) / (color_cube_extent - 1));
    }
}

std::vector<GradeOperation> read_grade_operations(Bytes source) {
    const ColorGradeRecipe recipe(source);
    const auto config = recipe.object("color_correction");
    if (recipe.integer(config, "enable", 0) != 1)
        throw std::invalid_argument("disabled original Camera grade");
    std::vector<GradeOperation> operations;
    for (unsigned slot = 0; slot < 12; ++slot) {
        const auto index = recipe.integer(config, "data_index" + std::to_string(slot));
        if (index == -1) continue;
        if (index < 0 || index >= 12) throw std::invalid_argument("invalid original color correction operation index");
        const auto object = recipe.object("data" + std::to_string(index));
        const auto type = recipe.integer(object, "type");
        const auto first = recipe.integer(object, "param_index");
        if (type < 0 || type > int(GradeKind::hue_bands) || first < 0)
            throw std::invalid_argument("unsupported original color correction operation");
        GradeOperation operation{GradeKind(type)};
        if (operation.kind == GradeKind::curves) {
            read_grade_curves(recipe.parameter(config, "curve" + std::to_string(first), 12, 512), operation);
        } else {
            const int count = operation.kind == GradeKind::luminance_bands ? 10 :
                              operation.kind == GradeKind::hue_bands ? 12 : 1;
            if (first > 40 - count) throw std::invalid_argument("invalid original color correction vector index");
            for (int i = 0; i < count; ++i) {
                const auto vector = recipe.parameter(config, "param" + std::to_string(first + i), 5, 16);
                auto& row = operation.rows[i];
                for (unsigned lane = 0; lane < row.size(); ++lane) row[lane] = vector.f32(lane * 4);
                if (!std::ranges::all_of(row, [](float value) { return std::isfinite(value); }))
                    throw std::invalid_argument("nonfinite original color correction vector");
            }
            if (operation.kind == GradeKind::luminance_bands && operation.rows[0][1] <= 0)
                throw std::invalid_argument("invalid original luminance band width");
        }
        operations.push_back(operation);
    }
    if (operations.empty()) throw std::invalid_argument("empty original Camera grade");
    return operations;
}

float grade_luminance(const GradeColor& color) {
    return std::fma(color[2], .1144f, std::fma(color[1], .5866f, color[0] * .2989f));
}

float wrap_grade_hue(float hue) { return hue - std::floor(hue); }

GradeColor grade_hsv(const GradeColor& rgb) {
    const auto [red, green, blue] = rgb;
    const float maximum = std::max({red, green, blue}), minimum = std::min({red, green, blue});
    const float delta = maximum - minimum;
    if (delta < 1.e-5f) return {0, 0, maximum};
    const float sector = blue == minimum ? 1 + (green - red) / delta :
                         red == minimum ? 3 + (blue - green) / delta : 5 + (red - blue) / delta;
    return {sector / 6, delta / maximum, maximum};
}

GradeColor grade_rgb(GradeColor hsv) {
    const auto [hue, saturation, value] = hsv;
    GradeColor rgb{};
    for (unsigned channel = 0; channel < rgb.size(); ++channel) {
        const float sector = 6 * wrap_grade_hue(hue + float(3 - channel) / 3);
        const float component = std::clamp(std::abs(sector - 3) - 1, 0.f, 1.f);
        rgb[channel] = value * (1 + saturation * (component - 1));
    }
    return rgb;
}

GradeColor apply_grade(const GradeOperation& operation, GradeColor color) {
    const auto& p = operation.rows;
    switch (operation.kind) {
    case GradeKind::hsv: {
        auto hsv = grade_hsv(color);
        hsv[0] += p[0][0] / 360;
        hsv[1] *= p[0][1];
        hsv[2] *= p[0][2];
        return grade_rgb(hsv);
    }
    case GradeKind::hue_bands: {
        auto hsv = grade_hsv(color);
        const float position = (hsv[0] - .08f) * 6;
        const auto index = static_cast<int>(std::floor(position));
        const unsigned left = (index + 6) % 6, right = (left + 1) % 6;
        const float begin = .08f + float(index) / 6, end = begin + 1.f / 6;
        const float blend = position - float(index);
        const auto& a = p[2 * left];
        const auto& b = p[2 * right];
        const auto& a_offset = p[2 * left + 1];
        const auto& b_offset = p[2 * right + 1];
        hsv[0] = std::lerp(begin + a[0] * (hsv[0] - begin) + a_offset[0] / 6,
                          end + b[0] * (hsv[0] - end) + b_offset[0] / 6, blend);
        for (unsigned lane = 1; lane < hsv.size(); ++lane)
            hsv[lane] = std::lerp(a[lane] * hsv[lane] + a_offset[lane] / 6,
                                  b[lane] * hsv[lane] + b_offset[lane] / 6, blend);
        return grade_rgb(hsv);
    }
    case GradeKind::luminance_bands: {
        const float width = p[0][1];
        const float position = std::clamp((grade_luminance(color) - (p[0][0] - width)) / width, 0.f, 2.f);
        const unsigned band = std::min(1u, static_cast<unsigned>(position));
        const auto response = [&](unsigned index, unsigned lane) {
            const auto& gain = p[1 + 3 * index];
            const auto& lift = p[2 + 3 * index];
            const auto& shape = p[3 + 3 * index];
            const auto curve = [&](float input) { return 1.f / (std::exp(shape[0] * (shape[1] - input)) + 1.f); };
            const float begin = curve(0.f), range = std::max(curve(1.f) - begin, 1.e-7f);
            return gain[lane] * gain[3] * (curve(color[lane]) - begin) / range + lift[lane] * lift[3];
        };
        return {std::lerp(response(band, 0), response(band + 1, 0), position - float(band)),
                std::lerp(response(band, 1), response(band + 1, 1), position - float(band)),
                std::lerp(response(band, 2), response(band + 1, 2), position - float(band))};
    }
    default: break;
    }
    const float luminance = grade_luminance(color);
    for (unsigned lane = 0; lane < color.size(); ++lane) {
        auto& value = color[lane];
        switch (operation.kind) {
        case GradeKind::gamma: value = std::pow(std::abs(value), 1.f / (p[0][lane] * p[0][3])); break;
        case GradeKind::lift: value += (1 - value) * p[0][lane]; break;
        case GradeKind::saturation: value = std::lerp(luminance, value, p[0][0]); break;
        case GradeKind::contrast: value = .5f * p[0][0] + (value - .5f) * p[0][1]; break;
        case GradeKind::gain: value *= p[0][lane] * p[0][3]; break;
        case GradeKind::curves: {
            const float sample = std::clamp(value, 0.f, 1.f) * (color_cube_extent - 1);
            const unsigned lower = static_cast<unsigned>(sample);
            value = std::lerp(p[lower][lane], p[std::min(lower + 1, color_cube_extent - 1)][lane], sample - float(lower));
            break;
        }
        default: break;
        }
    }
    return color;
}
