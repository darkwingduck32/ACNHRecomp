"""Decode the authored clock's bounded pane-transform/alpha/visibility BFLAN tracks."""
from dataclasses import dataclass
from math import isfinite
from pathlib import Path
from struct import unpack_from

from .layout import _layout, _sarc_member


@dataclass(frozen=True)
class Track:
    pane: str
    tag: str
    property: int
    keys: tuple[tuple[float, float | int, float], ...]


@dataclass(frozen=True)
class Animation:
    name: str
    group: str
    frames: int
    tracks: tuple[Track, ...]


def _ascii(data, start, end):
    name, nul, _ = data[start:end].partition(b'\0')
    if not nul or not name:
        raise ValueError('invalid clock animation name')
    return name.decode('ascii')


def _offsets(data, count, table, origin, limit):
    if not 0 < count <= 64 or not origin <= table <= table + 4*count <= limit:
        raise ValueError('unsupported clock animation offset table')
    offsets = tuple(origin + value for value in unpack_from(f'<{count}I', data, table))
    if offsets[0] < table + 4*count or offsets[-1] >= limit or offsets != tuple(sorted(set(offsets))):
        raise ValueError('invalid clock animation child offsets')
    return tuple(zip(offsets, (*offsets[1:], limit)))


def read_animation(data):
    if len(data) < 20 or data[:8] != b'FLAN\xff\xfe\x14\x00':
        raise ValueError('unsupported clock animation header')
    length, sections = unpack_from('<IH', data, 12)
    if length != len(data) or sections != 2:
        raise ValueError('invalid clock animation file extent')
    if data[20:24] != b'pat1' or len(data) < 52:
        raise ValueError('missing clock animation tags')
    pat_length, = unpack_from('<I', data, 24)
    pat_end = 20 + pat_length
    if not 52 <= pat_end <= length - 20:
        raise ValueError('invalid clock animation tag extent')
    order, groups, tag_offset, group_offset = unpack_from('<HHII', data, 28)
    if groups != 1 or not 32 <= tag_offset < group_offset < pat_length:
        raise ValueError('unsupported clock animation tag table')
    name = _ascii(data, 20+tag_offset, 20+group_offset)
    group = _ascii(data, 20+group_offset, pat_end)
    kind, size, frames, flags, reserved, textures, pane_count, table = unpack_from('<4sIHBBHHI', data, pat_end)
    if kind != b'pai1' or pat_end + size != length or flags or reserved or textures or not frames:
        raise ValueError('unsupported clock animation content block')

    tracks = []
    seen = set()
    for pane_start, pane_end in _offsets(data, pane_count, pat_end+table, pat_end, length):
        if pane_end-pane_start < 36:
            raise ValueError('truncated clock animation pane')
        pane = _ascii(data, pane_start, pane_start+28)
        tag_count, pane_type, pad = unpack_from('<BBH', data, pane_start+28)
        if pane_type or pad:
            raise ValueError('unsupported clock animation target type')
        for tag_start, tag_end in _offsets(data, tag_count, pane_start+32, pane_start, pane_end):
            if tag_end-tag_start < 12:
                raise ValueError('truncated clock animation tag')
            tag, target_count, reserved = unpack_from('<4sB3s', data, tag_start)
            if tag not in (b'FLPA', b'FLVC', b'FLVI') or reserved != bytes(3):
                raise ValueError('unsupported clock animation tag')
            for start, end in _offsets(data, target_count, tag_start+8, tag_start, tag_end):
                if end-start < 12:
                    raise ValueError('truncated clock animation curve')
                index, prop, curve, flags, key_count, pad, offset = unpack_from('<4BHHI', data, start)
                fmt = '<fHH' if tag == b'FLVI' else '<3f'
                stride = 8 if tag == b'FLVI' else 12
                if (index or flags or pad or curve != (1 if tag == b'FLVI' else 2) or
                        not 0 < key_count <= 128 or not 12 <= offset <= end-start-key_count*stride):
                    raise ValueError('invalid clock animation key span')
                keys = tuple(unpack_from(fmt, data, start+offset+i*stride) for i in range(key_count))
                if (not all(all(map(isfinite, triplet)) and 0 <= triplet[0] <= frames for triplet in keys) or
                        any(a[0] > b[0] for a, b in zip(keys, keys[1:])) or
                        (tag == b'FLVI' and (prop or any(y not in (0, 1) or z for _, y, z in keys)))):
                    raise ValueError('invalid clock animation key values')
                key = (pane, tag.decode('ascii'), prop)
                if key in seen:
                    raise ValueError('duplicate clock animation target')
                seen.add(key)
                tracks.append(Track(*key, keys))
    return Animation(name, group, frames, tuple(tracks))


def read_clock_animations(game_root: Path):
    _, data, arc, size = _layout(game_root, 'LClock')
    result = {}
    for name in ('In', 'Out', 'RegionLanguageType'):
        off, length = _sarc_member(data, arc, size, f'anim/LClock_{name}.bflan')
        result[name] = read_animation(bytes(data[off:off+length]))
        if result[name].name != name:
            raise ValueError('clock animation member has a different tag name')
    return result


def authored_values(animation, frame):
    """Read keyed values and held edges, exposing both values at discontinuous keys."""
    if not 0 <= frame <= animation.frames:
        raise ValueError('clock sample frame is outside the authored clip')
    result = {}
    for track in animation.tracks:
        matches = {value for time, value, _ in track.keys if time == frame}
        if len(matches) > 1:
            value = tuple(dict.fromkeys(y for time, y, _ in track.keys if time == frame))
        elif matches:
            value, = matches
        elif frame < track.keys[0][0]:
            value = track.keys[0][1]
        elif frame > track.keys[-1][0]:
            value = track.keys[-1][1]
        elif track.tag == 'FLVI':
            value = next(value for time, value, _ in reversed(track.keys) if time < frame)
        else:
            raise ValueError('clock sample requires interpolation')
        result[(track.pane, track.tag, track.property)] = value
    return result
