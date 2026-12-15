"""Restore the authored Resident Services position relative to the event plaza in an ACNH 3.0.x save.

Save editors can move the plaza and Resident Services independently. The civic decorations, lamps and other
plaza event objects are placed from the plaza origin, while the building model is placed from its own structure
record. The authored layout puts the Resident Services record at plaza + (12, 5) in half-tile units. Any other
offset leaves seasonal decorations floating beside the facade in both the stock and the native renderer.

Usage: python tools/realign_resident_services.py <device_save> [--check]

The save is rewritten in place (main.dat only): the structure record moves, every main.dat hash region is
recomputed, and the data is re-encrypted under its unchanged header. Work on a copy.
"""
from __future__ import annotations

import argparse
from pathlib import Path
from struct import Struct, pack_into, unpack_from

STRUCTURE_TABLE = 0x32F700
STRUCTURE_ROW = Struct('<HHHBbHBxH2xI')
STRUCTURE_COUNT = 46
PLAZA_ORIGIN = 0x32FB40  # u32 x, u32 z, half-tile units
RESIDENT_SERVICES = 20
AUTHORED_OFFSET = (12, 5)

MAIN_SIZE = 0x9B0E90
HEADER_SIZE = 0x300
MAIN_REGIONS = (
    (0x000110, 0x1e339c), (0x1e34b0, 0x3d089c), (0x5b3e60, 0x037acc), (0x5eb930, 0x03ce5c),
    (0x6288a0, 0x037acc), (0x660370, 0x03ce5c), (0x69d2e0, 0x037acc), (0x6d4db0, 0x03ce5c),
    (0x711d20, 0x037acc), (0x7497f0, 0x03ce5c), (0x786760, 0x037acc), (0x7be230, 0x03ce5c),
    (0x7fb1a0, 0x037acc), (0x832c70, 0x03ce5c), (0x86fbe0, 0x037acc), (0x8a76b0, 0x03ce5c),
    (0x8e4620, 0x037acc), (0x91c0f0, 0x03ce5c), (0x958f50, 0x057f3c),
)
MASK = 0xFFFFFFFF


def murmur3(data: bytes) -> int:
    h = 0
    for (k,) in Struct('<I').iter_unpack(data[:len(data) & ~3]):
        k = (k * 0xcc9e2d51) & MASK
        k = ((k << 15 | k >> 17) & MASK) * 0x1b873593 & MASK
        h ^= k
        h = (((h << 13 | h >> 19) & MASK) * 5 + 0xe6546b64) & MASK
    h ^= len(data)
    h ^= h >> 16
    h = h * 0x85ebca6b & MASK
    h ^= h >> 13
    h = h * 0xc2b2ae35 & MASK
    return h ^ h >> 16


def _random_bytes(words: tuple[int, ...], index: int) -> bytes:
    """Key (index 0) or counter (index 2) material: sead::Random seeded from the header words."""
    v = words[words[index] & 0x7F]
    state = []
    for i in range(4):
        v = (0x6C078965 * (v ^ (v >> 30)) + i + 1) & MASK
        state.append(v)

    def nxt():
        t = state[0]
        state[0], state[1], state[2] = state[1], state[2], state[3]
        t ^= (t << 11) & MASK
        t ^= t >> 8
        state[3] = t ^ state[3] ^ (state[3] >> 19)
        return state[3]

    for _ in range((((words[words[index + 1] & 0x7F] & 0x7F) & 0xF) + 1) * 2):
        nxt()
    return bytes(nxt() >> 24 for _ in range(16))


def _crypt(header: bytes, data: bytes) -> bytes:
    from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes

    words = unpack_from('<128I', header, 0x100)
    cipher = Cipher(algorithms.AES(_random_bytes(words, 0)), modes.CTR(_random_bytes(words, 2)))
    return cipher.encryptor().update(data)


def _hashes_ok(data: bytes) -> bool:
    return all(unpack_from('<I', data, at)[0] == murmur3(data[at + 4:at + 4 + size]) for at, size in MAIN_REGIONS)


def _rehash(data: bytearray) -> None:
    for at, size in MAIN_REGIONS:
        pack_into('<I', data, at, murmur3(bytes(data[at + 4:at + 4 + size])))


def layout(data: bytes) -> tuple[tuple[int, int], int, tuple[int, int]]:
    """Return the plaza origin, the Resident Services row index and its position."""
    plaza = unpack_from('<II', data, PLAZA_ORIGIN)
    rows = [(i, row) for i in range(STRUCTURE_COUNT)
            if (row := STRUCTURE_ROW.unpack_from(data, STRUCTURE_TABLE + i * STRUCTURE_ROW.size))[0] == RESIDENT_SERVICES]
    if len(rows) != 1:
        raise ValueError('expected exactly one Resident Services building record')
    index, row = rows[0]
    return plaza, index, (row[1], row[2])


def realign(device_save: Path, check_only: bool = False) -> str:
    header = (device_save / 'mainHeader.dat').read_bytes()
    encrypted = (device_save / 'main.dat').read_bytes()
    if len(header) != HEADER_SIZE or len(encrypted) != MAIN_SIZE:
        raise ValueError('not an ACNH 3.0.x main save')
    data = bytearray(_crypt(header, encrypted))
    if not _hashes_ok(data):
        raise ValueError('main.dat hashes do not match; refusing to edit an unrecognised save')
    plaza, index, office = layout(data)
    target = (plaza[0] + AUTHORED_OFFSET[0], plaza[1] + AUTHORED_OFFSET[1])
    summary = f'plaza={plaza} resident_services={office} offset={(office[0] - plaza[0], office[1] - plaza[1])}'
    if office == target:
        return summary + ' (already authored layout)'
    if check_only:
        return summary + f' (misaligned; authored position {target})'
    pack_into('<HH', data, STRUCTURE_TABLE + index * STRUCTURE_ROW.size + 2, *target)
    _rehash(data)
    if not _hashes_ok(data):
        raise AssertionError('rehash failed')
    (device_save / 'main.dat').write_bytes(_crypt(header, bytes(data)))
    return summary + f' -> moved to {target}'


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('device_save', type=Path, nargs='+')
    parser.add_argument('--check', action='store_true', help='Report the layout without modifying the save')
    args = parser.parse_args()
    for save in args.device_save:
        print(f'{save}: {realign(save, args.check)}')


if __name__ == '__main__':
    main()
