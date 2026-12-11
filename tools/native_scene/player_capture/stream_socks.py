"""Load the resident's skinned leg section with the currently equipped sock albedo."""
from dataclasses import replace
from hashlib import file_digest, sha256

from ..albedo import load_albedo
from ..terrain_material.ground import linear_to_srgb, srgb_to_linear
from .body import write_resident_section
from .face import authored_skin_channels
from .item_asset import item_asset_name
from .skin_base import bake_skin_base


def sock_albedo(bare, garment):
    from PIL import Image

    size = garment.width, garment.height
    base = Image.frombytes('RGBA', (bare.width, bare.height), bare.rgba).resize(size, Image.Resampling.BILINEAR)
    skin = base.tobytes()
    linear = tuple(srgb_to_linear(value / 255) for value in range(256))
    pixels = bytearray(garment.rgba)
    for offset in range(0, len(pixels), 4):
        coverage = pixels[offset + 3] / 255
        for channel in range(offset, offset + 3):
            value = linear[pixels[channel]] * coverage + linear[skin[channel]] * (1 - coverage)
            pixels[channel] = round(255 * linear_to_srgb(value))
        pixels[offset + 3] = 255
    return replace(garment, rgba=bytes(pixels))


def decode(romfs, untiler, cache, selectors):
    if not 0 <= selectors <= 0xffffff:
        raise ValueError('invalid resident sock selector')
    item, skin = selectors & 0xffff, selectors >> 16
    directory = romfs / 'Model'
    body = directory / 'PlayerBody.Nin_NX_NVN.zs'
    presets = romfs / 'Bcsv/CharaMakeSkinColorParam.bcsv'
    resource = item_asset_name(romfs, item) if item else ''
    if resource and not resource.startswith('SocksTex'):
        raise ValueError('equipped item does not resolve to an authored sock archive')
    archive = directory / f'{resource}.Nin_NX_NVN.zs' if resource else None
    key = sha256(b'ACNH resident socks v1\0' + selectors.to_bytes(4, 'little'))
    for source in (body, presets, archive) if archive else (body, presets):
        with source.open('rb') as stream:
            key.update(file_digest(stream, 'sha256').digest())
    cache.mkdir(parents=True, exist_ok=True)
    path = cache / (key.hexdigest() + '.nxs')
    if path.is_file():
        print(f'live socks disk hit item={item} archive={resource or "PlayerBody"}', flush=True)
        return path

    channels = authored_skin_channels(romfs, skin)
    bare = bake_skin_base(load_albedo(body, 'mSocks_AlbOry', untiler), (channels[8], channels[7], channels[6], 1))
    texture = sock_albedo(bare, load_albedo(archive, 'mSocks_Alb', untiler)) if archive else bare
    write_resident_section(path, body, 'mSocks', texture)
    print(f'live socks decoded item={item} archive={resource or "PlayerBody"}', flush=True)
    return path
