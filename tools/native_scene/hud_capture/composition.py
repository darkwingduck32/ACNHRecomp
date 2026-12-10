"""Compose the stable US English clock from the solved pane and text inputs."""
from dataclasses import replace

from ..snapshot import Sprite
from .clock import select_clock
from .decoration import _materials
from .glyph_boxes import glyph_boxes
from .layout import _layout
from .solved import solved_panes, solved_text
from .text import read_clock_text


TEXT_ROLES = ('T_Hour_00', 'T_Minute_00', 'T_AmpmEnd_00', 'T_MonthBefore_00', 'T_DayAfter_00', 'T_Week_00')
DESIGN_WIDTH, DESIGN_HEIGHT = 1920, 1080


def clock_tint(romfs):
    layout, *_ = _layout(romfs, 'LClock')
    material, = (data for data in _materials(layout) if data[:28].partition(b'\0')[0] == b'P_CaptureMain_00')
    if len(material) != 84 or material[40:44] != bytes((250, 255, 230, 255)):
        raise ValueError('unexpected main clock composite tint')
    return tuple(channel / 255 for channel in material[40:44])


def _literal_clock(atlas, value):
    return (str(value.hour % 12 or 12), f'{value.minute:02}', atlas.labels.meridiem[value.hour // 12],
            atlas.labels.months[value.month - 1], str(value.day), atlas.labels.weekdays[value.weekday()])


def _screen_sprite(texture, tint, rect, uv):
    x0, y0, x1, y1 = rect
    left, top = .5 + x0 / DESIGN_WIDTH, .5 - y0 / DESIGN_HEIGHT
    right, bottom = .5 + x1 / DESIGN_WIDTH, .5 - y1 / DESIGN_HEIGHT
    x0, y0, x1, y1 = max(0, left), max(0, top), min(1, right), min(1, bottom)
    if x0 >= x1 or y0 >= y1:
        return None
    u0, v0, u1, v1 = uv
    du, dv = (u1-u0) / (right-left), (v1-v0) / (bottom-top)
    clipped_uv = (u0 + (x0-left)*du, v0 + (y0-top)*dv,
                  u1 - (right-x1)*du, v1 - (bottom-y1)*dv)
    return Sprite(texture, (x0, y0, x1, y1), clipped_uv, tint)


def _rect(pane):
    tl, tr, br, bl = pane.corners()
    if (tl[0], tl[1], br[0], br[1]) != (bl[0], tr[1], tr[0], bl[1]) or not (tl[0] < br[0] and tl[1] > br[1]):
        raise ValueError('clock native screen pass requires an axis-aligned box')
    return *tl, *br


def _glyph_rects(value, atlas, style, matrix, run):
    if (matrix[0:3], matrix[4:7]) != ((1, 0, 0), (0, -1, 0)):
        raise ValueError('unsupported solved clock glyph basis')
    glyphs = atlas.glyphs[style.composite_font]
    size_x, size_y = run.font_size
    scale = size_x / (96 if style.composite_font == 'SystemL_00.fcpx' else 48)
    if run.text != value or not 0 < scale <= 2 or abs(size_y - size_x * 31 / 24) >= .001:
        raise ValueError('unsupported clock glyph cell size')
    for character, (box_width, box_height, x, y) in zip(value, run.local_boxes, strict=True):
        glyph = glyphs[character]
        width, height = min(box_width, glyph.size[0] * scale), min(box_height, glyph.size[1] * scale)
        left = matrix[3] + x + (box_width - width) / 2
        bottom = matrix[7] - y - box_height + min(max(box_height - height, 0), 2 * scale)
        yield (left, bottom + height, left + width, bottom), glyph.uv


def solved_clock_sprites(capture, atlas, styles, tint, texture):
    state = select_clock(capture)
    part, panes = solved_panes(capture)
    plate, shadow = panes['P_CaptureMain_00'], panes['P_CaptureShadow_00']
    if not state.requested and not plate.effective_alpha and not shadow.effective_alpha:
        return ()
    if (state.lifecycle, state.animation_state, state.requested, plate.effective_alpha) != (4, 3, True, 255) or state.time is None:
        raise ValueError('expected the stable outdoor clock with a published calendar')
    texts = solved_text(capture, part)
    runs = glyph_boxes(capture)
    expected = _literal_clock(atlas, state.time)
    if tuple(texts[role][0] for role in TEXT_ROLES) != expected:
        raise ValueError('solved clock text differs from the local US English calendar')
    if plate.size != (600, 300) or plate.matrix[0:3] != (1, 0, 0) or plate.matrix[4:7] != (0, 1, 0):
        raise ValueError('unsupported main clock composite placement')
    origin = plate.matrix[3], plate.matrix[7]
    sprites = []

    def draw(rect, uv):
        x0, y0, x1, y1 = rect
        x, y = origin
        sprite = _screen_sprite(texture, tint, (x+x0, y+y0, x+x1, y+y1), uv)
        if sprite is not None:
            sprites.append(sprite)

    for role in TEXT_ROLES[:-1]:
        text, matrix = texts[role]
        for rect, uv in _glyph_rects(text, atlas, styles[role], matrix, runs[role]):
            draw(rect, uv)
    for role, mask in (('P_Colon_00', 'colon'), ('P_Colon_01', 'colon_lower')):
        draw(_rect(panes[role]), atlas.masks[mask].uv)
    left, top, right, bottom = _rect(panes['W_Line_00'])
    cap, middle, end = map(atlas.masks.__getitem__, ('line', 'line_center', 'line_right'))
    cap_width, _ = cap.size
    draw((left, top, left+cap_width, bottom), cap.uv)
    draw((left+cap_width, top, right-cap_width, bottom), middle.uv)
    draw((right-cap_width, top, right, bottom), end.uv)
    day = expected[-1]
    badge = panes['P_WeekEnd_00']
    window = panes['W_WeekBase_00_USenEUen']
    if abs(atlas.week_widths[day] - window.size[0]) > 1 or badge.size[0] != window.size[0] or badge.size[1] != 60:
        raise ValueError('solved weekday width differs from its authored text and caps')
    draw(_rect(badge), atlas.masks[day].uv)
    return tuple(sprites)


def with_clock(scene, capture, atlas, romfs):
    styles = {style.pane.name: style for style in read_clock_text(romfs)}
    sprites = solved_clock_sprites(capture, atlas, styles, clock_tint(romfs), len(scene.textures))
    return replace(scene, textures=(*scene.textures, atlas.texture), sprites=(*scene.sprites, *sprites))
