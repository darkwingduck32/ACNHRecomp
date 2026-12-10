"""Decode the typed outdoor clock observation and selected literal US English labels."""
from dataclasses import dataclass
from datetime import datetime
from pathlib import Path
from struct import unpack_from

from tools.maxwell.containers import read_file

from .layout import _sarc_member


@dataclass(frozen=True)
class Clock:
    requested: bool
    lifecycle: int
    animation_state: int
    time: datetime | None


def select_clock(capture):
    dates, visibility = set(), set()
    for row in capture.rows:
        if row.frame != capture.frame or row.kind not in (100, 101, 102):
            continue
        if row.kind == 102:
            raise ValueError('HUD clock observation exceeded its frame budget')
        clock, layout, owner, site, lifecycle, animation_state = row.fields
        is_date = row.kind == 100
        if (row.subtype or not clock or not layout or bool(owner) == is_date or
                site != (0x2FC9C28 if is_date else 0x2E0D5D0) or row.word(2) > 1):
            raise ValueError('invalid typed clock observation')
        if is_date:
            year, month, day, hour, minute, second, _ = unpack_from('<H6B', row.words)
            dates.add((clock, layout, datetime(year, month, day, hour, minute, second)))
        else:
            visibility.add((clock, layout, owner, bool(row.word(2)), lifecycle, animation_state))
    if len(visibility) != 1:
        raise ValueError('expected one MainScreen clock visibility observation')
    (clock, layout, _, shown, lifecycle, state), = visibility
    if dates and (len(dates) != 1 or {(c, l) for c, l, _ in dates} != {(clock, layout)}):
        raise ValueError('clock date data conflicts with the MainScreen owner')
    time = next(iter(dates))[2] if dates else None
    return Clock(shown, lifecycle, state, time)


def _literal_messages(romfs: Path, archive: str, member: str, names):
    data = read_file(str(romfs / f'Message/{archive}_USen.sarc.zs'))
    offset, size = _sarc_member(data, 0, len(data), f'{member}.msbt')
    data = bytes(data[offset:offset+size])
    if size < 32 or data[:10] != b'MsgStdBn\xff\xfe' or data[12:14] != b'\x01\x03':
        raise ValueError('unsupported US English clock message format')
    sections = {}
    cursor = 32
    for _ in range(unpack_from('<H', data, 14)[0]):
        if cursor + 16 > size:
            raise ValueError('truncated clock message section')
        kind, length = unpack_from('<4sI', data, cursor)
        end = cursor + 16 + length
        if end > size or kind in sections:
            raise ValueError('invalid clock message section')
        sections[kind] = data[cursor+16:end]
        cursor = (end + 15) & ~15
    labels, contents = sections[b'LBL1'], sections[b'TXT2']
    count, = unpack_from('<I', contents)
    offsets = unpack_from(f'<{count}I', contents, 4) + (len(contents),)
    if offsets[0] < 4*(count+1) or tuple(sorted(set(offsets))) != offsets:
        raise ValueError('invalid clock message text offsets')
    result = {}
    groups, = unpack_from('<I', labels)
    for group in range(groups):
        entries, pos = unpack_from('<II', labels, 4+group*8)
        for _ in range(entries):
            length = labels[pos]
            name = labels[pos+1:pos+1+length].decode('ascii')
            index, = unpack_from('<I', labels, pos+1+length)
            pos += 1 + length + 4
            if name not in names:
                continue
            if name in result or index >= count:
                raise ValueError('invalid selected clock message index')
            text = contents[offsets[index]:offsets[index+1]].decode('utf-16-le')
            if not text.endswith('\0') or any(ord(c) < 32 for c in text[:-1]):
                raise ValueError('clock text requires unsupported message controls')
            result[name] = text[:-1]
    if result.keys() != set(names):
        raise ValueError('missing authored US English clock label')
    return result


def us_english_labels(game_root: Path, time: datetime):
    """Return locale literals consumed by the existing clock, without laying out text."""
    month_id, weekday_id = f'{time.month:03}', f'{time.isoweekday():03}'
    month = _literal_messages(game_root, 'String', 'STR_Month', (month_id,))[month_id]
    weekday = _literal_messages(game_root, 'String', 'STR_Week', (weekday_id,))[weekday_id]
    main = _literal_messages(game_root, 'LayoutMsg', 'MainScreen', ('0302', '0303', '0501'))
    return dict(month=month, weekday=weekday, meridiem=main['0302' if time.hour < 12 else '0303'],
                separator=main['0501'])
