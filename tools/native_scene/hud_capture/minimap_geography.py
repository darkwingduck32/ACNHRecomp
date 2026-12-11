"""Rasterize placed exterior BFRES terrain into a diagnostic top-down minimap."""
from array import array
from collections import Counter
from math import ceil, floor, isfinite

from ..bfres_geometry import decode_geometry, model_sections
from ..shoreline.selection import ACRE_SPACING
from ..snapshot import Scene
from ..terrain_material.road_assets import append_roads, selected_roads
from .minimap import HEIGHT, WIDTH, read_unit_models

WATER = (137, 195, 174)
ROCK = (104, 115, 124)
PALETTE = {
    'mGrass': (68, 116, 78), 'mSand': (236, 218, 157), 'mBeach': (230, 218, 163),
    'mSandStone': (158, 151, 138), 'mFldoutReef': ROCK, 'mFldOutBridge': (167, 137, 101),
}
# On coplanar sections, more specific shoreline geometry covers the base surface.
MATERIAL_PRIORITY = {name: index for index, name in enumerate(PALETTE, 1)}
TILES_PER_ACRE = 16
SHORE_JOIN_TILES = 3
TILE_SIZE = ACRE_SPACING / TILES_PER_ACRE
QUARTER_TURNS = ((1, 0), (0, 1), (-1, 0), (0, -1))


def _shore_join(x, z):
    """Bridge the measured 30-unit gap from solid shore grass to the inner acre."""
    x_acre, z_acre = x // TILES_PER_ACRE, z // TILES_PER_ACRE
    last_x, last_z = WIDTH // TILES_PER_ACRE - 1, HEIGHT // TILES_PER_ACRE - 1
    edge_x, edge_z = x % TILES_PER_ACRE, z % TILES_PER_ACRE
    return (
        (x_acre != 0 or edge_x >= TILES_PER_ACRE - SHORE_JOIN_TILES) and
        (x_acre != last_x or edge_x < SHORE_JOIN_TILES) and
        (z_acre != 0 or edge_z >= TILES_PER_ACRE - SHORE_JOIN_TILES) and
        (z_acre != last_z or edge_z < SHORE_JOIN_TILES)
    )


def _rasterize(depth, priorities, pixels, extent, vertices, color, priority):
    width, height = extent
    (x0, y0, z0), (x1, y1, z1), (x2, y2, z2) = vertices
    determinant = (x1 - x0)*(y2 - y0) - (x2 - x0)*(y1 - y0)
    if abs(determinant) < 1e-8:
        return False
    left, right = max(0, floor(min(x0, x1, x2))), min(width, ceil(max(x0, x1, x2)))
    top, bottom = max(0, floor(min(y0, y1, y2))), min(height, ceil(max(y0, y1, y2)))
    if left >= right or top >= bottom:
        return False
    drawn = False
    for y in range(top, bottom):
        dy = y + 0.5 - y0
        for x in range(left, right):
            dx = x + 0.5 - x0
            a = (dx*(y2-y0) - dy*(x2-x0)) / determinant
            b = (dy*(x1-x0) - dx*(y1-y0)) / determinant
            if a < -1e-7 or b < -1e-7 or a + b > 1.0000001:
                continue
            z = z0 + a*(z1-z0) + b*(z2-z0)
            i = y * width + x
            if z < depth[i] - 1e-4 or (abs(z - depth[i]) <= 1e-4 and priority <= priorities[i]):
                continue
            depth[i] = z
            priorities[i] = priority
            pixels[i*3:i*3+3] = color
            drawn = True
    return drawn


def load_road_surfaces(island, romfs, untiler, projection):
    """Decode the road variants present on this island and their map colors."""
    from PIL import Image, ImageStat

    models = read_unit_models((romfs / 'Bcsv/FieldLandMakingUnitModelParam.bcsv').read_bytes())
    selected = selected_roads(island.tiles, models)
    if not selected:
        return {}
    scene, report = append_roads(Scene(1, 1, projection, (), ()), romfs, untiler, selected=selected)
    # Each map tile is only a few pixels wide. Use the authored texture's mean RGB.
    colors = [bytes(round(value) for value in ImageStat.Stat(
              Image.frombytes('RGBA', (texture.width, texture.height), texture.rgba)).mean[:3])
              for texture in scene.textures]
    meshes = {key: scene.meshes[entry['mesh']] for key, entry in report['entries'].items()}
    return {key: (mesh, colors[mesh.texture]) for key, mesh in meshes.items()}


def _draw_roads(pixels, extent, field_top_left, pixels_per_tile, tiles, surfaces, acre_parts):
    if not surfaces:
        return 0
    depth = array('f', [-float('inf')]) * (extent[0] * extent[1])
    priorities = bytearray(len(depth))
    scale = pixels_per_tile / TILE_SIZE
    count = 0
    for index, tile in enumerate(tiles):
        key = tile.road_model << 16 | tile.road_variation
        if key not in surfaces:
            continue
        x, z = divmod(index, HEIGHT)
        if not _draw_land_cell(x, z, acre_parts):
            continue
        mesh, color = surfaces[key]
        cosine, sine = QUARTER_TURNS[tile.road_rotation]
        cx = field_top_left[0] + (x + 0.5) * pixels_per_tile
        cz = field_top_left[1] + (z + 0.5) * pixels_per_tile
        vertices = tuple((cx + (cosine * vx + sine * vz) * scale,
                          cz + (cosine * vz - sine * vx) * scale, vy)
                         for vx, vy, vz in mesh.positions)
        indices = iter(mesh.indices)
        drawn = False
        for a, b, c in zip(indices, indices, indices):
            if _rasterize(depth, priorities, pixels, extent, (vertices[a], vertices[b], vertices[c]), color, 1):
                drawn = True
        count += drawn
    return count


def _draw_land_cell(x, z, acre_parts):
    part = acre_parts.get((x // TILES_PER_ACRE + 1, z // TILES_PER_ACRE + 1))
    return not part or (not part.startswith('FldOutSea') and _shore_join(x, z))


def render_geography(report, terrain, romfs, extent, field_top_left, pixels_per_tile, *, tiles, road_surfaces):
    """Return a map capture image and coverage of authored exterior contributions.

    The grid starts one authored 160-unit acre inside the saved 9 ? 8 field.
    Saved areas with an exterior asset use the asset footprint to decide land
    coverage. Terraform colors are drawn directly in the other acres.
    """
    from PIL import Image

    if terrain.size != (WIDTH, HEIGHT) or terrain.mode != 'RGB' or not 0 < pixels_per_tile <= 16:
        raise ValueError('unexpected minimap terrain raster')
    width, height = extent
    px, py = field_top_left
    if not (0 <= px < width and 0 <= py < height and px + WIDTH*pixels_per_tile <= width and
            py + HEIGHT*pixels_per_tile <= height):
        raise ValueError('terraform grid falls outside the minimap capture')
    terrain_pixels = terrain.load()
    image = Image.new('RGB', extent, WATER)
    out = image.load()
    acre_parts = {(acre['column'], acre['row']): acre['archive'] for acre in report['outside_acres']}
    joins = 0
    for z in range(HEIGHT):
        for x in range(WIDTH):
            if not _draw_land_cell(x, z, acre_parts):
                continue
            if (x // TILES_PER_ACRE + 1, z // TILES_PER_ACRE + 1) in acre_parts:
                joins += 1
            color = terrain_pixels[x, z]
            start_x, start_y = px + x*pixels_per_tile, py + z*pixels_per_tile
            for yi in range(start_y, start_y + pixels_per_tile):
                for xi in range(start_x, start_x + pixels_per_tile):
                    out[xi, yi] = color

    pixels = bytearray(image.tobytes())
    road_tiles = _draw_roads(pixels, extent, field_top_left, pixels_per_tile, tiles, road_surfaces, acre_parts)
    depth = array('f', [-float('inf')]) * (width * height)
    priorities = bytearray(width * height)
    cache = {}
    mesh_count, instances, triangles, contributing_triangles = Counter(), Counter(), Counter(), Counter()

    for acre in report['outside_acres']:
        name = acre['archive']
        if name not in cache:
            archive = romfs / 'Model' / f'{name}.Nin_NX_NVN.zs'
            entries = []
            for section in model_sections(archive, 'output.bfres', name):
                if section.material not in PALETTE or section.mesh_count != 1:
                    continue
                geom = decode_geometry(archive, 'output.bfres', name, section.name)
                entries.append((section.material, geom))
                mesh_count[section.material] += 1
            cache[name] = entries
        tx = acre['column']*ACRE_SPACING + ACRE_SPACING/2
        tz = acre['row']*ACRE_SPACING + ACRE_SPACING/2
        scale = pixels_per_tile / TILE_SIZE
        for material, geometry in cache[name]:
            translated = tuple((px + (x + tx - ACRE_SPACING)*scale, py + (z + tz - ACRE_SPACING)*scale, y)
                               for x, y, z in geometry.positions)
            if any(not all(map(isfinite, vertex)) for vertex in translated):
                raise ValueError('nonfinite BFRES minimap exterior coordinates')
            instances[material] += 1
            indices = iter(geometry.indices)
            for a, b, c in zip(indices, indices, indices):
                triangles[material] += 1
                if _rasterize(depth, priorities, pixels, extent,
                              (translated[a], translated[b], translated[c]),
                              bytes(PALETTE[material]), MATERIAL_PRIORITY[material]):
                    contributing_triangles[material] += 1
    raster = Image.frombytes('RGB', extent, bytes(pixels))
    coverage = dict(world_origin_xz=[ACRE_SPACING, ACRE_SPACING], world_units_per_tile=TILE_SIZE,
                    design_pixels_per_tile=pixels_per_tile, unique_meshes=mesh_count,
                    estimated_shore_join_tiles=joins,
                    authored_road_tiles=road_tiles,
                    placed_meshes=instances, authored_triangles=triangles,
                    triangles_that_wrote_pixels=contributing_triangles,
                    retained_exterior_pixels={name: priorities.count(priority)
                                              for name, priority in MATERIAL_PRIORITY.items()})
    return raster, coverage
