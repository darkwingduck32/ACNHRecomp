"""Resolve a live equipment item's resource name from the local authored table."""
from pathlib import Path
import re
from struct import unpack_from
from zlib import crc32


def item_asset_name(game_root: Path, item_id: int) -> str:
    data = (game_root / 'Bcsv/ItemParam.bcsv').read_bytes()
    count, stride, columns, endian, version, magic = unpack_from('<IIHBB4s', data)
    start = 28 + columns * 8
    if (endian, version, magic) != (1, 1, b'VSCB') or len(data) != start + count * stride:
        raise ValueError('unsupported player item parameter table')
    fields = dict(unpack_from('<II', data, 28 + 8 * i) for i in range(columns))
    id_field = fields.get(crc32(b'UniqueID u16'), stride)
    res_field = fields.get(crc32(b'ResName string64'), stride)
    if id_field + 2 > stride or res_field + 64 > stride:
        raise ValueError('player item table is missing the resource or ID column')
    names = set()
    for offset in range(start, len(data), stride):
        if unpack_from('<H', data, offset + id_field)[0] != item_id:
            continue
        name, end, _ = data[offset + res_field:offset + res_field + 64].partition(b'\0')
        if not end or not re.fullmatch(rb'[A-Za-z0-9_]{1,63}', name):
            raise ValueError('unsupported player equipment item resource name')
        names.add(name.decode('ascii'))
    if len(names) != 1:
        raise ValueError('player equipment item resource was missing or ambiguous')
    return names.pop()
