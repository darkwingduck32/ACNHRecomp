"""Reserve the live Island Designer artwork slot or build the legacy picker."""
from dataclasses import replace

from ..snapshot import Texture


OPTIONS = (
    ('Grass', '#6b9658'), ('Dirt', '#bc8d55'), ('Stone', '#91a0a3'),
    ('Brick', '#c57559'), ('Dark dirt', '#775742'), ('Arched tile', '#b4a2a0'),
    ('Sand', '#dcca91'), ('Terra-cotta', '#b98265'), ('Wood', '#a88969'),
    ('Custom design', '#9990bd'), ('Waterscaping', '#71acc8'), ('Cliff construction', '#bd9a63'),
)


def add_nook_phone(scene, output):
    slot = len(scene.textures)
    (output / 'live-nook-phone-atlas-slot.txt').write_text(f'{slot}\n', encoding='ascii')
    (output / 'live_nook_phone_catalog.h').write_text(f'inline constexpr uint32_t atlas_texture = {slot};\n',
                                                       encoding='ascii')
    return replace(scene, textures=(*scene.textures, Texture(1, 1, b'NPH1'))), dict(texture=slot)


def add_reaction_wheel(scene, output):
    slot = len(scene.textures)
    (output / 'live-reaction-wheel-atlas-slot.txt').write_text(f'{slot}\n', encoding='ascii')
    (output / 'live_reaction_wheel_catalog.h').write_text(f'inline constexpr uint32_t atlas_texture = {slot};\n',
                                                        encoding='ascii')
    return replace(scene, textures=(*scene.textures, Texture(1, 1, b'RCW1'))), dict(texture=slot)


def add_reaction_list(scene, output):
    slot = len(scene.textures)
    (output / 'live-reaction-list-atlas-slot.txt').write_text(f'{slot}\n', encoding='ascii')
    (output / 'live_reaction_list_catalog.h').write_text(f'inline constexpr uint32_t atlas_texture = {slot};\n',
                                                        encoding='ascii')
    return replace(scene, textures=(*scene.textures, Texture(1, 1, b'RCL1'))), dict(texture=slot)


def add_road_picker(scene, output, *, runtime=False):
    slot = len(scene.textures)
    manifest = output / 'live-road-picker-atlas-slot.txt'
    if runtime:
        manifest.write_text(f'{slot}\n', encoding='ascii')
        (output / 'live_road_picker_catalog.h').write_text(
            f'#define NX_RUNTIME_ROAD_PICKER 1\ninline constexpr uint32_t atlas_texture = {slot};\n', encoding='ascii')
        return replace(scene, textures=(*scene.textures, Texture(1, 1, b'RPK2'))), dict(
            texture=slot, option_count=len(OPTIONS), runtime=True)
    manifest.unlink(missing_ok=True)

    from PIL import Image, ImageDraw, ImageFont

    atlas = Image.new('RGBA', (1152, 496))
    draw = ImageDraw.Draw(atlas)
    title = ImageFont.load_default(size=25)
    label = ImageFont.load_default(size=15)
    small = ImageFont.load_default(size=12)
    panel = (0, 0, 592, 266)
    draw.rounded_rectangle((0, 0, 591, 265), radius=16, fill=(18, 27, 33, 245), outline='#50636b', width=2)
    draw.text((20, 14), 'Island Designer', font=title, fill='#f0f4f5')
    draw.text((21, 238), 'Arrows  Move     Space  Select     Shift  Close', font=small, fill='#c4d0d5')
    screen_x, screen_y = 28, 36

    def coordinates(box, width, height):
        return '{' + ', '.join(float(v / [width, height][i % 2]).hex() + 'f' for i, v in enumerate(box)) + '}'

    def target(box):
        return coordinates(tuple(v + [screen_x, screen_y][i % 2] for i, v in enumerate(box)), 1280, 720)

    rows = []
    for i, (name, swatch) in enumerate(OPTIONS):
        standard = i < 10
        width, height = (104, 46) if standard else (272, 46)
        left = 20 + (i % 5) * 112 if standard else 20 + (i - 10) * 280
        top = 60 + (i // 5) * 54 if standard else 178
        textures = []
        for state, (background, border, ink) in enumerate((
            ('#29383e', '#52666e', '#e6edf0'), ('#184345', '#8ae3c9', '#ffffff'),
            ('#222c31', '#3d4b50', '#a1afb4'), ('#2b3e42', '#8ae3c9', '#c4d0d5'),
        )):
            x = 600 + (i % 5) * 108 if standard else (i - 10) * 276
            y = (state * 2 + i // 5) * 50 if standard else 274 + state * 50
            draw.rounded_rectangle((x, y, x + width - 1, y + height - 1), radius=6,
                                   fill=background, outline=border, width=2)
            if state < 2:
                draw.rectangle((x + 12, y + 7, x + width - 13, y + 10), fill=swatch)
                draw.text((x + width // 2, y + 26), name, font=label, fill=ink, anchor='mm')
            else:
                draw.text((x + width // 2, y + 16), name, font=label, fill=ink, anchor='mm')
                draw.text((x + width // 2, y + 33), 'Locked', font=small, fill=ink, anchor='mm')
            textures.append(coordinates((x, y, x + width, y + height), *atlas.size))
        rows.append('    {' + target((left, top, left + width, top + height)) + ', {{' + ', '.join(textures) + '}}},')

    header = '\n'.join((
        f'inline constexpr uint32_t atlas_texture = {slot};',
        f'inline constexpr Panel panel{{{target(panel)}, {coordinates(panel, *atlas.size)}}};',
        f'inline constexpr std::array<Option, {len(OPTIONS)}> options{{{{', *rows, '}};', '',
    ))
    (output / 'live_road_picker_catalog.h').write_text(header, encoding='ascii')
    texture = Texture(*atlas.size, atlas.tobytes())
    return replace(scene, textures=(*scene.textures, texture)), dict(texture=slot, option_count=len(OPTIONS))
