"""Resolve authored emitter textures in the game's effect archives."""
from dataclasses import dataclass
from pathlib import Path
import re
from struct import Struct, unpack_from

from tools.maxwell.bntx import parse_bntx
from tools.maxwell.containers import read_file, sarc_files

from .albedo import decode_albedo
from .snapshot import Texture


_ARCHIVES = ('Park_Static', 'Park_Idr')
_PARTICLE_MEMBER = 'Particle.Nin_NX_NVN.ptcl'
_SECTION = Struct('<4s6IH2x')
_NONE = 0xffffffff
_TEXTURES = (0xa40, 0xa60, 0xa80)


@dataclass(frozen=True)
class EmitterTexture:
    identifier: int
    name: str
    columns: int
    rows: int


@dataclass(frozen=True)
class _Section:
    kind: bytes
    offset: int
    child: int
    following: int
    end: int
    data: int
    attributes: int
    count: int


def _section(data, offset, limit):
    if offset < 0 or offset + _SECTION.size > limit:
        raise ValueError('effect section header exceeds its container')
    kind, size, child, following, attributes, payload, _, count = _SECTION.unpack_from(data, offset)
    if not kind.isalnum() or size > limit - offset:
        raise ValueError('invalid effect section extent')
    return _Section(kind, offset, child, following, offset + size, offset + payload, offset + attributes, count)


def _sections(data, offset, limit, *, count=None):
    emitted = 0
    while count is None or emitted < count:
        section = _section(data, offset, limit)
        yield section
        emitted += 1
        if section.following == _NONE:
            if count is not None and emitted != count:
                raise ValueError('incomplete effect section list')
            break
        if not _SECTION.size <= section.following <= limit - offset:
            raise ValueError('invalid effect section link')
        offset += section.following


def _name(data, start, stop):
    raw = data[start:stop].split(b'\0', 1)
    if len(raw) != 2 or not re.fullmatch(rb'[A-Za-z0-9_.-]+', raw[0]):
        raise ValueError('invalid effect resource name')
    return raw[0].decode('ascii')


class ParticleArchive:
    def __init__(self, path: Path):
        raw = read_file(str(path))
        if len(raw) < 0x28 or raw[:4] != b'SARC':
            raise ValueError('expected a SARC effect archive')
        members = [(offset, size) for name, offset, size in sarc_files(raw, 0) if name == _PARTICLE_MEMBER]
        if len(members) != 1:
            raise ValueError('expected one particle member in the effect archive')
        offset, size = members[0]
        if offset < 0 or size < 0x40 or offset + size > len(raw):
            raise ValueError('invalid particle member extent')
        self._data = data = raw[offset:offset + size]
        if data[:8] != b'VFXB    ' or data[10:14] != b'\x26\x00\xff\xfe' or unpack_from('<I', data, 0x1c)[0] != size:
            raise ValueError('unsupported effect archive header')
        origin = unpack_from('<H', data, 0x16)[0]
        sections = {}
        for section in _sections(data, origin, size):
            if section.kind in sections:
                raise ValueError('duplicate top-level effect section')
            sections[section.kind] = section
        sets, texture_library = sections.get(b'ESTA'), sections.get(b'GRTF')
        if not sets or not texture_library or sets.count == 0 or texture_library.count != 1:
            raise ValueError('effect archive is missing its emitter or texture library')
        self._sets = {}
        for group in _sections(data, sets.offset + sets.child, sets.end, count=sets.count):
            if group.kind != b'ESET' or group.data != group.offset + 0x20 or group.offset + 0x70 > group.end:
                raise ValueError('invalid emitter set')
            name = _name(data, group.data + 0x10, group.offset + 0x70)
            if name in self._sets:
                raise ValueError(f'duplicate emitter set {name}')
            self._sets[name] = group
        self._texture_ids = self._read_texture_ids(texture_library)
        self._bntx = texture_library.data
        if not texture_library.offset + _SECTION.size <= self._bntx < texture_library.end:
            raise ValueError('invalid effect BNTX offset')

    @classmethod
    def from_romfs(cls, romfs: Path, archive: str):
        if archive not in _ARCHIVES:
            raise ValueError('unknown effect archive')
        return cls(romfs / 'Effect' / (archive + '.Nin_NX_NVN.szs'))

    @property
    def effects(self) -> tuple[str, ...]:
        """Emitter sets in their runtime ordinal order."""
        return tuple(self._sets)

    def _read_texture_ids(self, library):
        data = self._data
        table = _section(data, library.offset + library.child, library.end)
        if table.kind != b'GTNT' or table.child != _NONE or table.data != table.offset + _SECTION.size:
            raise ValueError('invalid effect texture-name table')
        # GTNT stores a payload length, and its last name has a zero link.
        limit = table.end + _SECTION.size
        if limit > library.end:
            raise ValueError('effect texture-name table exceeds the texture library')
        cursor = table.data
        names = {}
        while cursor + 16 <= limit:
            identifier, following, length = unpack_from('<QII', data, cursor)
            stop = cursor + (following or limit - cursor)
            if not 0 < length <= 128 or not cursor + 16 + length <= stop <= limit:
                raise ValueError('invalid effect texture-name extent')
            name = _name(data, cursor + 16, cursor + 16 + length)
            if identifier in names:
                raise ValueError('duplicate effect texture identifier')
            names[identifier] = name
            cursor = stop
        if cursor != limit or not names:
            raise ValueError('incomplete effect texture-name table')
        return names

    def emitter_textures(self, effect: str) -> tuple[tuple[EmitterTexture | None, ...], ...]:
        """Texture binding slots in the order stored for each emitter."""
        group = self._sets.get(effect)
        if group is None:
            raise ValueError(f'unknown emitter set {effect}')
        data = self._data
        emitters = []
        for part in _sections(data, group.offset + group.child, group.end, count=group.count):
            if (part.kind != b'EMTR' or part.data < part.offset + _SECTION.size or
                    not part.data + _TEXTURES[-1] + 10 <= part.attributes <= part.end):
                raise ValueError(f'unsupported emitter section in {effect}')
            slots = []
            for binding in _TEXTURES:
                identifier, columns, rows = unpack_from('<QBB', data, part.data + binding)
                if identifier == 0xffffffffffffffff:
                    slots.append(None)
                elif identifier in self._texture_ids:
                    slots.append(EmitterTexture(identifier, self._texture_ids[identifier], columns, rows))
                else:
                    raise ValueError(f'unknown effect texture {identifier:x} in {effect}')
            emitters.append(tuple(slots))
        return tuple(emitters)

    def textures(self, names):
        requested = set(names)
        resolved = [texture for texture in parse_bntx(self._data, self._bntx) if texture.name in requested]
        if len(resolved) != len(requested) or {texture.name for texture in resolved} != requested:
            raise ValueError('incomplete BNTX effect texture set')
        return {texture.name: texture for texture in resolved}


def decode_particle_atlas(source, untiler):
    """Apply the BNTX component mapping to the authored texture's base mip."""
    from PIL import Image

    if len(source.components) != 4 or any(index > 5 for index in source.components):
        raise ValueError(f'invalid effect texture component mapping for {source.name}')
    color = decode_albedo(source, untiler)
    size = (color.width, color.height)
    pixels = Image.frombytes('RGBA', size, color.rgba)
    channels = (Image.new('L', size, 0), Image.new('L', size, 255), *pixels.split())
    mapped = Image.merge('RGBA', tuple(channels[index] for index in source.components))
    return Texture(*size, mapped.tobytes(), srgb=(source.format & 0xff) == 6, clamp=True)
