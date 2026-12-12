"""Build a font and panel atlas for the native dialogue overlay."""
from dataclasses import replace
from hashlib import sha256
from io import BytesIO
from struct import unpack_from

from tools.maxwell.containers import read_file
from ..snapshot import Texture
from .layout import _sarc_member


ALPHABET = (*range(32, 127), *range(160, 256), *range(0x100, 0x180),
            0x2010, 0x2011, 0x2013, 0x2014, 0x2018, 0x2019, 0x201c, 0x201d, 0x2026)


def _numbers(values):
    return '{' + ', '.join(float(value).hex() + 'f' for value in values) + '}'


def _dialogue_font(romfs):
    data = read_file(str(romfs / 'Font/ScalableFont.sarc.zs'))
    start, size = _sarc_member(data, 0, len(data), 'nintendoP_RodinNTLG-EB_003_Park.bfotf')
    magic, length = unpack_from('<II', data, start)
    key = magic ^ 0x18029a7f
    length = int.from_bytes((length ^ key).to_bytes(4, 'little'), 'big')
    if not 12 <= length <= size - 8 or size % 4 or size - 8 - length > 3:
        raise ValueError('invalid wrapped dialogue font')
    clear = bytearray()
    for offset in range(start + 8, start + size, 4):
        clear += (unpack_from('<I', data, offset)[0] ^ key).to_bytes(4, 'little')
    return clear[:length]


def _runtime_catalog(scene, output, romfs):
    from PIL import Image, ImageFont

    extent = 1024
    font = ImageFont.truetype(BytesIO(_dialogue_font(romfs)), 36, layout_engine=ImageFont.Layout.BASIC)
    slot = len(scene.textures)

    def uv(x, y, width, height):
        return _numbers((x / extent, y / extent, (x + width) / extent, (y + height) / extent))

    rows, cells = [], []
    for index, code in enumerate(ALPHABET):
        char = chr(code)
        mask, (left, top) = font.getmask2(char, 'L', anchor='ls')
        bounds = Image.frombytes('L', mask.size, bytes(mask)).getbbox() if all(mask.size) else None
        width = height = 0
        if bounds:
            x0, y0, x1, y1 = bounds
            left, top = left + x0, top + y0
            width, height = x1 - x0, y1 - y0
        x, y = (index % 24) * 42 + 2, (index // 24) * 46 + 350
        if width > 40 or height > 45 or y + height >= extent:
            raise ValueError('authored dialogue glyph does not fit its atlas cell')
        rows.append(f'    {{{code}, {uv(x, y, width, height)}, '
                    f'{_numbers((left, top, width, height, font.getlength(char)))}}},')
        if width and height:
            cells.append(f'{code} {x} {y} {width} {height}')

    header = (
        '#define NX_RUNTIME_DIALOGUE_ATLAS 1',
        f'inline constexpr uint32_t atlas_texture = {slot};',
        'inline constexpr Rect panel_pixels{173, 407, 1107, 687};',
        f'inline constexpr Rect panel_uv{uv(945, 2, 1, 1)};',
        f'inline constexpr Rect dialogue_panel_uv{uv(0, 0, 934, 280)};',
        f'inline constexpr Rect speaker_uv{uv(0, 282, 176, 54)};',
        'inline constexpr Rect prompt_pixels{618, 639, 662, 683};',
        f'inline constexpr Rect prompt_uv{uv(178, 282, 44, 44)};',
        f'inline constexpr std::array<Glyph, {len(rows)}> glyphs{{{{',
        *rows, '}};', '',
    )
    payload = (f'{slot}\n' + '\n'.join(cells) + '\n').encode('ascii')
    digest = sha256(payload).digest()
    (output / 'live-dialogue-atlas.txt').write_bytes(payload)
    (output / 'live_dialogue_catalog.h').write_text('\n'.join(header), encoding='ascii')
    return replace(scene, textures=(*scene.textures, Texture(1, 1, digest[:4]))), dict(
        texture=slot, glyph_count=len(rows), runtime=True, atlas_sha256=digest.hex())


def add_dialogue_catalog(scene, output, romfs=None, *, runtime=False):
    if runtime:
        return _runtime_catalog(scene, output, romfs)

    from PIL import Image, ImageDraw, ImageFont

    (output / 'live-dialogue-atlas.txt').unlink(missing_ok=True)

    width, height = 1024, 768
    panel_width, panel_height = 840, 178
    atlas = Image.new('RGBA', (width, height))
    draw = ImageDraw.Draw(atlas)
    font = ImageFont.load_default(size=25)
    key = ImageFont.load_default(size=15)
    draw.rounded_rectangle((0, 0, panel_width - 1, panel_height - 1), radius=12,
                           fill=(19, 27, 32, 249), outline='#576970', width=2)
    draw.line((26, 47, panel_width - 27, 47), fill='#52626a', width=1)
    prompt_x, prompt_y, prompt_w, prompt_h = 850, 10, 163, 28
    draw.rounded_rectangle((prompt_x, prompt_y, prompt_x + prompt_w - 1, prompt_y + prompt_h - 1),
                           radius=6, fill='#2d4149')
    draw.text((prompt_x + prompt_w / 2, prompt_y + prompt_h / 2), 'Space  Continue',
              font=key, fill='#f0f5f6', anchor='mm')

    def uv(left, top, right, bottom):
        return _numbers((left / width, top / height, right / width, bottom / height))

    rows = []
    for index, code in enumerate(ALPHABET):
        char = chr(code)
        left, top, right, bottom = font.getbbox(char, anchor='ls')
        x, y = (index % 28) * 36 + 2, (index // 28) * 44 + 195
        advance = font.getlength(char)
        if right - left > 32 or bottom - top > 40 or y + bottom - top + 1 >= height:
            raise ValueError('dialogue glyph does not fit its atlas cell')
        if left < right and top < bottom:
            draw.text((x - left, y - top), char, font=font, fill='white', anchor='ls')
        rows.append(f'    {{{code}, {uv(x, y, x + right - left, y + bottom - top)}, '
                    f'{_numbers((left, top, right - left, bottom - top, advance))}}},')

    slot = len(scene.textures)
    header = (
        f'inline constexpr uint32_t atlas_texture = {slot};',
        f'inline constexpr Rect panel_pixels{{220, 508, {220 + panel_width}, {508 + panel_height}}};',
        f'inline constexpr Rect panel_uv{uv(0, 0, panel_width, panel_height)};',
        f'inline constexpr Rect prompt_pixels{{870, 520, {870 + prompt_w}, {520 + prompt_h}}};',
        f'inline constexpr Rect prompt_uv{uv(prompt_x, prompt_y, prompt_x + prompt_w, prompt_y + prompt_h)};',
        f'inline constexpr std::array<Glyph, {len(rows)}> glyphs{{{{',
        *rows, '}};', '',
    )
    (output / 'live_dialogue_catalog.h').write_text('\n'.join(header), encoding='ascii')
    return replace(scene, textures=(*scene.textures, Texture(width, height, atlas.tobytes()))), dict(
        texture=slot, glyph_count=len(rows))
