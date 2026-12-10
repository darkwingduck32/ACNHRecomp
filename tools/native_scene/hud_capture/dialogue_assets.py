"""Build a font and panel atlas for the native dialogue overlay."""
from dataclasses import replace

from ..snapshot import Texture


def add_dialogue_catalog(scene, output):
    from PIL import Image, ImageDraw, ImageFont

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

    def numbers(values):
        return '{' + ', '.join(float(value).hex() + 'f' for value in values) + '}'

    def uv(left, top, right, bottom):
        return numbers((left / width, top / height, right / width, bottom / height))

    alphabet = (*range(32, 127), *range(160, 256), *range(0x100, 0x180),
                0x2010, 0x2011, 0x2013, 0x2014, 0x2018, 0x2019, 0x201c, 0x201d, 0x2026)
    rows = []
    for index, code in enumerate(alphabet):
        char = chr(code)
        left, top, right, bottom = font.getbbox(char, anchor='ls')
        x, y = (index % 28) * 36 + 2, (index // 28) * 44 + 195
        advance = font.getlength(char)
        if right - left > 32 or bottom - top > 40 or y + bottom - top + 1 >= height:
            raise ValueError('dialogue glyph does not fit its atlas cell')
        if left < right and top < bottom:
            draw.text((x - left, y - top), char, font=font, fill='white', anchor='ls')
        rows.append(f'    {{{code}, {uv(x, y, x + right - left, y + bottom - top)}, '
                    f'{numbers((left, top, right - left, bottom - top, advance))}}},')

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
