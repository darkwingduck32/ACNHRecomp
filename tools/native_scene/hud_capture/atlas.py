"""Rasterize the copied game's verified US English clock glyphs into a local atlas."""
from dataclasses import dataclass
from io import BytesIO
from pathlib import Path

from tools.maxwell.containers import read_file

from ..snapshot import Texture
from .clock import _literal_messages
from .layout import _sarc_member
from .text import read_clock_fonts


SYSTEM_B = 'SystemB_00.fcpx'
SYSTEM_L = 'SystemL_00.fcpx'
SEURAT = 'nintendoP_Seurat-B.bfttf'
DIGITS = '0123456789'


@dataclass(frozen=True)
class ClockLabels:
    months: tuple[str, ...]
    weekdays: tuple[str, ...]
    meridiem: tuple[str, str]
    separator: str


@dataclass(frozen=True)
class Mask:
    size: tuple[int, int]
    uv: tuple[float, float, float, float]


@dataclass(frozen=True)
class ClockAtlas:
    texture: Texture
    labels: ClockLabels
    glyphs: dict[str, dict[str, Mask]]
    masks: dict[str, Mask]
    week_widths: dict[str, float]


def read_labels(romfs):
    months = tuple(f'{i:03}' for i in range(1, 13))
    weekdays = tuple(f'{i:03}' for i in range(1, 8))
    month_values = _literal_messages(romfs, 'String', 'STR_Month', months)
    weekdays_values = _literal_messages(romfs, 'String', 'STR_Week', weekdays)
    main = _literal_messages(romfs, 'LayoutMsg', 'MainScreen', ('0302', '0303', '0501'))
    return ClockLabels(tuple(month_values[key] for key in months), tuple(weekdays_values[key] for key in weekdays),
                       (main['0302'], main['0303']), main['0501'])


def _font_bytes(romfs, name):
    from tools.make_button_glyphs import bfttf_decode

    container = read_file(str(romfs / 'Font/ScalableFont.sarc.zs'))
    offset, length = _sarc_member(container, 0, len(container), name)
    return bfttf_decode(container[offset:offset+length])[0]


def _pack_glyphs(rasterized):
    from PIL import Image

    width = 512
    left, top, line_height = 1, 1, 0
    packed = []
    for font, character, pixels in rasterized:
        w, h = pixels.size
        if w + 2 > width:
            raise ValueError('clock glyph is too wide for the atlas')
        if left + w >= width:
            left, top, line_height = 1, top + line_height, 0
        packed.append((font, character, pixels, left, top))
        left += w + 2
        line_height = max(line_height, h + 2)
    height = 1 << max(1, top + line_height).bit_length()
    if height > 4096:
        raise ValueError('clock glyph atlas exceeds its texture budget')
    alpha = Image.new('L', (width, height))
    glyphs = {SYSTEM_B: {}, SYSTEM_L: {}}
    masks = {}
    for font, character, pixels, x, y in packed:
        w, h = pixels.size
        if w and h:
            alpha.paste(pixels, (x, y))
        uv = (x / width, y / height, (x + w) / width, (y + h) / height)
        if font is None:
            if character.endswith('_center'):
                uv = ((x + 1) / width, uv[1], (x + w - 1) / width, uv[3])
            masks[character] = Mask((w, h), uv)
        else:
            glyphs[font][character] = Mask((w, h), uv)
    image = Image.new('RGBA', alpha.size, (255, 255, 255, 0))
    image.putalpha(alpha)
    return Texture(width, height, image.tobytes(), clamp=True), glyphs, masks


def _weekday_mask(base, label, font):
    from PIL import Image, ImageChops, ImageOps

    scale, pixel_ratio = .75, 2
    advance = font.getlength(label) * scale
    width = advance + 46
    physical_width = round(width * pixel_ratio)
    height = 60 * pixel_ratio
    cap_width = base.width * pixel_ratio
    cap = base.resize((cap_width, base.height * pixel_ratio), Image.Resampling.BILINEAR)
    cap = cap.crop((0, (cap.height - height) // 2, cap.width, (cap.height + height) // 2))
    alpha = cap.crop((cap_width-1, 0, cap_width, height)).resize((physical_width, height))
    alpha.paste(cap, (0, 0))
    alpha.paste(ImageOps.mirror(cap), (physical_width - cap_width, 0))
    glyph, offset = font.getmask2(label, 'L', anchor='ls')
    pixels = Image.frombytes('L', glyph.size, bytes(glyph))
    pixels = pixels.resize(tuple(round(n * scale * pixel_ratio) for n in pixels.size), Image.Resampling.BILINEAR)
    ascent, descent = font.getmetrics()
    left = width / 2 + 2 - advance / 2 + offset[0] * scale
    top = 30 - 3 + ((ascent - descent) / 2 + offset[1]) * scale
    letters = Image.new('L', alpha.size)
    letters.paste(pixels, (round(left * pixel_ratio), round(top * pixel_ratio)))
    return width, ImageChops.multiply(alpha, ImageOps.invert(letters))


def build_clock_atlas(romfs: Path, untiler: Path):
    from fontTools.ttLib import TTFont
    from PIL import Image, ImageFont, ImageOps

    from .decoration import colon_mask, read_clock_masks

    labels = read_labels(romfs)
    repertoire = {
        SYSTEM_B: set(DIGITS).union(*labels.months, *labels.weekdays, *labels.meridiem),
        SYSTEM_L: set(DIGITS + labels.separator),
    }
    fonts = read_clock_fonts(romfs)
    if not all(fonts[slot].fallbacks[:2] == ('ParkExt.bfttf', SEURAT) for slot in repertoire):
        raise ValueError('unsupported clock font fallback order')

    source = _font_bytes(romfs, SEURAT)
    with TTFont(BytesIO(source)) as ttf:
        supported = ttf.getBestCmap()
    rasterized = []
    faces = {}
    for slot, characters in repertoire.items():
        size = fonts[slot].design_size
        if not size.is_integer() or any(ord(character) not in supported or not 32 <= ord(character) < 127
                                        for character in characters):
            raise ValueError('unsupported US English clock glyph or font size')
        font = ImageFont.truetype(BytesIO(source), int(size), layout_engine=ImageFont.Layout.BASIC)
        faces[slot] = font
        for character in sorted(characters):
            mask, _ = font.getmask2(character, 'L', anchor='ls')
            pixels = Image.frombytes('L', mask.size, bytes(mask))
            bounds = pixels.getbbox()
            if bounds is not None:
                pixels = pixels.crop(bounds)
            rasterized.append((slot, character, pixels))
    raw_masks = read_clock_masks(romfs, untiler)
    for name, rotated in (('colon', False), ('colon_lower', True)):
        rasterized.append((None, name, colon_mask(raw_masks['colon'], rotated=rotated)))
    line = raw_masks['line']
    rasterized.append((None, 'line', line))
    rasterized.append((None, 'line_right', ImageOps.mirror(line)))
    center = line.crop((line.width - 1, 0, line.width, line.height)).resize((4, line.height))
    rasterized.append((None, 'line_center', center))
    week_widths = {}
    for label in labels.weekdays:
        width, pixels = _weekday_mask(raw_masks['week'], label, faces[SYSTEM_B])
        week_widths[label] = width
        rasterized.append((None, label, pixels))
    texture, glyphs, masks = _pack_glyphs(rasterized)
    return ClockAtlas(texture, labels, glyphs, masks, week_widths)
