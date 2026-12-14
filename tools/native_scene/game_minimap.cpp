#include "game_minimap.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <ranges>
#include <stdexcept>

namespace native_scene {
namespace {

using Color = std::array<uint8_t, 4>;
using Point = std::array<double, 3>;
using Extent = std::array<int, 2>;
constexpr int tiles_wide = 112, tiles_high = 96, acre_tiles = 16, acre_width = 160, acres_wide = 9;
constexpr int tile_fields = 7;
constexpr Color water{137, 195, 174, 255};
constexpr Color grid_color{255, 255, 255, 54};

Texture image(int width, int height) {
    return {static_cast<uint32_t>(width), static_cast<uint32_t>(height),
            std::vector<uint8_t>(size_t(width) * height * 4)};
}

template <class Image>
auto pixel(Image& source, int x, int y) {
    return std::span(source.rgba).subspan((size_t(y) * source.width + x) * 4, 4);
}

void paint(Texture& dest, int x, int y, const Color& color) {
    std::ranges::copy(color, pixel(dest, x, y).begin());
}

constexpr uint32_t div255(uint32_t value) {
    return (value + (value >> 8)) >> 8;
}

void composite(std::span<uint8_t> dest, std::span<const uint8_t> source) {
    if (!source[3]) return;
    const uint32_t under = dest[3] * (255u - source[3]), alpha = source[3] * 255u + under;
    constexpr uint32_t precision = 128;
    const auto foreground = source[3] * (255u * 255u * precision) / alpha;
    const auto background = 255u * precision - foreground;
    for (size_t c = 0; c < 3; ++c)
        dest[c] = static_cast<uint8_t>(div255(source[c] * foreground + dest[c] * background + 128u * precision) / precision);
    dest[3] = static_cast<uint8_t>(div255(alpha + 128));
}

Texture premultiply(Texture source) {
    for (size_t i = 0; i < source.rgba.size(); i += 4)
        for (size_t c = 0; c < 3; ++c)
            source.rgba[i + c] = static_cast<uint8_t>(div255(source.rgba[i + c] * source.rgba[i + 3] + 128));
    return source;
}

Color straight(Color value) {
    if (value[3] && value[3] < 255)
        for (size_t c = 0; c < 3; ++c)
            value[c] = static_cast<uint8_t>(std::min(255u, value[c] * 255u / value[3]));
    return value;
}

// Bilinear resampling uses pixel centers and a wider footprint when reducing an image.
Texture resize(const Texture& source, int width, int height) {
    auto scale = [](const Texture& input, int width, int height, bool horizontal) {
        Texture output = image(width, height);
        const int input_count = horizontal ? input.width : input.height;
        const int output_count = horizontal ? width : height;
        if (input_count == output_count) return input;
        const double ratio = double(input_count) / output_count;
        const auto radius = std::max(ratio, 1.0);
        for (int i = 0; i < output_count; ++i) {
            const auto center = (i + 0.5) * ratio;
            const auto left = std::max(0, int(std::floor(center - radius + 0.5)));
            const auto right = std::min(input_count, int(std::floor(center + radius + 0.5)));
            constexpr int precision = 1 << 22;
            std::vector<double> weights;
            double total = 0;
            for (int j = left; j < right; ++j) {
                weights.push_back(std::max(0.0, 1 - std::abs((j + 0.5 - center) / radius)));
                total += weights.back();
            }
            std::vector<int> taps;
            for (const auto weight : weights) taps.push_back(static_cast<int>(std::lround(weight * precision / total)));
            for (int k = 0; k < (horizontal ? height : width); ++k) {
                const auto out = pixel(output, horizontal ? i : k, horizontal ? k : i);
                std::array<int, 4> sum{precision / 2, precision / 2, precision / 2, precision / 2};
                for (int j = left; j < right; ++j) {
                    const auto in = pixel(input, horizontal ? j : k, horizontal ? k : j);
                    for (size_t c = 0; c < 4; ++c) sum[c] += in[c] * taps[j - left];
                }
                for (size_t c = 0; c < 4; ++c) out[c] = static_cast<uint8_t>(std::clamp(sum[c] / precision, 0, 255));
            }
        }
        return output;
    };
    if (source.width == width && source.height == height) return source;
    auto result = scale(scale(premultiply(source), width, source.height, true), width, height, false);
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x) {
            Color value;
            std::ranges::copy(pixel(result, x, y), value.begin());
            paint(result, x, y, straight(value));
        }
    return result;
}

Texture bridge_span(const Texture& cap, const std::array<float, 2>& size) {
    constexpr int scale = 4;
    const auto width = static_cast<int>(std::nearbyint(size[0] * scale));
    const auto height = static_cast<int>(std::nearbyint(size[1] * scale));
    const auto edge = std::min(int(cap.width) * scale, width / 2);
    const auto end = resize(cap, edge, height);
    auto result = image(width, height);
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x)
            std::ranges::copy(pixel(end, std::min({x, width - 1 - x, edge - 1}), y), pixel(result, x, y).begin());
    return result;
}

void draw_decoration(Texture& layer, const Texture& source, const minimap::Decoration& item) {
    const auto [width, height] = item.size;
    const auto [a, b, c, d] = item.transform;
    const auto determinant = double(a) * d - double(b) * c;
    const auto center_x = layer.width / 2.0 + item.center[0];
    const auto center_y = layer.height / 2.0 - item.center[1];
    const auto radius_x = (std::abs(a) * width + std::abs(b) * height) / 2;
    const auto radius_y = (std::abs(c) * width + std::abs(d) * height) / 2;
    const auto sx = source.width / double(width) / determinant, sy = source.height / double(height) / determinant;
    const auto ax = sx * d, bx = sx * b, ay = sy * c, by = sy * a;
    const auto tx = source.width / 2.0 - ax * center_x - bx * center_y;
    const auto ty = source.height / 2.0 - ay * center_x - by * center_y;
    const auto ready = premultiply(source);
    for (int y = std::max(0, int(std::floor(center_y - radius_y))); y < std::min(int(layer.height), int(std::ceil(center_y + radius_y))); ++y)
        for (int x = std::max(0, int(std::floor(center_x - radius_x))); x < std::min(int(layer.width), int(std::ceil(center_x + radius_x))); ++x) {
            const auto u = ax * (x + .5) + bx * (y + .5) + tx;
            const auto v = ay * (x + .5) + by * (y + .5) + ty;
            if (u < 0 || v < 0 || u >= source.width || v >= source.height) continue;
            const auto i = static_cast<int>(std::floor(u - .5)), j = static_cast<int>(std::floor(v - .5));
            const auto left = std::clamp(i, 0, int(source.width) - 1), right = std::clamp(i + 1, 0, int(source.width) - 1);
            const auto top = std::clamp(j, 0, int(source.height) - 1), bottom = std::clamp(j + 1, 0, int(source.height) - 1);
            const auto fx = u - .5 - i, fy = v - .5 - j;
            Color value{};
            for (size_t channel = 0; channel < value.size(); ++channel) {
                const auto above = std::lerp(double(pixel(ready, left, top)[channel]), double(pixel(ready, right, top)[channel]), fx);
                const auto below = std::lerp(double(pixel(ready, left, bottom)[channel]), double(pixel(ready, right, bottom)[channel]), fx);
                value[channel] = static_cast<uint8_t>(std::lerp(above, below, fy));
            }
            value = straight(value);
            value[3] = static_cast<uint8_t>(std::nearbyint(double(value[3]) * item.opacity));
            composite(pixel(layer, x, y), value);
        }
}

struct MapLayout {
    Extent size, clip_size, clip_origin, field;
    std::array<int, 6> columns;
    std::array<int, 5> rows;
    int pixels_per_tile;
};

MapLayout map_layout(const GameLayout& map, const GameLayout& terrain, const Texture& frame) {
    const auto window = map.pane("W_Base_00");
    const auto capture = terrain.pane("N_Capture_00");
    const auto grid_y = terrain.pane("N_Line_00").position[1];
    if (window.origin != 2 || window.extent[0] != minimap::window_profiles.front().width ||
        window.extent[1] != minimap::window_height ||
        window.extent[0] != 2 * frame.width || window.extent[1] != 2 * frame.height ||
        capture.extent[0] <= 0 || capture.extent[1] <= 0 || capture.extent[0] > window.extent[0] ||
        capture.extent[1] > window.extent[1])
        throw std::invalid_argument("unsupported minimap layout extent");
    std::array<float, 6> columns;
    std::array<float, 5> rows;
    for (size_t i = 0; i < columns.size(); ++i)
        columns[i] = terrain.pane("P_LineLength_0" + std::to_string(i)).position[0];
    for (size_t i = 0; i < rows.size(); ++i)
        rows[i] = terrain.pane("P_LineSide_0" + std::to_string(i)).position[1];
    const auto pitch = columns[1] - columns[0];
    if (pitch <= 0 || pitch > 16 * acre_tiles || std::fmod(pitch, acre_tiles) != 0)
        throw std::invalid_argument("invalid minimap acre pitch");
    for (size_t i = 1; i < columns.size(); ++i)
        if (columns[i] - columns[i - 1] != pitch) throw std::invalid_argument("uneven minimap column spacing");
    for (size_t i = 1; i < rows.size(); ++i)
        if (rows[i - 1] - rows[i] != pitch) throw std::invalid_argument("uneven minimap row spacing");
    const auto left = window.position[0] - window.extent[0], top = window.position[1] + window.extent[1] / 2;
    const auto clip_left = -capture.extent[0] / 2, clip_top = capture.extent[1] / 2;
    MapLayout result{{int(window.extent[0]), int(window.extent[1])}, {int(capture.extent[0]), int(capture.extent[1])},
                     {int(clip_left - left), int(top - clip_top)},
                     {int(columns[0] - pitch - clip_left), int(clip_top - (rows[0] + pitch + grid_y))},
                     {}, {}, int(pitch / acre_tiles)};
    for (size_t i = 0; i < columns.size(); ++i) result.columns[i] = int(columns[i] - left);
    for (size_t i = 0; i < rows.size(); ++i) result.rows[i] = int(top - rows[i] - grid_y);
    for (size_t axis = 0; axis < 2; ++axis) {
        const auto field = (axis ? tiles_high : tiles_wide) * result.pixels_per_tile;
        if (result.field[axis] < 0 || result.field[axis] + field > result.clip_size[axis] ||
            result.clip_origin[axis] < 0 || result.clip_origin[axis] + result.clip_size[axis] > result.size[axis])
            throw std::invalid_argument("minimap capture falls outside its frame");
    }
    return result;
}

MapLayout full_map_layout(const GameLayout& terrain) {
    constexpr int size = minimap::full_map_extent;
    const auto capture = terrain.pane("P_Capture_00");
    if (capture.extent != std::array{1024.f, 1024.f})
        throw std::invalid_argument("unsupported full island map canvas");
    const auto center = capture.extent[0] / 2;
    const auto raster = float(size) / capture.extent[0];
    const auto grid_y = terrain.pane("N_Line_00").position[1];
    std::array<float, 6> columns;
    std::array<float, 5> rows;
    for (size_t i = 0; i < columns.size(); ++i)
        columns[i] = terrain.pane("P_LineLength_0" + std::to_string(i)).position[0];
    for (size_t i = 0; i < rows.size(); ++i)
        rows[i] = terrain.pane("P_LineSide_0" + std::to_string(i)).position[1] + grid_y;
    const auto pitch = columns[1] - columns[0];
    if (pitch != 128 || rows[0] - rows[1] != pitch)
        throw std::invalid_argument("unsupported full island map acre spacing");
    MapLayout result{{size, size}, {size, size}, {},
                     {int((center + columns[0] - pitch) * raster), int((center - rows[0] - pitch) * raster)},
                     {}, {}, int(pitch * raster / acre_tiles)};
    for (size_t i = 0; i < columns.size(); ++i)
        result.columns[i] = int((center + columns[i]) * raster);
    for (size_t i = 0; i < rows.size(); ++i)
        result.rows[i] = int((center - rows[i]) * raster);
    if (result.field[0] < 0 || result.field[1] < 0 || result.field[0] + tiles_wide * result.pixels_per_tile > size ||
        result.field[1] + tiles_high * result.pixels_per_tile > size)
        throw std::invalid_argument("full island map grid exceeds the canvas");
    return result;
}

class Geography {
public:
    explicit Geography(Extent extent, Color background)
        : surface(image(extent[0], extent[1])), depth(size_t(extent[0]) * extent[1]), priority(depth.size()) {
        for (size_t i = 0; i < surface.rgba.size(); i += 4)
            std::ranges::copy(background, surface.rgba.begin() + i);
        reset_depth();
    }

    void reset_depth() {
        std::ranges::fill(depth, -std::numeric_limits<float>::infinity());
        std::ranges::fill(priority, uint8_t{});
    }

    void triangles(const Mesh& mesh, std::span<const Point> vertices, const Color& color, uint8_t order) {
        for (size_t i = 0; i < mesh.indices.size(); i += 3)
            triangle(vertices[mesh.indices[i]], vertices[mesh.indices[i + 1]], vertices[mesh.indices[i + 2]], color, order);
    }

    Texture surface;

private:
    void triangle(const Point& p, const Point& q, const Point& r, const Color& color, uint8_t order) {
        const auto [x0, y0, z0] = p;
        const auto [x1, y1, z1] = q;
        const auto [x2, y2, z2] = r;
        const auto determinant = (x1 - x0) * (y2 - y0) - (x2 - x0) * (y1 - y0);
        if (std::abs(determinant) < 1e-8) return;
        const auto left = int(std::clamp(std::floor(std::min({x0, x1, x2})), 0.0, double(surface.width)));
        const auto right = int(std::clamp(std::ceil(std::max({x0, x1, x2})), 0.0, double(surface.width)));
        const auto top = int(std::clamp(std::floor(std::min({y0, y1, y2})), 0.0, double(surface.height)));
        const auto bottom = int(std::clamp(std::ceil(std::max({y0, y1, y2})), 0.0, double(surface.height)));
        for (int y = top; y < bottom; ++y) {
            const auto dy = y + .5 - y0;
            for (int x = left; x < right; ++x) {
                const auto dx = x + .5 - x0;
                const auto a = (dx * (y2 - y0) - dy * (x2 - x0)) / determinant;
                const auto b = (dy * (x1 - x0) - dx * (y1 - y0)) / determinant;
                if (a < -1e-7 || b < -1e-7 || a + b > 1.0000001) continue;
                const auto z = z0 + a * (z1 - z0) + b * (z2 - z0);
                const auto i = size_t(y) * surface.width + x;
                if (z < depth[i] - 1e-4 || (std::abs(z - depth[i]) <= 1e-4 && order <= priority[i])) continue;
                depth[i] = static_cast<float>(z);
                priority[i] = order;
                paint(surface, x, y, color);
            }
        }
    }

    std::vector<float> depth;
    std::vector<uint8_t> priority;
};

Color terrain_color(std::string_view name, uint16_t elevation) {
    constexpr Color levels[]{{68, 116, 78, 255}, {100, 150, 89, 255}, {146, 180, 108, 255}};
    if (name == "Base" && elevation < std::size(levels)) return levels[elevation];
    if (name.starts_with("River")) return {50, 130, 178, 255};
    if (name.starts_with("Cliff")) return {123, 87, 63, 255};
    if (name.starts_with("Fall")) return {124, 206, 238, 255};
    return {209, 117, 178, 255};
}

bool land_cell(int x, int z, const ShorelineAcres& acres, const MinimapCoast& coast) {
    const auto acre = (z / acre_tiles + 1) * acres_wide + x / acre_tiles + 1;
    if (!acres[acre]) return true;
    constexpr int join = 3;
    return !coast.sea[acre] &&
        x >= acre_tiles - join && z >= acre_tiles - join &&
        x < tiles_wide - acre_tiles + join && z < tiles_high - acre_tiles + join;
}

Color mean_rgb(const Texture& texture) {
    std::array<uint64_t, 3> sums{};
    for (size_t i = 0; i < texture.rgba.size(); i += 4)
        for (size_t channel = 0; channel < sums.size(); ++channel) sums[channel] += texture.rgba[i + channel];
    Color color{0, 0, 0, 255};
    for (size_t c = 0; c < sums.size(); ++c)
        color[c] = static_cast<uint8_t>(std::nearbyint(double(sums[c]) / (texture.width * texture.height)));
    return color;
}

Texture frame_geography(Texture frame, const Texture& geography, const MapLayout& layout, int offset_x) {
    const auto [clip_x, clip_y] = layout.clip_origin;
    for (int y = 0; y < layout.clip_size[1]; ++y)
        for (int x = 0; x < layout.clip_size[0]; ++x)
            std::ranges::copy(pixel(geography, x, y), pixel(frame, x + clip_x + offset_x, y + clip_y).begin());
    const auto [px, py] = layout.field;
    const int left = clip_x + px, top = clip_y + py;
    for (int y = top; y < top + tiles_high * layout.pixels_per_tile; ++y)
        for (int x = left; x < left + tiles_wide * layout.pixels_per_tile; ++x)
            if (std::ranges::find(layout.columns, x) != layout.columns.end() ||
                std::ranges::find(layout.rows, y) != layout.rows.end())
                composite(pixel(frame, x + offset_x, y), grid_color);
    frame.clamp = true;
    return frame;
}

}  // namespace

struct GameMinimap::Resources {
    explicit Resources(const std::filesystem::path& root)
        : romfs(root), models(romfs), shore(romfs) {
        const GameLayout page(romfs, "MapMini");
        const auto artwork = page.art("W_Base_00", GameLayoutArt::frame);
        layout = map_layout(page, GameLayout(romfs, "LMapMini"), artwork);
        full_layout = full_map_layout(GameLayout(romfs, "LMap"));
        frame = resize(artwork, layout.size[0], layout.size[1]);
        hotel_frame = resize(artwork, minimap::window_profiles[1].width, layout.size[1]);
    }

    struct Road { Mesh mesh; Color color; };

    const Road* road(uint32_t key) {
        if (const auto found = roads.find(key); found != roads.end())
            return found->second ? &*found->second : nullptr;
        const auto model = models.find_model(key);
        // The stock surface table uses variant zero for all eight path families.
        if (!model || (key & 0xffff)) {
            roads.emplace(key, std::nullopt);
            return nullptr;
        }
        if (!field) field.emplace(romfs, "FldUnit");
        const auto archive = "FldUnitRoad" + std::string(model->family);
        auto scene = road_archives.try_emplace(archive, romfs, archive).first->second.road_surface(*model, *field);
        auto entry = roads.emplace(key, Road{std::move(scene.meshes.front()), mean_rgb(scene.textures.front())}).first;
        return &*entry->second;
    }

    const Texture& decoration(size_t id) {
        constexpr std::pair<std::string_view, std::string_view> artwork[]{
            {"LMapIconOpenSpaceS", "P_pict_00"}, {"LMapIconSlopeS", "P_Icon_00"},
            {"LMapIconSlopeS", "P_IconFrame_00"}, {"LMapIconBridgeS", "P_Icon_00"},
            {"LMapIconBridgeS", "P_IconFrame_00"},
        };
        auto& result = decorations[id - 1];
        if (!result) {
            const auto [part, pane] = artwork[id - 1];
            result = GameLayout(romfs, part).art(pane, id >= 4 ? GameLayoutArt::bridge_cap : GameLayoutArt::picture);
        }
        return *result;
    }

    std::filesystem::path romfs;
    GameRoadResources models;
    GameShoreline shore;
    Texture render_geography(const MinimapTiles& tiles, const ShorelineAcres& acres,
                             const minimap::Infrastructure& structures, const MapLayout& projection,
                             bool full, std::stop_token stop);

    MapLayout layout{}, full_layout{};
    Texture frame, hotel_frame;
    std::optional<ShorelineAcres> coast_acres;
    MinimapCoast coast;
    std::optional<GameAssetArchive> field;
    std::map<std::string, GameAssetArchive> road_archives;
    std::unordered_map<uint32_t, std::optional<Road>> roads;
    std::array<std::optional<Texture>, 5> decorations;
    std::optional<MinimapMarkers> marker_atlas;
};

GameMinimap::GameMinimap(const std::filesystem::path& romfs) : resources_(std::make_unique<Resources>(romfs)) {}
GameMinimap::~GameMinimap() = default;

Texture GameMinimap::compose(const MinimapTiles& tiles, const ShorelineAcres& acres,
                             const minimap::Infrastructure& structures, std::stop_token stop) {
    return compose(tiles, acres, structures, false, stop);
}

Texture GameMinimap::compose_atlas(const MinimapTiles& tiles, const ShorelineAcres& acres,
                                   const minimap::Infrastructure& structures, std::stop_token stop) {
    return compose(tiles, acres, structures, true, stop);
}

Texture GameMinimap::compose(const MinimapTiles& tiles, const ShorelineAcres& acres,
                             const minimap::Infrastructure& structures, bool atlas, std::stop_token stop) {
    auto& state = *resources_;
    if (state.coast_acres != acres) {
        auto coast = state.shore.minimap(acres, stop);
        if (stop.stop_requested()) return {};
        state.coast = std::move(coast);
        state.coast_acres = acres;
    }
    const auto& layout = state.layout;
    auto geography = state.render_geography(tiles, acres, structures, layout, false, stop);
    if (stop.stop_requested()) return {};
    if (!atlas) return frame_geography(state.frame, geography, layout, 0);

    auto result = image(minimap::island_atlas_width, minimap::island_atlas_height);
    const auto copy_cell = [&](const Texture& cell, int atlas_y) {
        const int width = cell.width, height = cell.height;
        // Duplicate edges to keep linear filtering inside the selected cell.
        for (int y = -1; y <= height; ++y)
            for (int x = -1; x <= width; ++x)
                std::ranges::copy(pixel(cell, std::clamp(x, 0, width - 1), std::clamp(y, 0, height - 1)),
                                  pixel(result, x + 1, atlas_y + y + 1).begin());
    };
    for (size_t i = 0; i < minimap::window_profiles.size(); ++i) {
        const auto [width, capture_x] = minimap::window_profiles[i];
        // The window anchors at its right edge. The capture keeps its own origin.
        const auto offset = width - layout.size[0] + capture_x;
        if (layout.clip_origin[0] + offset < 0 || layout.clip_origin[0] + offset + layout.clip_size[0] > width)
            throw std::invalid_argument("minimap profile capture falls outside its frame");
        copy_cell(frame_geography(i ? state.hotel_frame : state.frame, geography, layout, offset),
                  int(i) * minimap::atlas_stride);
    }
    auto full = state.render_geography(tiles, acres, structures, state.full_layout, true, stop);
    if (stop.stop_requested()) return {};
    copy_cell(frame_geography(image(minimap::full_map_extent, minimap::full_map_extent), full, state.full_layout, 0),
              minimap::atlas_height);
    result.clamp = true;
    return result;
}

Texture GameMinimap::Resources::render_geography(const MinimapTiles& tiles, const ShorelineAcres& acres,
                                                const minimap::Infrastructure& structures, const MapLayout& projection,
                                                bool full, std::stop_token stop) {
    const auto [px, py] = projection.field;
    const auto tile_size = projection.pixels_per_tile;
    const double scale = double(tile_size) / (acre_width / acre_tiles);
    Geography geography(projection.clip_size, full ? Color{} : water);
    for (size_t i = 0; i < tiles.size(); i += tile_fields) {
        const auto x = int(i / tile_fields / tiles_high), z = int(i / tile_fields % tiles_high);
        const auto name = models.name(tiles[i]);
        if (name.empty() || tiles[i + 2] > 3 || tiles[i + 5] > 3)
            throw std::invalid_argument("invalid live minimap terrain selector or rotation");
        if (!land_cell(x, z, acres, coast)) continue;
        const auto color = terrain_color(name, tiles[i + 6]);
        const auto start_x = px + x * tile_size, start_y = py + z * tile_size;
        for (int y = start_y; y < start_y + tile_size; ++y)
            for (int x = start_x; x < start_x + tile_size; ++x) paint(geography.surface, x, y, color);
    }
    std::vector<Point> points;
    for (size_t i = 0; i < tiles.size() && !stop.stop_requested(); i += tile_fields) {
        if (!tiles[i + 3]) continue;
        const auto x = int(i / tile_fields / tiles_high), z = int(i / tile_fields % tiles_high);
        if (!land_cell(x, z, acres, coast)) continue;
        const auto* surface = road(uint32_t(tiles[i + 3]) << 16 | tiles[i + 4]);
        if (!surface) continue;
        constexpr std::array<double, 2> turns[]{{1, 0}, {0, 1}, {-1, 0}, {0, -1}};
        const auto [c, s] = turns[tiles[i + 5]];
        const auto cx = px + (x + .5) * tile_size, cz = py + (z + .5) * tile_size;
        points.clear();
        for (const auto& [vx, vy, vz] : surface->mesh.positions)
            points.push_back({cx + (c * vx + s * vz) * scale, cz + (c * vz - s * vx) * scale, vy});
        geography.triangles(surface->mesh, points, surface->color, 1);
    }
    geography.reset_depth();
    for (const auto& instance : coast.scene.instances) {
        if (stop.stop_requested()) return {};
        const auto& mesh = coast.scene.meshes[instance.mesh];
        const auto [r, g, b, priority] = coast.materials[instance.mesh];
        const double tx = instance.model[3], tz = instance.model[11];
        points.clear();
        for (const auto& [x, y, z] : mesh.positions)
            points.push_back({px + (x + tx - acre_width) * scale, py + (z + tz - acre_width) * scale, y});
        geography.triangles(mesh, points, {r, g, b, 255}, priority);
    }

    auto layer = image(projection.clip_size[0], projection.clip_size[1]);
    for (const auto& item : structures) {
        if (stop.stop_requested()) return {};
        const auto id = static_cast<uint32_t>(item.structure);
        if (!id) continue;
        const auto [width, height] = item.size;
        const auto [x, y] = item.center;
        const auto [a, b, c, d] = item.transform;
        if (id > 5 || !(width >= 1 && width <= 96 && height >= 1 && height <= 96 &&
                        std::abs(x) < 200 && std::abs(y) < 170 && item.opacity > 0 && item.opacity <= 1 &&
                        std::abs(double(a) * d - double(b) * c) >= .01) ||
            !std::ranges::all_of(item.transform, [](float value) { return std::abs(value) <= 2; }))
            throw std::invalid_argument("invalid live minimap infrastructure placement");
        auto placement = item;
        if (full) {
            const auto magnification = float(tile_size) / layout.pixels_per_tile;
            for (size_t axis = 0; axis < 2; ++axis) {
                const auto direction = axis ? -1.f : 1.f;
                const auto previous = layout.clip_size[axis] / 2.f + direction * item.center[axis] - layout.field[axis];
                placement.center[axis] = direction *
                    (projection.field[axis] + magnification * previous - projection.clip_size[axis] / 2.f);
                placement.size[axis] *= magnification;
            }
        }
        const auto& artwork = decoration(id);
        if (item.structure == minimap::Structure::bridge || item.structure == minimap::Structure::bridge_frame)
            draw_decoration(layer, bridge_span(artwork, placement.size), placement);
        else
            draw_decoration(layer, artwork, placement);
    }
    for (int y = 0; y < projection.clip_size[1]; ++y)
        for (int x = 0; x < projection.clip_size[0]; ++x)
            composite(pixel(geography.surface, x, y), pixel(layer, x, y));
    return std::move(geography.surface);
}

const MinimapMarkers& GameMinimap::markers() {
    auto& state = *resources_;
    if (state.marker_atlas) return *state.marker_atlas;
    using minimap::Icon;
    std::array<Texture, static_cast<size_t>(minimap::FullMapArt::end)> icons;
    icons[minimap::marker_texture(Icon::player)] = GameLayout(state.romfs, minimap::marker_art[0].part).art("P_Player_00");
    for (uint32_t index = 1; index < minimap::marker_art.size(); ++index) {
        const auto& source = minimap::marker_art[index];
        const GameLayout part(state.romfs, source.part);
        for (uint32_t type = 0; type < source.type_count; ++type)
            icons[minimap::marker_texture(static_cast<Icon>(index), type)] =
                part.art("P_Icon_00", GameLayoutArt::minimap_marker, type);
    }
    icons[minimap::marker_texture(Icon::sea_pattern)] =
        GameLayout(state.romfs, "MapMini").art("P_SeaPattern_00", GameLayoutArt::sea_pattern);
    const auto large = minimap::full_marker_offset;
    icons[large + minimap::marker_texture(Icon::player)] = GameLayout(state.romfs, "LMapIconPlayer").art("P_Player_00");
    for (uint32_t index = 1; index < minimap::marker_art.size(); ++index) {
        const auto& source = minimap::marker_art[index];
        const GameLayout part(state.romfs, source.part.substr(0, source.part.size() - 1));
        for (uint32_t type = 0; type < source.type_count; ++type)
            icons[large + minimap::marker_texture(static_cast<Icon>(index), type)] =
                part.art("P_Icon_00", GameLayoutArt::full_map_marker, type);
    }
    using minimap::FullMapArt;
    const auto store_art = [&](FullMapArt cell, const GameLayout& page, std::string_view pane) {
        auto art = page.art(pane, GameLayoutArt::full_map_picture);
        constexpr double maximum = 120;
        const auto largest = double(std::max(art.width, art.height));
        if (largest > maximum)
            art = resize(art, std::max(1, int(art.width * maximum / largest)),
                         std::max(1, int(art.height * maximum / largest)));
        icons[static_cast<uint32_t>(cell)] = std::move(art);
    };
    const GameLayout map(state.romfs, "MenuMapFull");
    store_art(FullMapArt::background, map, "P_Base_00");
    store_art(FullMapArt::sea_pattern, map, "P_SeaPattern_00");
    store_art(FullMapArt::resident_panel, map, "P_BtnBase_00");
    store_art(FullMapArt::selected_place, GameLayout(state.romfs, "LMapIconName"), "P_Base_00");
    const GameLayout cursor(state.romfs, "LCursor");
    store_art(FullMapArt::cursor, cursor, "P_Cursor_00");
    store_art(FullMapArt::side_cursor, cursor, "P_Side_00");
    icons[large + minimap::marker_texture(Icon::sea_pattern)] = icons[static_cast<uint32_t>(FullMapArt::sea_pattern)];
    Extent stride{};
    for (const auto& icon : icons) {
        stride[0] = std::max(stride[0], int(icon.width) + 2);
        stride[1] = std::max(stride[1], int(icon.height) + 2);
    }
    constexpr int columns = 8;
    const int width = columns * stride[0], height = (int(icons.size()) + columns - 1) / columns * stride[1];
    const auto& background = icons[static_cast<size_t>(FullMapArt::background)];
    const bool opaque_background = background.width == 1 && background.height == 1 &&
                                   background.rgba.size() == 4 && background.rgba[3] == 255;
    MinimapMarkers result{image(width, height), {}, opaque_background};
    for (size_t i = 0; i < icons.size(); ++i) {
        const auto& icon = icons[i];
        const int w = icon.width, h = icon.height;
        const auto x = int(i % columns) * stride[0] + 1, y = int(i / columns) * stride[1] + 1;
        for (int dy = -1; dy <= h; ++dy)
            for (int dx = -1; dx <= w; ++dx) {
                std::ranges::copy(pixel(icon, std::clamp(dx, 0, w - 1), std::clamp(dy, 0, h - 1)),
                                  pixel(result.texture, x + dx, y + dy).begin());
            }
        result.uv.push_back({float(x) / width, float(y) / height, float(x + w) / width, float(y + h) / height});
    }
    result.texture.clamp = true;
    return state.marker_atlas.emplace(std::move(result));
}

}  // namespace native_scene
