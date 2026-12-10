"""Read the versioned, private reference terrain capture."""
from dataclasses import dataclass
from pathlib import Path
from struct import Struct, unpack_from


HEADER = Struct('<5Q')
RECORD = Struct('<II7Q128s')
MAGIC = 0x31574152534e
MAX_ROWS = 240_000


@dataclass(frozen=True)
class Record:
    kind: int
    subtype: int
    frame: int
    fields: tuple[int, ...]
    words: bytes

    def floats(self, start, count):
        return unpack_from(f'<{count}f', self.words, start * 4)

    def word(self, index):
        return unpack_from('<I', self.words, index * 4)[0]


@dataclass(frozen=True)
class Capture:
    frame: int
    rows: tuple[Record, ...]


def read_capture(path: Path, *, frame: int | None = None) -> Capture:
    file_size = path.stat().st_size
    with path.open('rb') as stream:
        data = stream.read(HEADER.size)
        if len(data) != HEADER.size:
            raise ValueError('invalid capture header')
        magic, stride, center_frame, count, dropped = HEADER.unpack(data)
        if magic != MAGIC or stride != RECORD.size:
            raise ValueError('unsupported capture format')
        if dropped:
            raise ValueError(f'capture dropped {dropped} rows')
        if count > MAX_ROWS or HEADER.size + count * stride != file_size:
            raise ValueError('invalid capture size')
        records = stream.read(count * stride)
        if len(records) != count * stride or stream.read(1):
            raise ValueError('invalid capture size')
    rows = tuple(Record(kind, subtype, stamp, (a, b, c, d, e, f), words)
                 for kind, subtype, stamp, a, b, c, d, e, f, words in RECORD.iter_unpack(records))
    if frame is not None and not any(row.frame == frame for row in rows):
        raise ValueError(f'frame {frame} is absent from the capture')
    return Capture(center_frame if frame is None else frame, rows)
