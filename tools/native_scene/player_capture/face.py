"""Resolve cheek binding and skin personalization for the captured PlayerBody."""
import re
from math import isfinite
from struct import unpack_from

from tools.maxwell.bntx import find_textures

from .selection import select_player


def _face_rows(capture, subtype):
    body = select_player(capture)
    if sum(part.name == 'PlayerBody' and len(part.bones) == 46 for part in body.parts) != 1:
        raise ValueError('expected one owning PlayerBody palette')
    keys = {row.fields for row in capture.rows
            if row.frame == capture.frame and row.kind == 71
            and row.words[16:80].partition(bytes(1))[0] == b'PlayerBody'}
    for row in capture.rows:
        if row.frame != capture.frame or row.kind != 79 or row.subtype != subtype:
            continue
        if row.fields not in keys or row.word(0) > 255:
            raise ValueError('face binding does not match the owning PlayerBody')
        yield row


def select_cheek_texture(capture, game_root):
    """Return the validated local BNTX entry and the resident's selector."""
    bindings = set()
    for row in _face_rows(capture, 0):
        name, terminator, _ = row.words[16:80].partition(bytes(1))
        if not terminator or not re.fullmatch(rb'mCheek_Alb\.[0-2]', name):
            raise ValueError('unsupported observed cheek texture binding')
        bindings.add((name.decode('ascii'), row.word(0)))
    if len(bindings) != 1:
        raise ValueError('expected one stable bound cheek texture')
    (name, selector), = bindings
    textures = [texture for texture in find_textures(str(game_root / 'Model/PlayerBody.Nin_NX_NVN.zs'))
                if texture.name == name]
    if len(textures) != 1:
        raise ValueError('bound cheek texture is missing or ambiguous in PlayerBody')
    info, = textures
    if (info.format, info.width, info.height, info.levels) != (0x1A06, 128, 128, 8):
        raise ValueError('unexpected authored cheek texture layout')
    return info, selector


# These columns are read as single-precision channels in the skin row helper 80d910.
_SKIN_FIELDS = (0xC25CDC73, 0x0ABC5303, 0xA2BC4BF1, 0x384E882C, 0xF0AE075C, 0x58AE1FAE,
                0x2DAE0AA4, 0xE54E85D4, 0x4D4E9D26, 0x5A52C5F4, 0x92B24A84, 0x3AB25276)
_SKIN_ID = 0x54706054


def select_skin_parameters(capture, game_root):
    """Return the selected authored skin row's ordinal and twelve stored channels."""
    ordinals = {row.word(0) for row in _face_rows(capture, 1)}
    if len(ordinals) != 1:
        raise ValueError('expected one stable skin row selector')
    ordinal, = ordinals
    return ordinal, authored_skin_channels(game_root, ordinal)


def authored_skin_channels(game_root, ordinal):
    """Read the authored preset selected by the live resident."""
    data = (game_root / 'Bcsv/CharaMakeSkinColorParam.bcsv').read_bytes()
    count, stride, columns, endian, version, magic = unpack_from('<IIHBB4s', data)
    start = 28 + columns * 8
    if ((endian, version, magic) != (1, 1, b'VSCB') or len(data) != start + count * stride
            or not 0 <= ordinal < count):
        raise ValueError('unexpected authored skin row layout or ordinal')
    fields = dict(unpack_from('<II', data, 28 + i * 8) for i in range(columns))
    if (fields.get(_SKIN_ID, stride) + 2 > stride
            or any(fields.get(key, stride) + 4 > stride for key in _SKIN_FIELDS)):
        raise ValueError('missing authored skin row columns')
    row = start + ordinal * stride
    if unpack_from('<H', data, row + fields[_SKIN_ID])[0] != ordinal:
        raise ValueError('unexpected authored skin row ID')
    channels = tuple(unpack_from('<f', data, row + fields[key])[0] for key in _SKIN_FIELDS)
    if not all(map(isfinite, channels)):
        raise ValueError('nonfinite authored skin channels')
    return channels


def select_skin_const_color0(capture, game_root):
    """Return the authored RGBA vector assigned to mSkin/const_color0."""
    ordinal, channels = select_skin_parameters(capture, game_root)
    return ordinal, (channels[8], channels[7], channels[6], 1.0)
