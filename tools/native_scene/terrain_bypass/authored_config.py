"""Read the authored terrain wave settings from the local StaticParam archive."""
import argparse
from pathlib import Path
from struct import unpack_from
import sys

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
sys.path.insert(0, str(ROOT))

from tools.maxwell.containers import sarc_files
from tools.native_scene.capture import HEADER, MAX_ROWS, RECORD, Record, read_capture

SOURCE_PATH = "Param/Gfx/FieldUnitModelMgr.byml"
SOURCE_GROUP = b"868b1ac9"
SOURCE_KEY = b"8ddcb568"
ASSET_DERIVED = 1


def node_count(data, offset, node_type):
    if not 0x10 <= offset <= len(data) - 4 or data[offset] != node_type:
        raise ValueError(f"Unexpected FieldUnitModelMgr BYML node at {offset:#x}")
    return int.from_bytes(data[offset + 1:offset + 4], "little")


def keys_at(data, offset):
    count = node_count(data, offset, 0xC2)
    if offset + 4 * (2 + count) > len(data):
        raise ValueError("Truncated FieldUnitModelMgr key table")
    pointers = unpack_from(f"<{count + 1}I", data, offset + 4)
    keys = []
    for start, end in zip(pointers, pointers[1:]):
        if not 4 * (count + 2) <= start < end <= len(data) - offset:
            raise ValueError("Invalid FieldUnitModelMgr key bounds")
        key = data[offset + start:offset + end]
        if key[-1] or b"\0" in key[:-1]:
            raise ValueError("Invalid FieldUnitModelMgr key spelling")
        keys.append(key[:-1])
    return keys


def field(data, offset, keys, key, field_type):
    count = node_count(data, offset, 0xC1)
    if count * 8 > len(data) - offset - 4:
        raise ValueError("Truncated FieldUnitModelMgr mapping")
    if keys.count(key) != 1:
        raise ValueError(f"Missing or ambiguous FieldUnitModelMgr key {key!r}")
    index = keys.index(key)
    found = [unpack_from("<I", data, entry + 4)[0]
             for entry in range(offset + 4, offset + 4 + count * 8, 8)
             if int.from_bytes(data[entry:entry + 3], "little") == index and data[entry + 3] == field_type]
    if len(found) != 1:
        raise ValueError(f"Missing or ambiguous FieldUnitModelMgr field {key!r}")
    return found[0]


def wave_payload(data):
    if len(data) < 16 or data[:4] != b"YB\x04\0":
        raise ValueError("Expected a little-endian v4 FieldUnitModelMgr BYML")
    key_table, _, root = unpack_from("<3I", data, 4)
    keys = keys_at(data, key_table)
    group = field(data, root, keys, SOURCE_GROUP, 0xC1)
    wave = field(data, group, keys, SOURCE_KEY, 0xC0)
    if node_count(data, wave, 0xC0) != 4 or wave + 24 > len(data) or data[wave + 4:wave + 8] != b"\xd2" * 4:
        raise ValueError("Expected four authored terrain wave floats")
    return data[wave + 8:wave + 24]


def wave_bytes(game):
    archive = (game / "romfs/Pack/StaticParam.pack").read_bytes()
    if archive[:4] != b"SARC" or archive[6:8] != b"\xff\xfe":
        raise ValueError("Expected a little-endian StaticParam SARC")
    entries = [(offset, size) for name, offset, size in sarc_files(archive, 0) if name == SOURCE_PATH]
    if len(entries) != 1:
        raise ValueError(f"Missing or ambiguous {SOURCE_PATH}")
    offset, size = entries[0]
    data_offset, = unpack_from("<I", archive, 0xC)
    if offset < data_offset or offset + size > len(archive) or size < 16:
        raise ValueError(f"Invalid {SOURCE_PATH} bounds")
    return wave_payload(archive[offset:offset + size])


def derived_row(capture, wave):
    if len(wave) != 16:
        raise ValueError("Expected four authored field wave words")
    if any(row.kind == 50 and row.frame == capture.frame for row in capture.rows):
        raise ValueError("The source already contains complete authored terrain settings")
    partial = [row for row in capture.rows if row.kind == 51 and row.frame == capture.frame]
    pass_rows = [row for row in partial if row.subtype == 1 and row.fields[2] == 0x39052E0]
    if len(pass_rows) != 1 or len({row.words[16:32] for row in partial}) != 1:
        raise ValueError("Expected consistent same-frame DrumMgr records and one terrain pass")
    authored = pass_rows[0]
    words = wave + authored.words[16:32] + bytes(96)
    return Record(50, ASSET_DERIVED, capture.frame, authored.fields, words)


def derive(game, source, output):
    capture = read_capture(source)
    if len(capture.rows) >= MAX_ROWS:
        raise ValueError("The source capture has no room for a derived row")
    row = derived_row(capture, wave_bytes(game))
    original = source.read_bytes()
    magic, stride, frame, count, dropped = HEADER.unpack_from(original)
    with output.open("xb") as stream:
        stream.write(HEADER.pack(magic, stride, frame, count + 1, dropped))
        stream.write(original[HEADER.size:])
        stream.write(RECORD.pack(row.kind, row.subtype, row.frame, *row.fields, row.words))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--game", type=Path, default=ROOT / "private/game")
    args = parser.parse_args()
    derive(args.game, args.source, args.output)


if __name__ == "__main__":
    main()
