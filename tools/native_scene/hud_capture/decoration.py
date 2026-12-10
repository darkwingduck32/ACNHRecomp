"""Read local clock pictures and window cap masks from the authored layout."""
from pathlib import Path
from struct import unpack_from

from tools.maxwell.bntx import parse_bntx

from ..tree_capture.canopy import _untile_base
from .layout import _layout, _layout_blocks, _sarc_member
from .text import _resource_slots


MASKS = {'colon': ('ClockColon^s', 20, 20), 'line': ('ClockLineCorner^s', 6, 7),
         'week': ('ClockWeekBase^s', 46, 69)}


def _materials(layout):
    start, length = next((start, length) for kind, start, length in _layout_blocks(layout) if kind == b'mat1')
    count, = unpack_from('<H', layout, start + 8)
    if not 0 < count <= 64 or 12 + 4 * count > length:
        raise ValueError('unsupported clock picture material table')
    offsets = unpack_from(f'<{count}I', layout, start + 12)
    if offsets[0] < 12 + 4 * count or tuple(sorted(set(offsets))) != offsets or offsets[-1] >= length:
        raise ValueError('invalid clock picture material offsets')
    return tuple(layout[start + a:start + b] for a, b in zip(offsets, (*offsets[1:], length)))


def _bindings(layout):
    txl = next((start, length) for kind, start, length in _layout_blocks(layout) if kind == b'txl1')
    textures = _resource_slots(layout, *txl)
    materials = _materials(layout)
    expected = {'P_Colon_00': 'colon', 'P_Colon_01': 'colon',
                'W_Line_00': 'line', 'W_WeekBase_00_USenEUen': 'week'}
    actual = {}
    for kind, start, length in _layout_blocks(layout):
        if kind not in (b'pic1', b'wnd1'):
            continue
        name = layout[start+12:start+36].partition(b'\0')[0].decode('ascii')
        if name not in expected:
            continue
        key = expected[name]
        texture, width, height = MASKS[key]
        if kind == b'pic1':
            if length != 136 or layout[start+84:start+100] != bytes([255] * 16):
                raise ValueError('unsupported clock colon color or coordinates')
            material, count = unpack_from('<HB', layout, start + 100)
            if count != 1 or unpack_from('<8f', layout, start + 104) != (0, 0, 1, 0, 0, 1, 1, 1):
                raise ValueError('unsupported clock colon texture coordinates')
        else:
            if length != 140 or unpack_from('<4H', layout, start + 92) != (width, width, height, height):
                raise ValueError('unsupported clock window cap geometry')
            frame_count, mode = unpack_from('<2B', layout, start + 100)
            content_offset, frames_offset = unpack_from('<II', layout, start + 104)
            frame_offset, = unpack_from('<I', layout, start + 132)
            if (frame_count, mode, content_offset, frames_offset, frame_offset) != (1, 11, 112, 132, 136):
                raise ValueError('unsupported clock window cap mode')
            material, = unpack_from('<H', layout, start + 136)
        if material >= len(materials):
            raise ValueError('invalid clock picture material index')
        data = materials[material]
        # The selected materials list the shape mask as their first texture reference.
        if len(data) < 48 or unpack_from('<H', data, 44)[0] != textures.index(texture):
            raise ValueError('unexpected clock picture mask binding')
        if key == 'colon':
            sx = 1.7000000476837158
            rotation = 90 if name.endswith('01') else 0
            if len(data) != 92 or unpack_from('<5f', data, 48) != (0, 0, rotation, sx, sx):
                raise ValueError('unexpected clock colon texture transform')
        actual[name] = key
    if actual != expected:
        raise ValueError('missing clock decoration panes')
    return actual


def read_clock_masks(romfs: Path, untiler: Path):
    """Return the authored alpha masks for both colon dots and the two window caps."""
    layout, blob, arc, size = _layout(romfs, 'LClock')
    _bindings(layout)
    offset, length = _sarc_member(blob, arc, size, 'timg/__Combined.bntx')
    combined = bytes(blob[offset:offset + length])
    table, = unpack_from('<Q', combined, 0x28)
    by_name = {name: (key, width, height) for key, (name, width, height) in MASKS.items()}
    found = {}
    for index, texture in enumerate(parse_bntx(combined)):
        if texture.name not in by_name:
            continue
        key, width, height = by_name[texture.name]
        info, = unpack_from('<Q', combined, table + 8 * index)
        if (key in found or (texture.format, texture.width, texture.height, texture.levels) != (0x1D01, width, height, 1)
                or combined[info+0x58:info+0x5c] != b'\x01\x01\x01\x02'):
            raise ValueError('unsupported clock alpha mask format or channel layout')
        found[key] = _untile_base(texture, untiler)
    if found.keys() != MASKS.keys():
        raise ValueError('missing clock alpha textures')
    return found


def colon_mask(pixels, *, rotated=False):
    from PIL import Image

    # The material scales UV by 1.7 about its center and turns the second dot ninety degrees.
    # Resampling to twice the source resolution retains fractional coverage of the small dot.
    scale = 1.7000000476837158 / 2
    cx, cy = pixels.width / 2, pixels.height / 2
    matrix = (0, scale, cx - scale*pixels.height, -scale, 0, cy + scale*pixels.width) if rotated else (
        scale, 0, cx - scale*pixels.width, 0, scale, cy - scale*pixels.height)
    return pixels.transform((2*pixels.width, 2*pixels.height), Image.Transform.AFFINE, matrix, Image.Resampling.BILINEAR)
