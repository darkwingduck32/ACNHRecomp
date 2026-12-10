"""Resolve a live PlayerBody face texture binding to the exact local authored mip."""
import re
from dataclasses import dataclass
from pathlib import Path
from struct import unpack_from

from tools.maxwell.bntx import Texture, find_textures

from ..bfres_geometry import Geometry, _Bfres, _resource_member
from .body import read_smooth_section
from .selection import select_player


@dataclass(frozen=True)
class ExpressionAsset:
    material: str
    archives: tuple[Path, ...]
    texture: Texture
    geometry: Geometry
    positions: tuple[tuple[float, float, float], ...]


_EYE = ('mEye', ('PlayerEye', 'PlayerEyeBite'), 0x2006, 256, 9)
_MOUTH = ('mMouth', ('PlayerMouth',), 0x1A06, 128, 8)


def _fingerprint(pixels):
    value = 14695981039346656037
    for byte in pixels:
        value = ((value ^ byte) * 1099511628211) & ((1 << 64) - 1)
    return value


def _matching_textures(model_dir, spec, name, digest):
    _, families, fmt, width, levels = spec
    each = 16 if width == 256 else 8
    size = width * 128 // 16 * each
    for family in families:
        for archive in sorted(model_dir.glob(f'{family}[0-9][0-9].Nin_NX_NVN.zs')):
            for tex in find_textures(str(archive)):
                if tex.name != name:
                    continue
                if (tex.format, tex.width, tex.height, tex.levels, tex.tile_mode) != (fmt, width, 128, levels, 0):
                    continue
                off = tex.mip_offsets[0]
                mip = tex.data[off:off + size]
                if len(mip) == size and _fingerprint(mip) == digest:
                    yield archive, tex, bytes(mip)


def load_expression_asset(capture, game_root, *, material):
    """Return a posed face section and the source texture, before material shading."""
    if material not in ('mEye', 'mMouth'):
        raise ValueError('expected an eye or mouth material')
    spec = _EYE if material == 'mEye' else _MOUTH
    subtype = 2 if material == 'mEye' else 3
    bodies = tuple(part for part in select_player(capture).parts
                   if part.name == 'PlayerBody' and len(part.bones) == 46)
    if len(bodies) != 1:
        raise ValueError('expected one complete live PlayerBody palette')
    body, = bodies
    keys = {row.fields for row in capture.rows if row.frame == capture.frame and row.kind == 71 and
            row.words[16:80].partition(b'\0')[0] == b'PlayerBody'}
    observations = set()
    for row in capture.rows:
        if row.frame != capture.frame or row.kind != 79 or row.subtype != subtype:
            continue
        raw, zero, _ = row.words[16:48].partition(b'\0')
        if row.fields not in keys or not zero or not re.fullmatch(material.encode() + rb'_Alb\.[0-9]{1,2}', raw):
            raise ValueError('expression texture is not bound to the selected resident')
        observations.add((raw.decode('ascii'), unpack_from('<Q', row.words)[0]))
    if len(observations) != 1:
        raise ValueError('expected one authoritative expression texture binding')
    (name, digest), = observations
    matches = tuple(_matching_textures(game_root / 'Model', spec, name, digest))
    if not matches or len({mip for _, _, mip in matches}) != 1:
        raise ValueError('resident expression fingerprint is absent or ambiguous')
    asset = _Bfres(_resource_member(game_root / 'Model/PlayerBody.Nin_NX_NVN.zs', 'output.bfres'))
    geometry, positions = read_smooth_section(asset, 'PlayerBody', 'Body__' + material, body.bones, (46, 30, 1))
    if geometry.material != material or not geometry.texcoords:
        raise ValueError('unexpected authored PlayerBody expression section')
    return ExpressionAsset(material, tuple(archive for archive, _, _ in matches),
                           matches[0][1], geometry, positions)
