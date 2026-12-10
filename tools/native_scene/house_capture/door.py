"""Decode the primary house door's single-influence geometry and live bone observations."""
from dataclasses import dataclass
from math import cos, isclose, isfinite, sin
from pathlib import Path
from struct import Struct

from ..bfres_geometry import Geometry, GeometryError, _Bfres, _resource_member


IDENTITY = (1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0)
DOOR_MATERIALS = ('mDoorR', 'mDoorS')
_BONE_TRS = Struct('<10f')


@dataclass(frozen=True)
class DoorSection:
    shape: str
    geometry: Geometry
    vertex_bones: tuple[int, ...]
    material: str
    bone_count: int


def read_door_sections(archive: Path, model_name: str) -> tuple[DoorSection, ...]:
    resource = _Bfres(_resource_member(archive, 'output.bfres'))
    model = resource.model(model_name)
    skeleton = resource.u64(model + 24)
    resource.extent(skeleton, 64, 'door skeleton')
    count, smooth, rigid = (resource.u16(skeleton + offset) for offset in (56, 58, 60))
    if resource.data[skeleton:skeleton + 4] != b'FSKL' or count not in (2, 3) or smooth or rigid != count - 1:
        raise GeometryError('expected an authored rigid house door skeleton')
    bones, remap = (resource.u64(skeleton + offset) for offset in (16, 24))
    resource.extent(bones, count * 96, 'door skeleton bones')
    resource.extent(remap, rigid * 2, 'door skin matrix remap')
    names = tuple(resource.name(resource.u64(bones + i * 96)) for i in range(count))
    parents = tuple(resource.u16(bones + i * 96 + 42) for i in range(count))
    mapping = tuple(resource.u16(remap + 2 * i) for i in range(rigid))
    if (names != ('Root', 'Door', 'Knob')[:count] or parents != (0xffff, 0, 1)[:count]
            or mapping != tuple(range(1, count))):
        raise GeometryError('unsupported door skin matrix mapping')
    _, vertex_region = resource.gpu_sections()
    gpu = resource.u64(resource.u64(0xB0) + 8)
    sections = []
    for entry in resource.sections(model_name):
        if entry.material not in (*DOOR_MATERIALS, 'mWindowGlass'):
            continue
        shape = resource.named_record(resource.u64(model + 40), resource.u16(model + 106), 96, b'FSHP', entry.name)
        if entry.mesh_count != 1 or resource.data[shape + 90] != 1:
            raise GeometryError('door preview requires one rigid influence per vertex')
        indices = resource.vertex_stream(resource.u64(shape + 16), gpu, vertex_region,
                                         '_i0', 'door bone index', {0x0302: (Struct('<B'), None)}, 1)
        if any(index >= len(mapping) for index, in indices):
            raise GeometryError('door vertex bone index exceeds the remap table')
        geometry = resource.decode(model_name, entry.name, 0, with_texcoords=True)
        sections.append(DoorSection(entry.name, geometry, tuple(mapping[index] for index, in indices),
                                    entry.material, count))
    if not sections:
        raise GeometryError('door model has no supported sections')
    return tuple(sections)


def world_matrix(column_values):
    if (len(column_values) != 16 or not all(map(isfinite, column_values))
            or tuple(column_values[3:15:4]) != (0, 0, 0) or column_values[15] not in (0, 1)):
        raise ValueError('invalid column-major door bone transform')
    return tuple(column_values[column * 4 + row] for row in range(3) for column in range(4))


def select_palettes(capture):
    """Return consistent complete palettes grouped by the live Door actor and mesh."""
    batches = {}
    for row in capture.rows:
        if row.frame != capture.frame or row.kind != 43:
            continue
        actor, model, skeleton, site, declared, reserved = row.fields
        count = declared or 3  # Older calls archived three bones without a count field.
        if (site != 0x38D6DAC or count not in (2, 3) or not 0 <= row.subtype < count
                or not all((actor, model, skeleton)) or reserved):
            raise ValueError('invalid typed door palette record')
        expected, bones = batches.setdefault((actor, model, skeleton), (count, {}))
        matrix = world_matrix(row.floats(0, 16))
        if count != expected or (row.subtype in bones and bones[row.subtype] != matrix):
            raise ValueError('door palette changed inside the selected frame')
        bones[row.subtype] = matrix
    return {key: tuple(bones[i] for i in range(count)) for key, (count, bones) in batches.items()
            if len(bones) == count}


def _transform_position(matrix, position):
    homogeneous = (*position, 1)
    return tuple(sum(a * b for a, b in zip(matrix[row:row + 4], homogeneous)) for row in (0, 4, 8))


def _compose(parent, child):
    columns = [tuple(child[row + col] for row in (0, 4, 8)) for col in range(4)]
    return tuple(
        sum(parent[row + i] * column[i] for i in range(3)) + (parent[row + 3] if col == 3 else 0)
        for row in (0, 4, 8) for col, column in enumerate(columns)
    )


def _authored_bone(archive, model_name, name, parent):
    resource = _Bfres(_resource_member(archive, 'output.bfres'))
    skeleton = resource.u64(resource.model(model_name) + 24)
    resource.extent(skeleton, 64, 'house attachment skeleton')
    if resource.data[skeleton:skeleton + 4] != b'FSKL':
        raise GeometryError('invalid house attachment skeleton')
    start, count = resource.u64(skeleton + 16), resource.u16(skeleton + 56)
    resource.extent(start, count * 96, 'house attachment bones')
    found = [offset for offset in range(start, start + count * 96, 96)
             if resource.name(resource.u64(offset)) == name]
    if len(found) != 1 or resource.u16(found[0] + 42) != parent:
        raise GeometryError(f'unsupported parent for house attachment {name}')
    sx, sy, sz, rx, ry, rz, rw, x, y, z = _BONE_TRS.unpack_from(resource.data, found[0] + 56)
    if (sx, sy, sz, ry, rz, rw) != (1, 1, 1, 0, 0, 1) or not all(map(isfinite, (rx, x, y, z))):
        raise GeometryError(f'unsupported authored transform for {name}')
    c, s = cos(rx), sin(rx)
    return (1, 0, 0, x, 0, c, -s, y, 0, s, c, z)


def _matches(measured, expected):
    return all(isclose(a, b, rel_tol=0, abs_tol=0.00025) for a, b in zip(measured, expected))


def select_closed_palette(capture, wall_archive, wall_model, wall_matrix, door_archive, door_model):
    """Join a unique live door to the wall's authored attachment and verify its closed pose."""
    palettes = select_palettes(capture)
    if not palettes:
        return None, 'no live door palette'
    socket = _authored_bone(wall_archive, wall_model, 'DoorModel0', 0)
    root = _compose(wall_matrix, socket)
    matches = [palette for palette in palettes.values() if _matches(palette[0], root)]
    if len(matches) != 1:
        return None, 'no unique door at the authored wall socket'
    door = _compose(root, _authored_bone(door_archive, door_model, 'Door', 0))
    palette = matches[0]
    if not _matches(palette[1], door):
        return None, 'live door pose differs from the authored closed pose'
    if len(palette) == 3:
        knob = _compose(door, _authored_bone(door_archive, door_model, 'Knob', 1))
        if not _matches(palette[2], knob):
            return None, 'live door pose differs from the authored closed pose'
    return palette, None


def pose_vertices(section: DoorSection, bone_matrices):
    if len(bone_matrices) != section.bone_count:
        raise ValueError('live matrices do not match the authored door rig')
    return tuple(_transform_position(bone_matrices[bone], position)
                 for position, bone in zip(section.geometry.positions, section.vertex_bones))
