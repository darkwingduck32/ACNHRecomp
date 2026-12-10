"""Verify an observed Mix base mip against the same expression's authored companion."""
import re
from struct import unpack_from

from tools.maxwell.bntx import find_textures

from .expression import _fingerprint


def qualify_mix(capture, expression):
    """Return the companion texture only after its owning live slot is witnessed."""
    if expression.material not in ('mEye', 'mMouth') or len(expression.archives) != 1:
        raise ValueError('expected one face expression archive')
    role = expression.material
    subtype = 5 if role == 'mEye' else 6
    expected = expression.texture.name.replace('_Alb.', '_Mix.')
    body_keys = {row.fields for row in capture.rows
                 if row.frame == capture.frame and row.kind == 71 and
                 row.words[16:80].partition(b'\0')[0] == b'PlayerBody'}
    albedo_keys = {row.fields for row in capture.rows if row.frame == capture.frame and
                   row.kind == 79 and row.subtype == subtype - 3}
    observed = set()
    for row in capture.rows:
        if row.frame != capture.frame or row.kind != 79 or row.subtype != subtype:
            continue
        name, zero, _ = row.words[16:48].partition(b'\0')
        if (row.fields not in body_keys & albedo_keys or not zero or
                not re.fullmatch(role.encode() + rb'_Mix\.[0-9]{1,2}', name)):
            raise ValueError('Mix does not belong to the same-frame bound PlayerBody')
        observed.add((name.decode('ascii'), unpack_from('<Q', row.words)[0]))
    if len(observed) != 1:
        raise ValueError('expected one same-frame Mix binding')
    (name, digest), = observed
    if name != expected:
        raise ValueError('Mix expression suffix differs from the observed albedo')
    archive, = expression.archives
    sources = tuple(tex for tex in find_textures(str(archive)) if tex.name == name)
    if len(sources) != 1:
        raise ValueError('authored Mix companion missing or ambiguous')
    tex, = sources
    width = 256 if role == 'mEye' else 128
    levels = 9 if role == 'mEye' else 8
    if (tex.format, tex.width, tex.height, tex.levels, tex.tile_mode) != (0x2001, width, 128, levels, 0):
        raise ValueError('unsupported authored face Mix layout')
    offset = tex.mip_offsets[0]
    pixels = tex.data[offset:offset + width * 128]
    if len(pixels) != width * 128 or _fingerprint(pixels) != digest:
        raise ValueError('live Mix fingerprint differs from the authored companion')
    return tex
