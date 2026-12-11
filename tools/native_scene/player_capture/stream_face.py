"""Decode the active resident expression from its evaluated texture bindings."""
from hashlib import file_digest, sha256
import re

from tools.maxwell.bntx import find_textures

from ..albedo import load_albedo
from ..snapshot import Texture
from .body import write_resident_section
from .cap import load_bc7_albedo
from .expression import _EYE, _MOUTH, _matching_textures
from .eye_base import authored_iris_rgb, bake_eye_texture
from .face import authored_skin_channels
from .face_variants import authored_pairs
from .mouth_base import bake_mouth_texture
from .skin_base import bake_skin_base


def decode_skin(romfs, untiler, cache, selector):
    if not 0 <= selector <= 0xff:
        raise ValueError('invalid resident skin selector')
    body = romfs / 'Model/PlayerBody.Nin_NX_NVN.zs'
    presets = romfs / 'Bcsv/CharaMakeSkinColorParam.bcsv'
    key = sha256(b'ACNH resident skin v1\0' + bytes((selector,)))
    for source in (body, presets):
        with source.open('rb') as stream:
            key.update(file_digest(stream, 'sha256').digest())
    cache.mkdir(parents=True, exist_ok=True)
    path = cache / (key.hexdigest() + '.nxs')
    if path.is_file():
        print(f'live resident skin disk hit selector={selector}', flush=True)
        return path
    channels = authored_skin_channels(romfs, selector)
    color = (channels[8], channels[7], channels[6], 1.0)
    texture = bake_skin_base(load_albedo(body, 'mSkin_Alb', untiler), color)
    write_resident_section(path, body, 'mSkin', texture)
    print(f'live resident skin decoded selector={selector}', flush=True)
    return path


def decode(romfs, untiler, cache, expression, selectors, albedo_digest, mix_digest):
    match = re.fullmatch(r'(mEye|mMouth)_([0-9]{1,2})', expression)
    if not match or not 0 <= selectors <= 0xffff or not albedo_digest or not mix_digest:
        raise ValueError('invalid evaluated facial expression')
    material, suffix = match.groups()
    eye = material == 'mEye'
    spec = _EYE if eye else _MOUTH
    albedo_name, mix_name = (f'{material}_{role}.{suffix}' for role in ('Alb', 'Mix'))
    model_dir = (romfs / 'Model').resolve()
    matches = tuple(archive for archive, _, _ in _matching_textures(model_dir, spec, albedo_name, albedo_digest)
                    if dict(authored_pairs(find_textures(str(archive)), material)).get(suffix)
                    == (albedo_digest, mix_digest))
    if not matches:
        raise ValueError('active face textures do not match an authored pair')
    archive = matches[0]
    body = model_dir / 'PlayerBody.Nin_NX_NVN.zs'
    skin = romfs / 'Bcsv/CharaMakeSkinColorParam.bcsv'
    iris = romfs / 'Bcsv/CharaMakeEyeColorParam.bcsv'
    key = sha256(b'ACNH resident expression v1\0' + repr((expression, selectors, albedo_digest, mix_digest)).encode())
    for path in (archive, body, skin, iris) if eye else (archive, body, skin):
        with path.open('rb') as stream:
            key.update(file_digest(stream, 'sha256').digest())
    cache.mkdir(parents=True, exist_ok=True)
    path = cache / (key.hexdigest() + '.nxs')
    if path.is_file():
        print(f'live face disk hit {expression} archive={archive.stem}', flush=True)
        return path
    skin_channels = authored_skin_channels(romfs, selectors & 0xff)
    skin_color = (skin_channels[8], skin_channels[7], skin_channels[6], 1.0)
    extent, levels = ((256, 128), 9) if eye else ((128, 128), 8)
    mix = load_bc7_albedo(archive, untiler, mix_name, extent, format_code=0x2001, levels=levels)
    if eye:
        image = load_bc7_albedo(archive, untiler, albedo_name, extent, levels=levels)
        texture = bake_eye_texture(Texture(*extent, image.tobytes()), mix.getchannel('R').tobytes(),
                                   skin_color, authored_iris_rgb(romfs, selectors >> 8))
    else:
        texture = bake_mouth_texture(load_albedo(archive, albedo_name, untiler),
                                     mix.getchannel('R').tobytes(), skin_color)
    write_resident_section(path, body, material, texture)
    print(f'live face decoded {expression} archive={archive.stem}', flush=True)
    return path
