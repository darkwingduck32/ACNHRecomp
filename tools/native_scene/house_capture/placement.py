"""Read live translated house roots and resolve their saved exterior resources."""
from dataclasses import dataclass
from math import isfinite
from pathlib import Path
import re
from struct import Struct, unpack_from

from ..shoreline.selection import SAVE_HEADER_TAG, _key_material


STRUCTURE_TABLE = 0x32F700
FIRST_PLAYER_HOUSE = 0x33CBE0
STRUCTURE_ROW = Struct('<HHHBbHBxH2xI')
STRUCTURE_COUNT = 46
HOUSE_RESOURCE = re.compile(rb'House[A-Za-z0-9_]+')
PARAM_FIELDS = {
    'Wall': (84, 9, 14, 48),
    'Roof': (52, 8, 14, 18),
    'Door': (60, 11, 20, 26),
}


@dataclass(frozen=True)
class HouseRoot:
    record: int
    translation: tuple[float, ...]
    prior_translation: tuple[float, ...]
    spawn_translation: tuple[float, ...]
    body_scale: tuple[float, ...]
    body_rotation_words: tuple[int, ...]


@dataclass(frozen=True)
class PlayerHouse:
    grid: tuple[int, int]
    angle: int
    level: int
    wall: str
    roof: str
    door: str
    door_id: int = -1


def select_roots(capture):
    """Return one verified coherent live body placement per typed actor in the frame."""
    roots = {}
    for index, row in enumerate(capture.rows):
        if row.frame != capture.frame or row.kind != 40:
            continue
        component, actor, body, site, setter, _ = row.fields
        if row.subtype != 0 or site != 0x2967D38 or not component or not actor or not body:
            raise ValueError('invalid typed house observation')
        if setter != 0x602480:
            continue
        translation, prior, spawn, scale = (row.floats(i, 3) for i in (0, 3, 6, 9))
        if not all(isfinite(value) for field in (translation, prior, spawn, scale) for value in field):
            raise ValueError('nonfinite house body observation')
        root = HouseRoot(index, translation, prior, spawn, scale, tuple(row.word(i) for i in range(12, 15)))
        if actor in roots and roots[actor].translation != translation:
            raise ValueError('house root changed within the selected frame')
        roots[actor] = root
    return tuple(roots.values())


def select_matrices(capture):
    """Return unique stable 3x4 transforms observed in live typed body getters."""
    matrices = {}
    for row in capture.rows:
        if row.frame != capture.frame or row.kind != 41:
            continue
        actor, body, site, *_ = row.fields
        matrix = row.floats(0, 12)
        if row.subtype != 0 or site != 0x602478 or not actor or not body or not all(map(isfinite, matrix)):
            raise ValueError('invalid typed house matrix')
        if actor in matrices and matrices[actor] != matrix:
            raise ValueError('house matrix changed within the selected frame')
        matrices[actor] = matrix
    return tuple(matrices.values())


def _save_ranges(device_save, ranges):
    from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes

    with (device_save / 'mainHeader.dat').open('rb') as stream:
        header = stream.read(0x300)
    if len(header) != 0x300 or unpack_from('<II4H', header) != SAVE_HEADER_TAG:
        raise ValueError('unsupported ACNH main save header revision')
    words = unpack_from('<128I', header, 0x100)
    key = algorithms.AES(_key_material(words, 0))
    counter_base = int.from_bytes(_key_material(words, 2), 'big')
    with (device_save / 'main.dat').open('rb') as stream:
        for offset, length in ranges:
            start = offset & ~15
            prefix = offset - start
            stream.seek(start)
            ciphertext = stream.read(prefix + length)
            if len(ciphertext) != prefix + length:
                raise ValueError('truncated ACNH house save records')
            counter = (counter_base + start // 16) % (1 << 128)
            operation = Cipher(key, modes.CTR(counter.to_bytes(16, 'big'))).decryptor()
            clear = operation.update(ciphertext) + operation.finalize()
            yield clear[prefix:]


def _part_name(game_root, part, part_id):
    size, fields, id_offset, name_offset = PARAM_FIELDS[part]
    table = (game_root / f'Bcsv/StructureHouse{part}Param.bcsv').read_bytes()
    count, stride, field_count, endian, version, magic = unpack_from('<IIHBB4s', table)
    start = 28 + fields * 8
    if ((stride, field_count, endian, version, magic) != (size, fields, 1, 1, b'VSCB')
            or len(table) != start + count * stride):
        raise ValueError(f'unsupported {part} table layout')
    names = []
    for row in range(start, len(table), stride):
        if unpack_from('<H', table, row + id_offset)[0] != part_id:
            continue
        name, delimiter, _ = table[row + name_offset:row + stride].partition(b'\0')
        if not delimiter or not HOUSE_RESOURCE.fullmatch(name):
            raise ValueError(f'invalid {part} resource')
        names.append(name.decode('ascii'))
    if len(set(names)) != 1:
        raise ValueError(f'could not uniquely resolve {part} selector {part_id}')
    return names[0]


def read_player_house(device_save: Path, game_root: Path) -> PlayerHouse:
    """Read the first player's house placement and exterior resource IDs."""
    entries, exterior = _save_ranges(device_save, ((STRUCTURE_TABLE, STRUCTURE_ROW.size * STRUCTURE_COUNT),
                                                  (FIRST_PLAYER_HOUSE, 10)))
    records = [row for row in STRUCTURE_ROW.iter_unpack(entries) if row[0] == 1]
    if len(records) != 1:
        raise ValueError('expected one first-player house placement')
    _, x, z, angle, *_ = records[0]
    level, wall, roof, door = unpack_from('<I3H', exterior)
    return PlayerHouse((x, z), angle, level, _part_name(game_root, 'Wall', wall),
                       _part_name(game_root, 'Roof', roof), _part_name(game_root, 'Door', door), door)
