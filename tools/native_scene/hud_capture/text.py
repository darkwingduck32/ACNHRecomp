"""Read authored clock text styles and FCPX links to local font assets."""
from dataclasses import dataclass
from math import isfinite
from pathlib import Path
from struct import unpack_from

from tools.maxwell.containers import read_file, sarc_files

from .layout import Pane, _layout, _layout_blocks, _panes, _sarc_member


@dataclass(frozen=True)
class TextStyle:
    pane: Pane
    material: int
    composite_font: str
    text_position: int
    alignment: int
    layout_flags: int
    scale: tuple[float, float]
    character_spacing: float
    line_spacing: float
    top_color: tuple[int, int, int, int]
    bottom_color: tuple[int, int, int, int]


@dataclass(frozen=True)
class CompositeFont:
    name: str
    design_size: float
    fallbacks: tuple[str, ...]
    local_assets: tuple[str, ...]


def _string(data, start, end):
    value, zero, _ = data[start:end].partition(b'\0')
    if not zero or not value:
        raise ValueError('invalid clock font or pane name')
    return value.decode('ascii')


def _resource_slots(data, start, length):
    count, = unpack_from('<H', data, start+8)
    if not 0 < count <= 32 or not 12+4*count < length:
        raise ValueError('unsupported clock font table')
    offsets = unpack_from(f'<{count}I', data, start+12)
    if offsets != tuple(sorted(set(offsets))) or offsets[0] < 4*count or 12+offsets[-1] >= length:
        raise ValueError('invalid clock font name offsets')
    return tuple(_string(data, start+12+index, start+12+end)
                 for index, end in zip(offsets, (*offsets[1:], length-12)))


def read_clock_text(game_root: Path):
    data, *_ = _layout(game_root, 'LClock')
    font_table, = ((start, length) for kind, start, length in _layout_blocks(data) if kind == b'fnl1')
    fonts = _resource_slots(data, *font_table)
    panes = iter(p for p in _panes(data) if p.type == 'txt1')
    styles = []
    for kind, start, length in _layout_blocks(data):
        if kind != b'txt1':
            continue
        pane = next(panes)
        if length < 0x80 or _string(data, start+12, start+36) != pane.name:
            raise ValueError('invalid clock text pane')
        material, font, position, align, flags = unpack_from('<HHBBH', data, start+0x58)
        scale_x, scale_y, spacing, lines = unpack_from('<4f', data, start+0x70)
        if font >= len(fonts) or not all(map(isfinite, (scale_x, scale_y, spacing, lines))) or not (
            0 < scale_x <= 8 and 0 < scale_y <= 8
        ):
            raise ValueError('unsupported clock text style')
        colors = unpack_from('<8B', data, start+0x68)
        styles.append(TextStyle(pane, material, fonts[font], position, align, flags,
                                (scale_x, scale_y), spacing, lines, colors[:4], colors[4:]))
    return tuple(styles)


def _composite(data):
    if len(data) < 0x34 or data[:8] != b'FCPX\xff\xfe\x14\x00':
        raise ValueError('unsupported clock composite font header')
    length, = unpack_from('<I', data, 12)
    size, = unpack_from('<f', data, 0x1c)
    count, = unpack_from('<I', data, 0x24)
    if length != len(data) or not isfinite(size) or not 0 < size <= 256 or not 0 < count <= 32:
        raise ValueError('invalid clock composite font size')
    names = []
    for i in range(count):
        record = 0x34 + i*40
        if record+40 > length:
            raise ValueError('truncated clock fallback record')
        offset, = unpack_from('<I', data, record+0x10)
        start = 0x18 + offset
        if not 0x34+40*count <= start < length:
            raise ValueError('invalid clock fallback font name offset')
        names.append(_string(data, start, length))
    return size, tuple(names)


def read_clock_fonts(game_root: Path):
    _, blob, arc, arc_size = _layout(game_root, 'LClock')
    catalog = read_file(str(game_root / 'Font/Fcpx.sarc.zs'))
    assets = read_file(str(game_root / 'Font/ScalableFont.sarc.zs'))
    asset_names = {name for name, _, _ in sarc_files(assets, 0)}
    result = {}
    for style in read_clock_text(game_root):
        name = style.composite_font
        if name in result:
            continue
        if name not in ('SystemB_00.fcpx', 'SystemL_00.fcpx'):
            raise ValueError('unsupported clock composite font slot')
        member = name.removesuffix('.fcpx') + '.bfcpx'
        a, length = _sarc_member(blob, arc, arc_size, f'fcpx/{member}')
        b, other = _sarc_member(catalog, 0, len(catalog), member)
        raw = bytes(blob[a:a+length])
        if length != other or raw != bytes(catalog[b:b+other]):
            raise ValueError('bundled and global clock composite fonts differ')
        size, fonts = _composite(raw)
        result[name] = CompositeFont(name, size, fonts, tuple(font for font in fonts if font in asset_names))
    return result


def read_clock_user_data(game_root: Path):
    """Read named pane layout constraints from the clock's USD1 records."""
    data, *_ = _layout(game_root, 'LClock')
    panes = iter(_panes(data))
    pane_index = -1
    result = {}
    for kind, start, length in _layout_blocks(data):
        if kind in (b'pan1', b'pic1', b'txt1', b'prt1', b'bnd1', b'wnd1'):
            current = next(panes)
            pane_index += 1
        if kind != b'usd1' or pane_index < 0:
            continue
        count, = unpack_from('<H', data, start+8)
        available = start + length
        if count > 64 or start+12+12*count > available:
            raise ValueError('invalid authored clock user-data count')
        entries = {}
        for i in range(count):
            record = start+12+i*12
            name_offset, value_offset, count, type_id, pad = unpack_from('<IIHBB', data, record)
            name_at, value_at = record+name_offset, record+value_offset
            name = _string(data, name_at, available)
            bytes_per_value = 4 if type_id else 1
            end = value_at + bytes_per_value*count
            if (pad or type_id not in (0, 1, 2) or name in entries or not count or
                    not start+12 <= name_at < available or not start+12 <= value_at < end <= available):
                raise ValueError('invalid authored clock user data')
            if type_id == 0:
                if end >= available or data[end]:
                    raise ValueError('clock user-data text is not terminated')
                value = data[value_at:end].decode('ascii')
            else:
                value = unpack_from(f'<{count}{"i" if type_id == 1 else "f"}', data, value_at)
                if not all(map(isfinite, value)):
                    raise ValueError('nonfinite clock user-data value')
            entries[name] = value
        if current.name in result:
            raise ValueError('clock pane user-data name is ambiguous')
        result[current.name] = entries
    return result
