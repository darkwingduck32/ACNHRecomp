"""Read only the authored outdoor clock panes from the local Nintendo layouts."""
from dataclasses import dataclass
from math import isfinite
from pathlib import Path
from struct import unpack_from

from tools.maxwell.containers import read_file, sarc_files


@dataclass(frozen=True)
class Pane:
    name: str
    parent: int | None
    type: str
    flags: int
    alpha: int
    transform: tuple[float, ...]
    origin: int = 0


def _sarc_member(data, base, size, name):
    if size < 20 or data[base:base+6] != b'SARC\x14\x00' or data[base+6:base+8] != b'\xff\xfe':
        raise ValueError('unsupported clock SARC')
    matches = [(offset, length) for label, offset, length in sarc_files(data, base) if label == name]
    if len(matches) != 1:
        raise ValueError(f'expected a unique {name} member')
    offset, length = matches[0]
    if not base <= offset <= offset + length <= base + size:
        raise ValueError('clock SARC member exceeds its archive')
    return offset, length


def _layout(game_root, name):
    data = read_file(str(game_root / f'Layout/{name}.Nin_NX_NVN.zs'))
    arc, size = _sarc_member(data, 0, len(data), f'{name}.arc')
    offset, length = _sarc_member(data, arc, size, f'blyt/{name}.bflyt')
    return bytes(data[offset:offset+length]), data, arc, size


def _layout_blocks(data):
    if len(data) < 20 or data[:8] != b'FLYT\xff\xfe\x14\x00':
        raise ValueError('unsupported clock layout header')
    declared, count = unpack_from('<IH', data, 12)
    if declared != len(data):
        raise ValueError('clock layout length changed')
    offset = 20
    for _ in range(count):
        if offset + 8 > len(data):
            raise ValueError('truncated clock layout block')
        kind, length = unpack_from('<4sI', data, offset)
        end = offset + length
        if not offset + 8 <= end <= len(data):
            raise ValueError('invalid clock layout block extent')
        yield kind, offset, length
        offset = end
    if offset != len(data):
        raise ValueError('clock layout has unmatched blocks')


def _panes(data):
    panes = []
    based_on = []
    for kind, offset, length in _layout_blocks(data):
        if kind in (b'pan1', b'pic1', b'txt1', b'prt1', b'bnd1', b'wnd1'):
            if length < 84:
                raise ValueError('truncated clock layout pane')
            name = data[offset+12:offset+36].partition(bytes(1))[0].decode('ascii')
            transform = unpack_from('<10f', data, offset + 44)
            if not name or not all(map(isfinite, transform)):
                raise ValueError('invalid clock pane transform')
            if name == 'L_Clock_00' and kind == b'prt1' and (
                length < 0x67 or data[offset+0x60:offset+0x67] != b'LClock\0'
            ):
                raise ValueError('MainScreen clock pane does not instantiate LClock')
            panes.append(Pane(name, based_on[-1] if based_on else None, kind.decode(),
                              data[offset+8], data[offset+10], transform, data[offset+9]))
        elif kind == b'pas1':
            if not panes:
                raise ValueError('clock pane hierarchy begins without a pane')
            based_on.append(len(panes)-1)
        elif kind == b'pae1':
            if not based_on:
                raise ValueError('invalid clock pane hierarchy')
            based_on.pop()
    if based_on:
        raise ValueError('clock layout has unmatched panes')
    return tuple(panes)


def read_clock_layout(game_root: Path):
    main, *_ = _layout(game_root, 'MainScreen')
    anchor, = (p for p in _panes(main) if p.name == 'L_Clock_00' and p.type == 'prt1')
    clock, blob, arc, size = _layout(game_root, 'LClock')
    panes = _panes(clock)
    names = {pane.name for pane in panes}
    for name in ('RootPane', 'N_Pos_00', 'N_Time_00', 'N_Date_00', 'T_Hour_00', 'T_Minute_00', 'T_Week_00'):
        if name not in names:
            raise ValueError(f'missing authored clock pane {name}')
    if panes[0].transform[-2:] != (1920, 1080):
        raise ValueError('unexpected clock design size')
    animations = ('LClock_In', 'LClock_Out', 'LClock_RegionLanguageType')
    for name in animations:
        offset, length = _sarc_member(blob, arc, size, f'anim/{name}.bflan')
        if length < 20 or blob[offset:offset+6] != b'FLAN\xff\xfe':
            raise ValueError(f'unsupported authored {name} animation')
    return anchor, panes, animations
