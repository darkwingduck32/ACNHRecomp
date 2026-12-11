"""Resolve authored emitter textures in the game's effect archives."""
from dataclasses import dataclass
from hashlib import file_digest, sha256
from math import isfinite
from pathlib import Path
import re
from struct import Struct, unpack_from

from tools.maxwell.bntx import parse_bntx
from tools.maxwell.containers import read_file, sarc_files

from .albedo import decode_albedo
from .model_capture.skin import IDENTITY
from .snapshot import Instance, Mesh, Scene, Texture, write_snapshot


_ARCHIVES = ('Park_Static', 'Park_Idr')
_PARTICLE_MEMBER = 'Particle.Nin_NX_NVN.ptcl'
_SECTION = Struct('<4s6IH2x')
_NONE = 0xffffffff
_TEXTURES = (0xa40, 0xa60, 0xa80)
FLOWER_EFFECT = 'Mnp_HappyFlower'
RIPPLE_EFFECT = 'Mnp_HappyRipple'


@dataclass(frozen=True)
class EmitterTexture:
    identifier: int
    name: str
    sampling: bytes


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
        self._primitives = sections.get(b'PRMA')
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

    def _emitters(self, effect):
        group = self._sets.get(effect)
        if group is None:
            raise ValueError(f'unknown emitter set {effect}')
        data = self._data
        for part in _sections(data, group.offset + group.child, group.end, count=group.count):
            if (part.kind != b'EMTR' or part.data < part.offset + _SECTION.size or
                    not part.data + _TEXTURES[-1] + 12 <= part.attributes <= part.end):
                raise ValueError(f'unsupported emitter section in {effect}')
            yield part

    def emitter_textures(self, effect: str) -> tuple[tuple[EmitterTexture | None, ...], ...]:
        """Texture binding slots in the order stored for each emitter."""
        data = self._data
        emitters = []
        for part in self._emitters(effect):
            slots = []
            for binding in _TEXTURES:
                identifier, sampling = unpack_from('<Q4s', data, part.data + binding)
                if identifier == 0xffffffffffffffff:
                    slots.append(None)
                elif identifier in self._texture_ids:
                    slots.append(EmitterTexture(identifier, self._texture_ids[identifier], sampling))
                else:
                    raise ValueError(f'unknown effect texture {identifier:x} in {effect}')
            emitters.append(tuple(slots))
        return tuple(emitters)

    def emitter_primitive(self, effect):
        data = self._data
        identifiers = {unpack_from('<Q', data, part.data + 0x8c0)[0] for part in self._emitters(effect)}
        library = self._primitives
        if len(identifiers) != 1 or library is None or not library.count:
            raise ValueError(f'no shared authored primitive for {effect}')
        identifier, = identifiers
        # Primitive section sizes, including the PRMA library, describe their payloads.
        limit = library.end + _SECTION.size
        if limit > len(data):
            raise ValueError('invalid particle primitive library extent')
        for part in _sections(data, library.offset + library.child, limit, count=library.count):
            if (part.kind != b'PRIM' or part.data != part.offset + _SECTION.size or
                    not part.data + 0x54 <= part.end + _SECTION.size <= limit or
                    (part.following != _NONE and part.end + _SECTION.size > part.offset + part.following)):
                raise ValueError('malformed particle primitive')
            if unpack_from('<Q', data, part.data)[0] == identifier:
                return self._read_primitive(part)
        raise ValueError(f'unknown particle primitive {identifier:x}')

    def _read_primitive(self, part):
        data, origin = self._data, part.data
        vertices, position_words = unpack_from('<II', data, origin + 8)
        texcoords, uv_words = unpack_from('<II', data, origin + 0x28)
        indices, positions_at = unpack_from('<II', data, origin + 0x38)
        uvs_at, indices_at = unpack_from('<II', data, origin + 0x4c)
        if not (3 <= vertices <= 4096 and vertices == texcoords and position_words == 3 and uv_words == 2 and
                3 <= indices <= 6 * vertices and indices % 3 == 0 and
                0x54 <= positions_at <= uvs_at - 16 * vertices and
                uvs_at <= indices_at - 16 * vertices and
                origin + indices_at + 4 * indices <= part.end + _SECTION.size):
            raise ValueError('unsupported particle primitive buffers')
        positions = tuple(unpack_from('<3f', data, origin + positions_at + i * 16) for i in range(vertices))
        uv = tuple(unpack_from('<2f', data, origin + uvs_at + i * 16) for i in range(vertices))
        triangles = unpack_from(f'<{indices}I', data, origin + indices_at)
        if max(triangles) >= vertices or not all(isfinite(value) for item in (*positions, *uv) for value in item):
            raise ValueError('invalid particle primitive geometry')
        return positions, triangles, uv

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


def _write_particle_scene(path, geometry, texture):
    positions, indices, uv = geometry
    mesh = Mesh(positions, indices, uv, 0, alpha_blend=True)
    path.parent.mkdir(parents=True, exist_ok=True)
    write_snapshot(path, Scene(1, 1, (*IDENTITY, 0, 0, 0, 1), (mesh,),
                               (Instance(0, (1, 1, 1, 1), IDENTITY),), (texture,)))


def decode_flower(romfs, untiler, cache):
    archive = romfs / 'Effect/Park_Static.Nin_NX_NVN.szs'
    with archive.open('rb') as source:
        digest = sha256(b'ACNH flower reaction v2\0' + file_digest(source, 'sha256').digest()).hexdigest()
    path = cache / (digest + '.nxs')
    if path.is_file():
        print('live reaction particle disk hit', FLOWER_EFFECT, flush=True)
        return path
    effects = ParticleArchive(archive)
    textures = {slots[0].name for slots in effects.emitter_textures(FLOWER_EFFECT) if slots[0]}
    if textures != {'flower02_petal'}:
        raise ValueError('unexpected primary material for flower particles')
    source, = effects.textures(textures).values()
    texture = decode_particle_atlas(source, untiler)
    positions, indices, uv = effects.emitter_primitive(FLOWER_EFFECT)
    if any(z != 0 for _, _, z in positions):
        raise ValueError('expected a planar flower primitive')
    # The authored primitive uses both windings. Keep its triangles visible on
    # the native translucent pass, which culls back faces for solid objects.
    front = []
    for a, b, c in zip(indices[::3], indices[1::3], indices[2::3], strict=True):
        x, y, _ = positions[a]
        bx, by, _ = positions[b]
        cx, cy, _ = positions[c]
        front.extend((a, b, c) if (bx - x) * (cy - y) >= (by - y) * (cx - x) else (a, c, b))
    _write_particle_scene(path, (positions, tuple(front), uv), texture)
    print('live reaction particle decoded', FLOWER_EFFECT, flush=True)
    return path


def decode_ripple(romfs, untiler, cache, material):
    from PIL import Image

    names = ('glow03', 'ring05', 'circle07')
    if not 0 <= material < len(names):
        raise ValueError('unknown ripple material')
    archive = romfs / 'Effect/Park_Static.Nin_NX_NVN.szs'
    with archive.open('rb') as source:
        key = b'ACNH ripple reaction v1\0' + file_digest(source, 'sha256').digest()
    paths = tuple(cache / (sha256(key + name.encode('ascii')).hexdigest() + '.nxs') for name in names)
    if paths[material].is_file():
        print('live reaction particle disk hit', RIPPLE_EFFECT, names[material], flush=True)
        return paths[material]

    effects = ParticleArchive(archive)
    bindings = tuple(tuple(slot.name for slot in emitter if slot) for emitter in effects.emitter_textures(RIPPLE_EFFECT))
    if bindings != (('noiz02', 'glow03'), ('noiz02', 'ring05')) * 2 + (('circle07',),) * 2:
        raise ValueError('unexpected ripple material bindings')
    sources = effects.textures(names)
    quad = (((-1, 1, 0), (-1, -1, 0), (1, -1, 0), (1, 1, 0)), (0, 1, 2, 0, 2, 3),
            ((0, 0), (0, 1), (1, 1), (1, 0)))
    for name, path in zip(names, paths, strict=True):
        if path.is_file():
            continue
        source = sources[name]
        if source.format != 0x1d01 or source.components != (2, 2, 2, 2):
            raise ValueError(f'unexpected opacity format for {name}')
        mask = decode_albedo(source, untiler)
        size = mask.width, mask.height
        alpha = Image.frombytes('L', size, mask.rgba[::4])
        color = Image.new('RGBA', size, (255, 255, 255, 255))
        color.putalpha(alpha)
        _write_particle_scene(path, quad, Texture(*size, color.tobytes(), clamp=True))
        print('live reaction particle decoded', RIPPLE_EFFECT, name, flush=True)
    return paths[material]


def decode_reaction(romfs, untiler, cache, effect, material):
    if effect == FLOWER_EFFECT and material == 0:
        return decode_flower(romfs, untiler, cache)
    if effect == RIPPLE_EFFECT:
        return decode_ripple(romfs, untiler, cache, material)
    raise ValueError('unknown live reaction particle')
