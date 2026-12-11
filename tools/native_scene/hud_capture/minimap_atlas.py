"""Compose a copied-save minimap preview as a native screen-space sprite."""
import argparse
from dataclasses import replace
from hashlib import sha256
import json
from pathlib import Path
from struct import unpack_from
import subprocess
from tempfile import TemporaryDirectory

from tools.maxwell.bntx import parse_bntx

from ..shoreline.selection import SAVE_ACRE_ARRAY
from ..snapshot import Instance, Mesh, Scene, Sprite, Texture, write_snapshot
from .decoration import _materials
from .layout import _layout, _layout_blocks, _sarc_member
from .minimap import HEIGHT, TILE_FORMAT, WIDTH, rasterize_layout, read_island_layout, write_layout_fixture
from .text import _resource_slots

IDENTITY = (1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0)
PROJECTION = (1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1)
WHITE = (1.0, 1.0, 1.0, 1.0)
FULL = (0.0, 0.0, 1.0, 1.0)


def _authored_frame(romfs, untiler, output):
    layout, blob, arc, size = _layout(romfs, 'MapMini')
    _, start, length = next(block for block in _layout_blocks(layout) if block[0] == b'txl1')
    slots = _resource_slots(layout, start, length)
    _, start, length = next(block for block in _layout_blocks(layout)
                            if block[0] == b'wnd1' and layout[block[1]+12:block[1]+22] == b'W_Base_00\0')
    # This exact single-frame window draws its full-frame material through the slot at +0xa8.
    if length != 172 or unpack_from('<BB2xII', layout, start + 100) != (1, 3, 112, 164):
        raise ValueError('unsupported authored minimap window geometry')
    frame_offset, = unpack_from('<I', layout, start + 164)
    if frame_offset != 168:
        raise ValueError('unsupported authored minimap window frame offset')
    material = _materials(layout)[unpack_from('<H', layout, start + frame_offset)[0]]
    name = slots[unpack_from('<H', material, 44)[0]]
    if name != 'MiniMapBase^t' or material[:12] != b'W_Base_00LT\0':
        raise ValueError('unexpected authored minimap frame material')
    offset, length = _sarc_member(blob, arc, size, 'timg/__Combined.bntx')
    frame = _tinted_picture(blob[offset:offset + length], name, material, untiler, output)
    if frame.size != (190, 160):
        raise ValueError('unexpected authored minimap frame texture size')
    return frame


def _tinted_picture(combined, name, material, untiler, output):
    from PIL import Image

    low, high = material[36:39], material[40:43]
    table, = unpack_from('<Q', combined, 0x28)
    (index, frame), = [(i, tex) for i, tex in enumerate(parse_bntx(combined)) if tex.name == name]
    info, = unpack_from('<Q', combined, table + index*8)
    swizzles = {0x1D01: b'\x01\x01\x01\x02', 0x1E01: b'\x02\x02\x02\x03'}
    if frame.format not in swizzles or (frame.levels, frame.tile_mode, frame.depth, frame.layers, frame.samples) != (1, 0, 1, 1, 1):
        raise ValueError(f'unexpected authored minimap texture format for {name}')
    if (not 0 < frame.width <= 512 or not 0 < frame.height <= 512 or frame.block_height_log2 > 5 or
            combined[info+0x58:info+0x5c] != swizzles[frame.format] or (material[39], material[43]) != (0, 255)):
        raise ValueError(f'unsupported minimap channel or color mapping for {name}')
    with TemporaryDirectory(dir=output) as temporary:
        folder = Path(temporary)
        source, metadata = folder / 'frame.tiled.bin', folder / 'frame.txt'
        source.write_bytes(frame.tiled())
        metadata.write_text(f'{frame.width} {frame.height} 1 1 4 4 {frame.bpb} '
                            f'{1 << frame.block_height_log2} {frame.format_name}\n0\n',
                            encoding='ascii')
        subprocess.run([str(untiler.resolve(strict=True)), str(source), str(metadata), str(folder)],
                       check=True, capture_output=True)
        data = (folder / 'frame.linear.bin').read_bytes()
    if len(data) != ((frame.width + 3) // 4) * ((frame.height + 3) // 4) * frame.bpb:
        raise ValueError(f'incorrect decoded minimap texture size for {name}')
    if frame.format == 0x1D01:
        alpha = Image.frombytes('L', (frame.width, frame.height), data, 'bcn', (4, 'BC4'))
        image = Image.new('RGBA', alpha.size, (*high, 255))
        image.putalpha(alpha)
        return image
    image = Image.frombytes('RGB', (frame.width, frame.height), data, 'bcn', (5, 'BC5'))
    gray, alpha, _ = image.split()
    rgb = [gray.point([round(a + (b-a)*value/255) for value in range(256)]) for a, b in zip(low, high)]
    return Image.merge('RGBA', (*rgb, alpha))


def _tracks(layout, clip, pane, property):
    track, = (track for track in layout['animations'][clip]['tracks']
              if (track['pane'], track['tag'], track['property']) == (pane, 'FLPA', property))
    return track['keys']


def _atlas(report, frame, terrain, *, geographic_romfs=None, tiles=(), road_surfaces=None, infrastructure=None):
    from PIL import Image, ImageDraw

    page = report['layout']['MapMini']
    nested = report['layout']['LMapMini']
    layout = report['layout']
    width, height = map(int, page['W_Base_00']['extent'])
    if tuple(frame.size) != (width//2, height//2) or page['W_Base_00']['origin'] != 2:
        raise ValueError('unsupported minimap frame sizing or anchoring')
    if _tracks(layout, 'MapPos', 'L_MapMini_00', 0)[0][:2] != (0.0, 0.0):
        raise ValueError('unsupported minimap MapPos key zero')
    dx = tuple(nested[f'P_LineLength_{i:02d}']['translation'][0] for i in range(6))
    dy = tuple(nested[f'P_LineSide_{i:02d}']['translation'][1] for i in range(5))
    pitch = dx[1] - dx[0]
    if any(b - a != pitch for a, b in zip(dx, dx[1:])) or any(a - b != pitch for a, b in zip(dy, dy[1:])):
        raise ValueError('unexpected authored acre pitch')
    if pitch <= 0 or pitch % 16:
        raise ValueError('minimap acre pitch does not align with the tile raster')
    scale = int(pitch // 16)
    wx, wy, _ = page['W_Base_00']['translation']
    # W_Base uses the right horizontal and centered vertical origin.
    relative_left, relative_top = wx - width, wy + height / 2
    grid_y = nested['N_Line_00']['translation'][1]
    left, top = dx[0] - pitch, dy[0] + pitch + grid_y
    rx, ry = int(left - relative_left), int(relative_top - top)
    tw, th = WIDTH * scale, HEIGHT * scale
    clip_w, clip_h = nested['N_Capture_00']['extent']
    if not (-clip_w / 2 <= left <= left + tw <= clip_w / 2
            and -clip_h / 2 <= top - th <= top <= clip_h / 2):
        raise ValueError('semantic terrain exceeds authored map capture')
    atlas = frame.resize((width, height), Image.Resampling.BILINEAR)
    coverage = None
    if geographic_romfs is None:
        atlas.alpha_composite(terrain.convert('RGBA').resize((tw, th), Image.Resampling.NEAREST), (rx, ry))
    else:
        from .minimap_geography import render_geography

        clip_l, clip_t = -clip_w / 2, clip_h / 2
        raster, coverage = render_geography(report, terrain, geographic_romfs, (int(clip_w), int(clip_h)),
                                            (int(left - clip_l), int(clip_t - top)), scale,
                                            tiles=tiles, road_surfaces=road_surfaces)
        capture = raster.convert('RGBA')
        if infrastructure is not None:
            capture.alpha_composite(infrastructure)
        atlas.alpha_composite(capture, (int(clip_l - relative_left), int(relative_top - clip_t)))
    # A diagnostic grid at the exact authored separator coordinates.
    grid = Image.new('RGBA', atlas.size)
    painter = ImageDraw.Draw(grid)
    for column in dx:
        x = int(column - relative_left)
        painter.line((x, ry, x, ry + th - 1), fill=(255, 255, 255, 54))
    for row in dy:
        y = int(relative_top - row - grid_y)
        painter.line((rx, y, rx + tw - 1, y), fill=(255, 255, 255, 54))
    atlas.alpha_composite(grid)

    screen_w, screen_h = page['RootPane']['extent']
    px = _tracks(layout, 'In', 'N_InOut_01', 0)[-1][1]
    py = page['N_InOut_01']['translation'][1]
    l, t = px + relative_left, py + relative_top
    rect = (0.5 + l / screen_w, 0.5 - t / screen_h,
            0.5 + (l + width) / screen_w, 0.5 - (t - height) / screen_h)
    return atlas, rect, coverage


def _fingerprint(tile_rows, outside_ids):
    digest = sha256()
    for tile in tile_rows:
        digest.update(TILE_FORMAT.pack(*tile))
    digest.update(SAVE_ACRE_ARRAY.pack(*outside_ids))
    return digest.hexdigest()


def layout_fingerprint(island):
    rows = ((tile.model, tile.variation, tile.rotation, tile.road_model,
             tile.road_variation, tile.road_rotation, tile.elevation) for tile in island.tiles)
    return _fingerprint(rows, island.outside_acres)


def save_fingerprint(device_save):
    return layout_fingerprint(read_island_layout(device_save))


def add_minimap_sprite(scene, device_save, romfs, untiler, output, *, show=False, geography=False):
    return add_layout_minimap_sprite(scene, read_island_layout(device_save), romfs, untiler, output,
                                     show=show, geography=geography)


def _compose_layout_atlas(island, report, pixels, romfs, untiler, scratch, geography, decorations=()):
    """Compose live map pixels without a catalog, generated header or saved raster."""
    from PIL import Image

    terrain = Image.frombytes('RGB', (WIDTH, HEIGHT), bytes(pixels))
    roads = None
    if geography:
        from .minimap_geography import load_road_surfaces

        roads = load_road_surfaces(island, romfs, untiler, PROJECTION)
    infrastructure = None
    if decorations:
        from .minimap_infrastructure import draw_layer

        extent = tuple(map(int, report['layout']['LMapMini']['N_Capture_00']['extent']))
        infrastructure = draw_layer(extent, decorations, romfs, untiler, scratch)
    return _atlas(report, _authored_frame(romfs, untiler, scratch), terrain,
                  geographic_romfs=romfs if geography else None, tiles=island.tiles, road_surfaces=roads,
                  infrastructure=infrastructure)


def compose_layout_atlas(island, romfs, untiler, scratch, *, geography=False, decorations=()):
    report, pixels = rasterize_layout(island, romfs)
    return _compose_layout_atlas(island, report, pixels, romfs, untiler, scratch, geography, decorations)


def add_layout_minimap_sprite(scene, island, romfs, untiler, output, *, show=False, geography=False):
    """Append the minimap for an owned island layout snapshot."""
    report, pixels = rasterize_layout(island, romfs)
    write_layout_fixture(report, pixels, output)
    atlas, rect, coast = _compose_layout_atlas(island, report, pixels, romfs, untiler, output, geography)
    atlas.save(output / 'minimap-atlas.png')
    fingerprint = layout_fingerprint(island)
    slot = len(scene.textures)
    sprite = Sprite(slot, rect, FULL, WHITE)
    rect_cpp = ', '.join(f'{float(value).hex()}f' for value in rect)
    (output / 'live_minimap_catalog.h').write_text(
        '#pragma once\n#include <string_view>\n#include <vector>\n#include "live_render.h"\n'
        'namespace native_minimap {\n'
        f'inline constexpr std::string_view save_fingerprint = "{fingerprint}";\n'
        'inline bool append(std::string_view loaded_fingerprint, bool map_is_visible,\n'
        '                   unsigned map_pos, std::vector<NativeSceneLiveSprite>& sprites) {\n'
        '    if (!map_is_visible || map_pos != 0 || loaded_fingerprint != save_fingerprint) return false;\n'
        f'    sprites.push_back({{{slot}, {{{rect_cpp}}}, {{0, 0, 1, 1}}, {{1, 1, 1, 1}}}});\n'
        '    return true;\n}\n}\n', encoding='ascii')
    coverage = dict(texture_slot=slot, save_fingerprint=fingerprint, map_pos=0, rect=rect,
                    exact=['authored pane geometry', 'In endpoint', 'window source texture and swizzle',
                           'saved terrain model, rotation and elevation', 'acre separator coordinates'],
                    preview=['single-quad frame blend without full window and noise passes', 'terrain palette and tile-wide water',
                             'solid acre separators'], missing=['icons', 'live MapMini lifecycle'])
    if coast is None:
        coverage['missing'].append('authored shoreline')
    else:
        coverage['geography'] = coast
        coverage['exact'].extend(('saved exterior placement and authored solid shoreline triangles',
                                  'standard path footprints and rotation'))
        coverage['preview'].append('mean authored path albedo')
        coverage['preview'].extend(('flat shoreline, ocean and channel colors',
                                    'three-tile terrain join at the measured inward grass seam'))
        coverage['missing'].extend(('translucent shoreline materials', 'stock terrain compositor'))
    (output / 'minimap-coverage.json').write_text(json.dumps(coverage, indent=2) + '\n', encoding='utf-8')
    texture = Texture(atlas.width, atlas.height, atlas.tobytes(), clamp=True)
    return replace(scene, textures=(*scene.textures, texture),
                   sprites=(*scene.sprites, sprite) if show else scene.sprites), coverage


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--device-save', type=Path, required=True)
    parser.add_argument('--romfs', type=Path, required=True)
    parser.add_argument('--untiler', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--geography', action='store_true', help='Rasterize the copied save’s authored exterior shore')
    args = parser.parse_args()
    # An offscreen triangle satisfies the snapshot world-scene contract for the UI-only fixture.
    triangle = Mesh(((2, 2, 0), (3, 2, 0), (2, 3, 0)), (0, 1, 2))
    scene = Scene(1067, 600, PROJECTION, (triangle,), (Instance(0, WHITE, IDENTITY),))
    scene, coverage = add_minimap_sprite(scene, args.device_save, args.romfs, args.untiler,
                                         args.output, show=True, geography=args.geography)
    write_snapshot(args.output / 'minimap.nxs', scene)
    print(json.dumps(coverage))


if __name__ == '__main__':
    main()
