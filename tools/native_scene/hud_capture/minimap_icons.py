"""Build the shared minimap icon texture from the authored layout parts."""
from hashlib import file_digest, sha256
from struct import unpack_from

from .decoration import _materials
from .layout import _layout, _layout_blocks, _sarc_member
from .minimap_atlas import FULL, IDENTITY, PROJECTION, WHITE, _tinted_picture
from .text import _resource_slots
from ..snapshot import Instance, Mesh, Scene, Sprite, Texture, write_snapshot


# Wire order shared with the live minimap observer.
PARTS = (
    ('LMapIconPlayerS', 'P_Player_00'),
    ('LMapIconInfoTentS', 'P_Icon_00'),
    ('LMapIconOfficeS', 'P_Icon_00'),
    ('LMapIconAirportS', 'P_Icon_00'),
    ('LMapIconMuseumS', 'P_Icon_00'),
    ('LMapIconMarketS', 'P_Icon_00'),
    ('LMapIconCampS', 'P_Icon_00'),
    ('LMapIconTailorS', 'P_Icon_00'),
    ('LMapIconHotelS', 'P_Icon_00'),
    ('LMapIconNPCHouseS', 'P_Icon_00'),
    ('LMapIconPlayerHouseS', 'P_Icon_00'),
)


def _icon(romfs, part, pane, untiler, cache):
    from PIL import Image, ImageChops

    layout, archive, base, size = _layout(romfs, part)
    txl = next((offset, length) for kind, offset, length in _layout_blocks(layout) if kind == b'txl1')
    slots = _resource_slots(layout, *txl)
    picture, = (offset for kind, offset, length in _layout_blocks(layout)
                if kind == b'pic1' and length == 136 and
                layout[offset+12:offset+36].partition(b'\0')[0] == pane.encode('ascii'))
    material_id, uv_count = unpack_from('<HB', layout, picture + 100)
    upper, right, lower, bottom_right = (layout[picture + 84 + i*4:picture + 88 + i*4] for i in range(4))
    if (uv_count != 1 or unpack_from('<8f', layout, picture + 104) != (0, 0, 1, 0, 0, 1, 1, 1) or
            upper != right or lower != bottom_right):
        raise ValueError(f'unsupported minimap icon picture {part}')
    material = _materials(layout)[material_id]
    texture = slots[unpack_from('<H', material, 44)[0]]
    offset, length = _sarc_member(archive, base, size, 'timg/__Combined.bntx')
    image = _tinted_picture(archive[offset:offset + length], texture, material, untiler, cache)
    if image.size != unpack_from('<2f', layout, picture + 76):
        raise ValueError(f'authored minimap icon size differs from its picture in {part}')
    if upper != b'\xff' * 4 or lower != upper:
        rows = b''.join(bytes(round(a + (b - a) * (y + 0.5) / image.height) for a, b in zip(upper, lower))
                        for y in range(image.height))
        gradient = Image.frombytes('RGBA', (1, image.height), rows).resize(image.size)
        image = ImageChops.multiply(image, gradient)
    return image


def render(romfs, untiler, cache):
    from PIL import Image

    digest = sha256(b'ACNH minimap icon atlas v1\0')
    for part, pane in PARTS:
        digest.update(pane.encode('ascii') + b'\0')
        with (romfs / 'Layout' / (part + '.Nin_NX_NVN.zs')).open('rb') as source:
            digest.update(file_digest(source, 'sha256').digest())
    cache.mkdir(parents=True, exist_ok=True)
    path = cache / ('map-icons-' + digest.hexdigest() + '.nxs')
    if path.is_file():
        print('live minimap icons disk hit', flush=True)
        return path

    icons = [_icon(romfs, part, pane, untiler, cache) for part, pane in PARTS]
    column_count = 4
    stride_x = 2 + max(icon.width for icon in icons)
    stride_y = 2 + max(icon.height for icon in icons)
    width = stride_x * column_count
    height = stride_y * ((len(icons) + column_count - 1) // column_count)
    sheet = Image.new('RGBA', (width, height))
    sprites = []
    for index, icon in enumerate(icons):
        row, column = divmod(index, column_count)
        x, y = column * stride_x + 1, row * stride_y + 1
        sheet.paste(icon, (x, y))
        # Replicate the edge pixels into the gutter for filtered sampling.
        for start, box in (((x - 1, y), (0, 0, 1, icon.height)),
                           ((x + icon.width, y), (icon.width - 1, 0, icon.width, icon.height)),
                           ((x, y - 1), (0, 0, icon.width, 1)),
                           ((x, y + icon.height), (0, icon.height - 1, icon.width, icon.height))):
            sheet.paste(icon.crop(box), start)
        uv = (x / width, y / height, (x + icon.width) / width, (y + icon.height) / height)
        sprites.append(Sprite(0, FULL, uv, WHITE))
    texture = Texture(width, height, sheet.tobytes(), clamp=True)
    triangle = Mesh(((2, 2, 0), (3, 2, 0), (2, 3, 0)), (0, 1, 2))
    scene = Scene(1, 1, PROJECTION, (triangle,), (Instance(0, WHITE, IDENTITY[:12]),), (texture,), sprites=tuple(sprites))
    write_snapshot(path, scene)
    print('live minimap icons decoded', flush=True)
    return path
