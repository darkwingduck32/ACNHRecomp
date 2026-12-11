"""Compose the evaluated plaza, bridge and incline layer of the island minimap."""
from math import isfinite
from struct import Struct, unpack_from

from .decoration import _materials
from .layout import _layout, _layout_blocks, _sarc_member
from .minimap_atlas import _tinted_picture
from .minimap_icons import _icon
from .text import _resource_slots


# Nonzero Structure values from minimap_infrastructure.h.
ARTWORK = {
    1: ('LMapIconOpenSpaceS', 'P_pict_00'),
    2: ('LMapIconSlopeS', 'P_Icon_00'),
    3: ('LMapIconSlopeS', 'P_IconFrame_00'),
    4: ('LMapIconBridgeS', 'P_Icon_00'),
    5: ('LMapIconBridgeS', 'P_IconFrame_00'),
}
DECORATION = Struct('<I9f')
LAYER_SIZE = 41 * DECORATION.size


def decode_layer(data):
    if len(data) not in (0, LAYER_SIZE):
        raise ValueError('invalid live minimap infrastructure size')
    decorations = []
    for kind, w, h, x, y, a, b, c, d, opacity in DECORATION.iter_unpack(data):
        if kind == 0:
            continue
        if (kind not in ARTWORK or not all(map(isfinite, (w, h, x, y, a, b, c, d, opacity))) or
                not (1 <= w <= 96 and 1 <= h <= 96 and abs(x) < 200 and abs(y) < 170 and 0 < opacity <= 1) or
                max(map(abs, (a, b, c, d))) > 2 or abs(a*d - b*c) < 0.01):
            raise ValueError('invalid live minimap infrastructure placement')
        decorations.append((kind, w, h, x, y, a, b, c, d, opacity))
    return decorations


def archive_names(decorations):
    return {f'Layout/{ARTWORK[item[0]][0]}.Nin_NX_NVN.zs' for item in decorations}


def _bridge_cap(romfs, part, pane, untiler, scratch):
    layout, archive, base, size = _layout(romfs, part)
    txl = next((offset, length) for kind, offset, length in _layout_blocks(layout) if kind == b'txl1')
    textures = _resource_slots(layout, *txl)
    window, = (offset for kind, offset, length in _layout_blocks(layout)
               if kind == b'wnd1' and length == 140 and
               layout[offset+12:offset+36].partition(b'\0')[0] == pane.encode('ascii'))
    cap_left, cap_right, height_a, height_b = unpack_from('<4H', layout, window + 92)
    frames, mode, content, frame_table = unpack_from('<BB2xII', layout, window + 100)
    frame_entry, = unpack_from('<I', layout, window + 132)
    if (frames, mode, content, frame_table, frame_entry) != (1, 11, 112, 132, 136) or (
            cap_left != cap_right or height_a != height_b or not cap_left or not height_a):
        raise ValueError(f'unsupported map bridge caps for {pane}')
    material_id, flip = unpack_from('<HB', layout, window + 136)
    if flip != 0:
        raise ValueError(f'unsupported map bridge cap transform for {pane}')
    material = _materials(layout)[material_id]
    name = textures[unpack_from('<H', material, 44)[0]]
    offset, length = _sarc_member(archive, base, size, 'timg/__Combined.bntx')
    cap = _tinted_picture(archive[offset:offset + length], name, material, untiler, scratch)
    if cap.size != (cap_left, height_a):
        raise ValueError(f'map bridge artwork does not match its cap size for {pane}')
    return cap


def _bridge_span(cap, width, height):
    from PIL import Image, ImageOps

    # This window style mirrors the left cap across the span and extends its
    # inner column across the center. Keep the authored cap width as the span changes.
    scale = 4
    span_width, span_height = round(width * scale), round(height * scale)
    cap_width = min(cap.width * scale, span_width // 2)
    end = cap.resize((cap_width, span_height), Image.Resampling.BILINEAR)
    middle = end.crop((end.width - 1, 0, end.width, span_height))
    span = middle.resize((span_width, span_height))
    span.paste(end, (0, 0))
    span.paste(ImageOps.mirror(end), (span_width - cap_width, 0))
    return span


def draw_layer(extent, decorations, romfs, untiler, scratch):
    from PIL import Image

    art = {}
    layer = Image.new('RGBA', extent)
    for kind, width, height, x, y, a, b, c, d, opacity in decorations:
        bridge = kind in (4, 5)
        if kind not in art:
            read = _bridge_cap if bridge else _icon
            art[kind] = read(romfs, *ARTWORK[kind], untiler, scratch)
        picture = _bridge_span(art[kind], width, height) if bridge else art[kind]
        center_x, center_y = extent[0] / 2 + x, extent[1] / 2 - y
        determinant = a*d - b*c
        # Pillow maps destination pixels back to the authored picture. The game's Y axis points up.
        sx, sy = picture.width / width / determinant, picture.height / height / determinant
        ax, bx, ay, by = sx*d, sx*b, sy*c, sy*a
        matrix = (ax, bx, picture.width / 2 - ax*center_x - bx*center_y,
                  ay, by, picture.height / 2 - ay*center_x - by*center_y)
        overlay = picture.transform(extent, Image.Transform.AFFINE, matrix, Image.Resampling.BILINEAR)
        if opacity != 1:
            overlay.putalpha(overlay.getchannel('A').point(lambda value: round(value * opacity)))
        layer.alpha_composite(overlay)
    return layer
