"""Build Base_0 World AO placements from typed source rows in an outdoor capture."""

from collections import Counter, defaultdict
from dataclasses import dataclass
from math import isclose
from struct import pack, unpack, unpack_from

from tools.maxwell.containers import sarc_files
from ..bfres_geometry import decode_geometry
from ..terrain_bypass.authored_config import field, keys_at


EXTENT = 386
MODEL = 'Base_0'
ARCHIVE = 'FldUnit'
SHAPE = 'Base_0__mGrass'
AO_VIEW_CALLER = 0x1571A34
AO_AUTHOR_SITE = 0x1571A70
TERRAIN_ENQUEUE_CALLER = 0x146AA8C
WORLD_AO_SELECTOR = 12
WORLD_AO_CONFIG = 'Param/Gfx/Stage/WorldAo_0.byml'


@dataclass(frozen=True)
class WorldAoParameters:
    view: tuple[float, ...]
    projection: tuple[float, ...]
    wave: tuple[float, ...]
    drum_offset: float
    drum_weight: float
    height_datum: float

    def uniform_bytes(self):
        return pack('<36f', *self.view, *self.projection, *self.wave, self.drum_offset,
                    self.drum_weight, self.height_datum, 0)


def source_identity(identity):
    paths = identity.get('paths', {})
    archives = [name for name, path in paths.items()
                if path == dict(base='resource', offsets=[56, 72, 32])]
    models = [name for name, path in paths.items() if path == dict(base='model', offsets=[8])]
    return (archives[0], models[0]) if len(archives) == len(models) == 1 else None


def ao_enrollments(capture, identities, frame):
    """Join the pre-encoding selector-12 entries to stable authored placements."""
    source = defaultdict(set)
    accepted = Counter()
    for row in capture.rows:
        if row.frame != frame:
            continue
        node = row.fields[:2]
        if row.kind == 1 and row.fields[5] == TERRAIN_ENQUEUE_CALLER:
            source[node].add((row.fields[3], row.words[:48]))
        elif row.kind == 2 and row.subtype == WORLD_AO_SELECTOR:
            accepted[node] += 1
    result = {}
    for node, count in accepted.items():
        if len(source[node]) != 1:
            raise ValueError(f'World AO node lacks one producer at frame {frame}')
        resource, model = next(iter(source[node]))
        identity = source_identity(identities.get(hex(resource), {}))
        if not identity:
            raise ValueError(f'World AO resource lacks authored names at frame {frame}')
        result[node] = (identity, model, count)
    if not result:
        raise ValueError(f'no World AO enrollments at frame {frame}')
    return result


def source_camera(capture, frame):
    rows = [row for row in capture.rows if row.frame == frame and row.kind == 5 and
            row.subtype == 0 and row.fields[1] == AO_VIEW_CALLER and row.fields[0]]
    if len(rows) != 1:
        raise ValueError(f'expected one authored World AO camera at frame {frame}')
    return rows[0]


def stage_config(romfs):
    """Read the authored outdoor WorldAo height and clipping planes."""
    archive = (romfs / 'Pack/StaticParam.pack').read_bytes()
    if archive[:4] != b'SARC' or archive[6:8] != b'\xff\xfe':
        raise ValueError('expected a little-endian StaticParam archive')
    members = [(offset, length) for name, offset, length in sarc_files(archive, 0) if name == WORLD_AO_CONFIG]
    if len(members) != 1:
        raise ValueError('expected one outdoor WorldAo configuration')
    offset, length = members[0]
    source = archive[offset:offset + length]
    if source[:4] != b'YB\x04\0' or len(source) < 16 or len(source) != length:
        raise ValueError('expected a little-endian v4 WorldAo BYML')
    table, _, root = unpack_from('<3I', source, 4)
    keys = keys_at(source, table)
    group = field(source, root, keys, b'bef2fad', 0xC1)

    def scalar(name):
        return unpack('<f', pack('<I', field(source, group, keys, name, 0xD2)))[0]

    # mHeight, mNear and mFar in the WorldAo config dictionary.
    height, near, far = (scalar(name) for name in (b'3215b080', b'de0df5bf', b'79a61e3f'))
    if not 0 < near < far:
        raise ValueError('invalid outdoor WorldAo clipping planes')
    return height, near, far


def stage_height_datum(romfs, projection):
    height, near, far = stage_config(romfs)
    if not isclose(projection[10], -2 / (far - near), rel_tol=2e-6) or not isclose(
            projection[11], -(far + near) / (far - near), rel_tol=2e-6):
        raise ValueError('captured projection differs from the outdoor WorldAo configuration')
    return height


def source_parameters(capture, romfs, frame):
    camera = source_camera(capture, frame)
    rows = [row for row in capture.rows if (row.kind, row.subtype, row.frame) == (83, 0, frame) and
            row.fields[1] == camera.fields[0] and row.fields[4] == AO_AUTHOR_SITE]
    if len(rows) != 1:
        raise ValueError(f'expected one World AO Wave and Drum author at frame {frame}')
    author = rows[0]
    view, projection = camera.floats(0, 12), camera.floats(12, 16)
    offset, weight = author.floats(4, 2)
    return WorldAoParameters(view, projection, author.floats(0, 4), offset, weight,
                             stage_height_datum(romfs, projection)), camera, author


def base_instances(enrollments):
    # Iteration follows the original selector. Base_0 has one section.
    result = []
    for identity, matrix, count in enrollments.values():
        if identity == (ARCHIVE, MODEL):
            if count != 1:
                raise ValueError('Base_0 has more than one World AO enrollment for a node')
            result.append(unpack('<12f', matrix))
    if not result:
        raise ValueError('the World AO frame has no Base_0 placements')
    return result


def base_geometry(romfs):
    geometry = decode_geometry(romfs / 'Model/FldUnit.Nin_NX_NVN.zs', 'output.bfres', MODEL, SHAPE)
    if geometry.material != 'mGrass' or len(geometry.indices) != 6 or len(geometry.positions) != 4:
        raise ValueError('unexpected authored Base_0 World AO geometry')
    return geometry.positions, geometry.indices
