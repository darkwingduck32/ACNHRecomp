// Included after the resident terrain catalog in native_capture::live.

struct FieldModel {
    uint32_t key;
    const TerrainModel* terrain;
    bool river;
};

struct FieldRoad {
    uint32_t key, mesh;
};

#include "live_field_map_catalog.h"

namespace field_terrain {
using native_field_grid::cell_count;
using native_field_grid::height;
using native_field_grid::width;
using native_field_grid::Tiles;
using native_field_grid::Land;

constexpr std::array<std::array<float, 2>, 4> turns{{{1, 0}, {0, 1}, {-1, 0}, {0, -1}}};
constexpr float origin = 165, spacing = 10, elevation_spacing = 15;
constexpr float path_lift = 0.04f;

struct Cell {
    const FieldModel* model{};
    std::array<float, 12> transform{};
    bool operator==(const Cell&) const = default;
};

struct Patch {
    NativeSceneLiveInstance instance;
    size_t cell;
};

struct ChangedCell {
    size_t index;
    Cell previous;
};

struct Cache {
    Tiles observed{}, decoded{};
    Land observed_land, decoded_land;
    bool loaded{}, valid{};
    U changed_frame = UINT64_MAX;
    std::array<Cell, cell_count> cells{};
    std::vector<ChangedCell> changed;
    std::vector<Patch> patches;
    std::vector<size_t> rivers;
    std::vector<Patch> roads;
#ifdef NX_LIVE_EQUIPMENT_ASSETS
    std::map<uint32_t, uint32_t> streamed_roads;
#endif

    bool update(U frame) {
        if (!native_field_grid::read(frame, field_expected_acres, observed, observed_land)) return false;
        if (loaded && observed == decoded && observed_land == decoded_land) return valid;
        const bool had_field = valid;
        decoded = observed;
        decoded_land = observed_land;
        loaded = true;
        valid = false;
        changed_frame = frame;
        changed.clear();
        patches.clear();
        rivers.clear();
        roads.clear();
        for (size_t i = 0; i < cells.size(); ++i) {
            auto& cell = cells[i];
            const Cell previous = cell;
            cell = {};
            const auto& tile = decoded[i];
            const uint32_t key = uint32_t(tile.model) << 16 | tile.variation;
            const auto entry = std::ranges::lower_bound(field_models, key, {}, &FieldModel::key);
            if (entry == std::end(field_models) || entry->key != key ||
                tile.rotation >= turns.size() || tile.elevation > 3) {
                if (decoded_land[i]) return false;
                continue;
            }
            const auto [c, s] = turns[tile.rotation];
            const float x = origin + float(i / height) * spacing, z = origin + float(i % height) * spacing;
            cell = {entry, {c, 0, s, x, 0, 1, 0, tile.elevation * elevation_spacing, -s, 0, c, z}};
            if (had_field && previous.model && previous != cell) changed.push_back({i, previous});
            if (!decoded_land[i]) continue;
            if (entry->river) rivers.push_back(i);
            for (const auto& section : entry->terrain->sections) {
                NativeSceneLiveInstance instance{};
                instance.mesh = section.mesh;
                std::ranges::copy(section.color, instance.rgba);
                std::ranges::copy(cell.transform, instance.model);
                patches.push_back({instance, i});
            }
            if (tile.road_model && tile.road_rotation < turns.size()) {
                const uint32_t road_key = uint32_t(tile.road_model) << 16 | tile.road_variation;
                std::optional<uint32_t> mesh;
#ifdef NX_LIVE_EQUIPMENT_ASSETS
                if (native_furniture_source::stream_roads()) {
                    const auto found = streamed_roads.find(road_key);
                    if (found != streamed_roads.end()) mesh = found->second;
                    else if (auto reference = native_furniture_source::road_reference(road_key)) {
                        streamed_roads.emplace(road_key, *reference);
                        mesh = reference;
                    }
                } else
#endif
                {
                    const auto road = std::ranges::lower_bound(field_road_models, road_key, {}, &FieldRoad::key);
                    if (road != field_road_models.end() && road->key == road_key) mesh = road->mesh;
                }
                if (mesh) {
                    const auto [cosine, sine] = turns[tile.road_rotation];
                    roads.push_back({{*mesh, {1, 1, 1, 1},
                                      {cosine, 0, sine, x, 0, 1, 0, cell.transform[7] + path_lift, -sine, 0, cosine, z}}, i});
                }
            }
        }
        // Batch the stable field geometry while leaving existing scene order intact.
        const auto mesh = [](const Patch& patch) { return patch.instance.mesh; };
        std::ranges::sort(patches, {}, mesh);
        std::ranges::sort(roads, {}, mesh);
        valid = true;
        return true;
    }
};

inline std::optional<size_t> cell_at(float x, float z, float center) {
    if (!(x >= center && z >= center && x <= center + (width - 1) * spacing &&
          z <= center + (height - 1) * spacing)) return std::nullopt;
    const int col = int(std::lround((x - center) / spacing));
    const int row = int(std::lround((z - center) / spacing));
    if (std::abs(x - (center + col * spacing)) > 1e-3f ||
        std::abs(z - (center + row * spacing)) > 1e-3f) return std::nullopt;
    return size_t(col) * height + row;
}

#ifdef NX_LIVE_EQUIPMENT_ASSETS
struct GroundDesignCache {
    native_field_grid::GroundDesigns observed{}, placed{};
    std::vector<size_t> cells;
    bool loaded{};

    bool update(U frame) {
        if (!native_field_grid::read_ground_designs(frame, observed)) return false;
        if (loaded && placed == observed) return true;
        placed = observed;
        loaded = true;
        cells.clear();
        for (size_t i = 0; i < placed.size(); ++i)
            if (placed[i] < native_design_source::basic_slots) cells.push_back(i);
        return true;
    }
};

inline size_t append_ground_designs(U frame, const Cache& terrain, const Land& transitioning,
                                    std::vector<NativeSceneLiveInstance>& instances) {
    if (!native_furniture_source::enabled()) return 0;
    thread_local GroundDesignCache layout;
    if (!layout.update(frame)) return 0;
    std::array<std::optional<uint32_t>, native_design_source::basic_slots> meshes{};
    std::bitset<native_design_source::basic_slots> resolved;
    const auto before = instances.size();
    for (const auto i : layout.cells) {
        if (!terrain.decoded_land[i] || transitioning[i]) continue;
        const auto slot = layout.placed[i];
        if (!resolved[slot]) {
            meshes[slot] = native_design_source::ground_reference(slot);
            resolved.set(slot);
        }
        if (!meshes[slot]) continue;
        if (instances.size() == NATIVE_SCENE_LIVE_MAX_INSTANCES) break;
        const auto& transform = terrain.cells[i].transform;
        instances.push_back({*meshes[slot], {1, 1, 1, 1},
            {1, 0, 0, transform[3], 0, 1, 0, transform[7] + 2 * path_lift, 0, 0, 1, transform[11]}});
    }
    return instances.size() - before;
}
#endif

#ifdef NX_LIVE_FENCE_CATALOG
#if defined(NX_LIVE_EQUIPMENT_ASSETS) && __has_include("live_fence_snow_catalog.h") && __has_include("fence_snow_live.h")
#define NX_LIVE_FENCE_SNOW_CATALOG
#include "live_fence_snow_catalog.h"
#endif

inline bool fences_enabled() {
    static const bool enabled = [] {
        const auto* setting = std::getenv("NX_NATIVE_SCENE_LIVE_FENCES");
        return !setting || std::string_view(setting) == "1";
    }();
    return enabled;
}

struct FencePlacement {
    const native_foreground_live::FenceItem* item{};
    uint32_t facing{};
};

struct FenceCache {
    native_field_grid::FieldItems previous{}, observed{};
    std::array<FencePlacement, native_field_grid::item_count> cells{};
    std::vector<size_t> placed;
#ifdef NX_LIVE_FENCE_SNOW_CATALOG
    std::array<std::array<std::optional<uint32_t>, 6>, std::size(native_foreground_live::fence_models)> snow{};
#endif
    bool loaded{};

    bool update(U frame) {
        if (!native_field_grid::read_items(frame, observed)) return false;
        if (loaded && std::memcmp(previous.data(), observed.data(), sizeof(observed)) == 0) return true;
        loaded = true;
        previous = observed;
        cells.fill({});
        placed.clear();
        for (size_t i = 0; i < observed.size(); ++i) {
            const auto& field = observed[i];
            if (field.id < 60000 || field.id >= 0xfffdu || field.flags & 0x20 || field.options > 1) continue;
            const auto& catalog = native_foreground_live::fence_items;
            const auto item = std::ranges::lower_bound(catalog, field.id, {}, &native_foreground_live::FenceItem::item);
            if (item == std::end(catalog) || item->item != field.id) continue;
            const auto cell = i % cells.size();
            if (cells[cell].item) continue;
            cells[cell] = {item, field.options};
            placed.push_back(cell);
        }
        return true;
    }
};

inline size_t append_fences(U frame, const Cache& terrain, std::vector<NativeSceneLiveInstance>& instances,
                            std::vector<float>& foliage) {
    using native_field_grid::item_height;
    using native_field_grid::item_width;
    constexpr float item_spacing = spacing / 2;
    constexpr float terrain_edge = origin - item_spacing;
    constexpr int terrain_item_column = static_cast<int>(terrain_edge / item_spacing);
    constexpr std::array<std::array<int, 2>, 4> direction{{{2, 0}, {0, -2}, {-2, 0}, {0, 2}}};
    // The local meshes extend east, north, west, and south in this bit order.
    constexpr std::array<unsigned, 6> edges{0, 4, 5, 3, 13, 15};
    const auto elevation = [&](int x, int z) -> std::optional<uint16_t> {
        // The item layers include the west exterior acre, and their first row starts at the inland north edge.
        if (x < terrain_item_column || z < 0) return {};
        const int column = (x - terrain_item_column) / 2, row = z / 2;
        if (column >= width || row >= height) return {};
        const size_t cell = size_t(column) * height + row;
        if (!terrain.decoded_land.test(cell) || terrain.decoded[cell].elevation > 3) return {};
        return terrain.decoded[cell].elevation;
    };
    thread_local auto cache = std::make_unique<FenceCache>();
    if (!cache->update(frame)) return 0;
    static const bool trace = std::getenv("NX_NATIVE_SCENE_FENCE_TRACE") != nullptr;
    const auto before = instances.size();
#ifdef NX_LIVE_FENCE_SNOW_CATALOG
    const bool winter = native_fence_snow::visible.load(std::memory_order_relaxed);
#endif
    for (const size_t cell : cache->placed) {
        const int x = static_cast<int>(cell / item_height), z = static_cast<int>(cell % item_height);
        const auto height_level = elevation(x, z);
        if (!height_level) continue;
        const auto placement = cache->cells[cell];
        const auto& forms = native_foreground_live::fence_models[placement.item->model];
        unsigned connected = 0;
        for (size_t axis = 0; axis < direction.size(); ++axis) {
            const int nx = x + direction[axis][0], nz = z + direction[axis][1];
            if (nx < 0 || nx >= int(item_width) || nz < 0 || nz >= int(item_height)) continue;
            const auto* neighbor = cache->cells[size_t(nx) * item_height + nz].item;
            if (neighbor && neighbor->model == placement.item->model && elevation(nx, nz) == height_level)
                connected |= 1u << axis;
        }
        auto turn = placement.facing & 3;
        size_t form = 0;
        if (connected) {
            bool matched = false;
            for (size_t index = 1; index < edges.size() && !matched; ++index) {
                if (std::popcount(edges[index]) != std::popcount(connected)) continue;
                for (unsigned rotate = 0; rotate != 4; ++rotate) {
                    const unsigned step = (placement.facing + rotate) & 3;
                    if (((edges[index] << step | edges[index] >> (4 - step)) & 15u) != connected) continue;
                    form = index;
                    turn = step;
                    matched = true;
                    break;
                }
            }
            if (!matched) continue;
        }
        const auto [sections, count] = forms[form];
        std::optional<uint32_t> snow;
#ifdef NX_LIVE_FENCE_SNOW_CATALOG
        const auto& winter_model = fence_snow_models[placement.item->model];
        if (winter && (winter_model.forms & (1u << form))) {
            auto& mesh = cache->snow[placement.item->model][form];
            if (!mesh) {
                auto model = std::string(winter_model.model);
                model.push_back('_');
                model.push_back("ABCDGH"[form]);
                mesh = native_furniture_source::fence_snow_reference(winter_model.archive, model);
            }
            snow = mesh;
        }
#endif
        if (count + bool(snow) > NATIVE_SCENE_LIVE_MAX_INSTANCES - instances.size()) break;
        foliage.resize(instances.size(), NATIVE_SCENE_LIVE_NO_FOLIAGE);
        const auto [c, s] = turns[turn];
        const float offset_x = float(x + 1) * item_spacing, offset_z = terrain_edge + float(z + 1) * item_spacing;
        const auto transform = std::array{c, 0.f, s, offset_x, 0.f, 1.f, 0.f, *height_level * elevation_spacing,
                                          -s, 0.f, c, offset_z};
        const auto append_mesh = [&](uint32_t mesh, float row) {
            NativeSceneLiveInstance instance{mesh, {1, 1, 1, 1}, {}};
            std::ranges::copy(transform, instance.model);
            instances.push_back(instance);
            foliage.push_back(row);
        };
        if (trace && frame % 60 == 0)
            std::fprintf(stderr, "native fence placement %llu %u %d %d %c %u %.9f %zu\n",
                         static_cast<unsigned long long>(frame), unsigned(placement.item->item), x, z,
                         "ABCDGH"[form], unsigned(turn), placement.item->row, count);
        for (const auto& mesh : std::span(sections, count)) {
            append_mesh(mesh.mesh, mesh.graded ? placement.item->row : float(NATIVE_SCENE_LIVE_NO_FOLIAGE));
        }
        if (snow) append_mesh(*snow, NATIVE_SCENE_LIVE_NO_FOLIAGE);
    }
    return instances.size() - before;
}
#endif

struct Result {
    size_t covered{}, added{}, water{}, roads{}, transitioning{}, fences{}, ground_designs{};
};

#ifdef NX_COMPILED_NATIVE_REACTION_PARTICLES
inline void append_splash_receivers(U frame, const std::array<float, 16>& camera, const Cache* cache,
                                    const Land& transitioning, std::optional<float> water_offset,
                                    std::vector<NativeSceneLiveInstance>& instances, bool live_shoreline) {
    using native_reaction_particles::SplashContact;
    std::array<size_t, 2> ground_count{}, water_count{};
    size_t river_sprites{}, river_rings{};
    const auto receiver = [&](float x, float z, SplashContact contact) -> std::optional<float> {
        if (!cache) return {};
        // The published transform describes a flat receiver only for these authored full tiles.
        constexpr float first = origin - spacing / 2;
        if (!(x >= first && z >= first && x < first + width * spacing && z < first + height * spacing))
            return {};
        const auto column = size_t((x - first) / spacing);
        const auto row = size_t((z - first) / spacing);
        const auto index = column * height + row;
        const auto& cell = cache->cells[index];
        if (!cell.model || !cache->decoded_land[index] || transitioning[index]) return {};
        if (contact == SplashContact::river_sprite || contact == SplashContact::river_ring) {
            if (!water_offset || !cell.model->river) return {};
            const bool ring = contact == SplashContact::river_ring;
            ++(ring ? river_rings : river_sprites);
            // The river plane extends beneath the banks, which still occlude these draws.
            constexpr float ring_depth_lift = .01f;
            return cell.transform[7] + *water_offset + (ring ? ring_depth_lift : 0.f);
        }
        const bool watering = contact == SplashContact::watering;
        const auto& terrain = *cell.model->terrain;
        if (terrain.archive == "FldUnit" && terrain.model == "Base_0") {
            ++ground_count[watering];
            return cell.transform[7] + (cache->decoded[index].road_model ? path_lift : 0.f);
        }
        if (water_offset && terrain.archive == "FldUnitRiver" && terrain.model == "River8A_0") {
            ++water_count[watering];
            return cell.transform[7] + *water_offset;
        }
        return {};
    };
    native_reaction_particles::append_surface_splashes(frame, camera, instances, NATIVE_SCENE_LIVE_MAX_INSTANCES,
                                                       receiver, live_shoreline);
    static const bool trace = std::getenv("NX_REACTION_WITNESS") != nullptr;
    if (trace && (ground_count[0] || water_count[0]))
        std::fprintf(stderr, "live rain contact receivers frame=%llu ground=%zu water=%zu\n",
                     static_cast<unsigned long long>(frame), ground_count[0], water_count[0]);
    if (trace && (ground_count[1] || water_count[1]))
        std::fprintf(stderr, "live watering splash receivers frame=%llu ground=%zu water=%zu\n",
                     static_cast<unsigned long long>(frame), ground_count[1], water_count[1]);
    if (trace && (river_sprites || river_rings))
        std::fprintf(stderr, "live watering river receivers frame=%llu sprites=%zu rings=%zu\n",
                     static_cast<unsigned long long>(frame), river_sprites, river_rings);
}
#endif

inline Result append(U frame, std::vector<NativeSceneLiveInstance>& instances, std::optional<uint32_t> river_mesh,
                     [[maybe_unused]] std::vector<float>* foliage = nullptr,
                     [[maybe_unused]] const std::array<float, 16>* splash_camera = nullptr,
                     [[maybe_unused]] bool live_shoreline = false) {
    const auto shore_only = [&] {
#ifdef NX_COMPILED_NATIVE_REACTION_PARTICLES
        if (splash_camera && live_shoreline)
            append_splash_receivers(frame, *splash_camera, nullptr, {}, {}, instances, true);
#endif
        return Result{};
    };
    static const auto tile_meshes = [] {
        std::bitset<terrain_mesh_count> meshes;
        for (const auto& entry : field_models)
            for (const auto& section : entry.terrain->sections)
                meshes.set(section.mesh);
        return meshes;
    }();
    thread_local const auto cached = std::make_unique<Cache>();
    auto& cache = *cached;
    if (!cache.update(frame)) return shore_only();
    std::bitset<cell_count> covered, water, transitioning;
    std::optional<float> river_offset;
    bool uniform_water = true;
    for (const auto& instance : instances) {
        const auto& transform = instance.model;
        if (instance.mesh == river_mesh) {
            if (const auto i = cell_at(transform[3], transform[11], origin - spacing / 2)) {
                water.set(*i);
                const auto& cell = cache.cells[*i];
                if (cell.model && cell.model->river) {
                    const float offset = transform[7] - cell.transform[7];
                    if (river_offset && std::abs(offset - *river_offset) > 1e-3f) uniform_water = false;
                    river_offset = offset;
                }
            }
        }
        if (instance.mesh >= terrain_mesh_count || !tile_meshes[instance.mesh]) continue;
        if (const auto i = cell_at(transform[3], transform[11], origin)) {
            const auto matches = [&](const Cell& cell) {
                return cell.model && std::ranges::find(cell.model->terrain->sections, instance.mesh, &TerrainSection::mesh)
                                     != cell.model->terrain->sections.end() &&
                       std::ranges::equal(cell.transform, transform, [](float a, float b) { return std::abs(a - b) <= 1e-3f; });
            };
            if (!matches(cache.cells[*i])) {
                // On the edit frame, evaluated geometry can still represent the previous tile.
                if (cache.changed_frame != frame) return shore_only();
                const auto old = std::ranges::lower_bound(cache.changed, *i, {}, &ChangedCell::index);
                if (old == cache.changed.end() || old->index != *i || !matches(old->previous)) return shore_only();
                transitioning.set(*i);
            }
            covered.set(*i);
        }
    }
    if ((covered & ~transitioning).none() ||
        instances.size() + cache.patches.size() + cache.rivers.size() + cache.roads.size() > NATIVE_SCENE_LIVE_MAX_INSTANCES)
        return shore_only();
    const auto start = instances.size();
    for (const Patch& patch : cache.patches)
        if (!covered[patch.cell]) instances.push_back(patch.instance);
    Result result{covered.count(), instances.size() - start, 0, 0, transitioning.count()};
    if (river_offset && uniform_water) {
        // A visible riverbed can still lack a placement from the live water source.
        for (const auto i : cache.rivers) {
            if (transitioning[i] || water[i]) continue;
            const auto& transform = cache.cells[i].transform;
            NativeSceneLiveInstance surface{
                *river_mesh, {0.17f, 0.50f, 0.81f, 1},
                {spacing, 0, 0, transform[3] - spacing / 2, 0, 1, 0, transform[7] + *river_offset,
                 0, 0, spacing, transform[11] - spacing / 2},
            };
            instances.push_back(surface);
            ++result.water;
        }
    }
    for (const Patch& road : cache.roads) {
        if (transitioning[road.cell]) continue;
        instances.push_back(road.instance);
        ++result.roads;
    }
#ifdef NX_LIVE_EQUIPMENT_ASSETS
    result.ground_designs = append_ground_designs(frame, cache, transitioning, instances);
#endif
#ifdef NX_LIVE_FENCE_CATALOG
    if (foliage && fences_enabled()) result.fences = append_fences(frame, cache, instances, *foliage);
#endif
#ifdef NX_COMPILED_NATIVE_REACTION_PARTICLES
    if (splash_camera) append_splash_receivers(frame, *splash_camera, &cache, transitioning,
                                               uniform_water ? river_offset : std::nullopt, instances, live_shoreline);
#endif
    return result;
}

}  // namespace field_terrain
