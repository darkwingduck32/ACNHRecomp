"""Select observed static tree models and read their authored rigid trunk geometry."""
from dataclasses import dataclass, replace
from math import isclose, isfinite
from pathlib import Path
import re
from struct import unpack_from
from zlib import crc32

from ..bfres_geometry import GeometryError, _Bfres, _resource_member
from ..house_capture.door import world_matrix
from ..snapshot import Instance, Mesh


_NAME = re.compile(rb'(PltTreeOak|PltTreeCedar)[0-4]')
_TRUNK = {'PltTreeOak': 'mPltTreeOakTrunk', 'PltTreeCedar': 'mTreeCedarTrunk'}
_ROOT = (1, 1, 1, 0, 0, 0, 1, 0, 0, 0)


@dataclass(frozen=True)
class Tree:
    name: str
    world: tuple[float, ...]
    publisher_observed: bool


@dataclass(frozen=True)
class FieldTree:
    name: str
    cell: tuple[int, int]
    position: tuple[float, float, float]
    world: tuple[float, ...] | None = None
    slot_scale: float | None = None
    foliage_row: float | None = None


def foreground_parameters(game_root: Path):
    data = (game_root / 'Bcsv/FgMainParam.bcsv').read_bytes()
    count, stride, columns, endian, version, magic = unpack_from('<IIHBB4s', data)
    start = 28 + columns * 8
    if (endian, version, magic) != (1, 1, b'VSCB') or len(data) != start + count * stride:
        raise ValueError('unsupported foreground field parameter table')
    fields = dict(unpack_from('<2I', data, 28 + 8 * col) for col in range(columns))
    id_col = fields.get(crc32(b'UniqueID u16'), stride)
    name_col = fields.get(crc32(b'Label string32'), stride)
    model_col = fields.get(crc32(b'ModelName string32'), stride)
    palette_col = fields.get(0x64B8FFF8, stride)
    if id_col + 2 > stride or name_col + 32 > stride or model_col + 32 > stride or palette_col >= stride:
        raise ValueError('foreground parameter table lacks an ID, label, model or palette field')
    parameters = {}
    for row in range(start, len(data), stride):
        name = data[row + name_col:row + name_col + 32].partition(b'\0')[0]
        if name:
            item_id, = unpack_from('<H', data, row + id_col)
            if item_id in parameters:
                raise ValueError(f'duplicate foreground parameter ID {item_id}')
            model = data[row + model_col:row + model_col + 32].partition(b'\0')[0]
            parameters[item_id] = name.decode('ascii'), model.decode('ascii'), data[row + palette_col]
    return parameters


def foreground_labels(game_root: Path):
    return {item_id: name for item_id, (name, _, _) in foreground_parameters(game_root).items()}


def tree_labels(game_root: Path):
    return {item_id: name for item_id, name in foreground_labels(game_root).items()
            if _NAME.fullmatch(name.encode('ascii')) is not None}


def select_foreground(capture, labels):
    """Return observed foreground slots and any paired native affine transforms."""
    items = {}
    poses = {}
    foliage_rows = {}
    conflicts = set()
    for row in capture.rows:
        if row.frame != capture.frame or row.kind not in (62, 63, 64):
            continue
        if row.kind == 63:
            raise ValueError('multiple foreground owners observed in the selected frame')
        record, slot, item_id, site, index, state = row.fields
        if not record or not slot or site != 0x10D79E0 or index >= 1000 or state == 4 or row.subtype:
            raise ValueError('invalid foreground tree observation')
        if item_id not in labels:
            raise ValueError(f'unknown foreground tree ID {item_id}')
        if row.kind == 64:
            matrix = row.floats(0, 12)
            scale, = row.floats(12, 1)
            if not all(map(isfinite, (*matrix, scale))):
                raise ValueError('nonfinite foreground tree matrix or scale')
            pose = (matrix, scale)
            if (previous := poses.get(row.fields)) is not None and previous != pose:
                conflicts.add(slot)
            poses[row.fields] = pose
            continue
        cell = unpack_from('<2i', row.words)
        position = row.floats(9, 3)
        if not all(map(isfinite, position)):
            raise ValueError('nonfinite foreground tree position')
        if item_id == 60000 and labels[item_id] == 'PltTreeOak4':
            value, = row.floats(20, 1)
            foliage_row = value if -1 <= value <= 2 else None
            if foliage_rows.setdefault(row.fields, foliage_row) != foliage_row:
                foliage_rows[row.fields] = None
        tree = FieldTree(labels[item_id], cell, position)
        reading = (row.fields, tree)
        if (previous := items.get(slot)) is not None and previous != reading:
            conflicts.add(slot)
        items[slot] = reading
    return tuple(replace(tree, world=matrix, slot_scale=scale,
                         foliage_row=foliage_rows.get(fields) if matrix and scale == 1 and
                         matrix[3::4] == tree.position and _rigid(matrix) else None)
                 for slot, (fields, tree) in items.items() if slot not in conflicts
                 for matrix, scale in (poses.get(fields, (None, None)),))


def select_trees(capture):
    trees = {}
    conflicts = set()
    for row in capture.rows:
        if row.frame != capture.frame or row.kind not in (60, 61):
            continue
        if row.kind == 61:
            raise ValueError('tree capture exceeded its frame limit')
        model, resource, skeleton, site, component, root = row.fields
        if (not all((model, resource, skeleton)) or site != 0x38D6DAC
                or (row.subtype, bool(component), bool(root)) not in ((0, False, False), (1, True, True))):
            raise ValueError('invalid typed tree observation')
        name = row.words[64:96].partition(b'\0')[0]
        if _NAME.fullmatch(name) is None:
            continue
        matrix = world_matrix(row.floats(0, 16))
        previous = trees.get(model)
        if previous is not None and (previous[:3] != (resource, skeleton, name) or previous[3] != matrix):
            conflicts.add(model)
        publisher = bool(root) or (previous is not None and previous[4])
        trees[model] = (resource, skeleton, name, matrix, publisher)
    return tuple(Tree(name.decode('ascii'), world, publisher)
                 for key, (_, _, name, world, publisher) in trees.items()
                 if key not in conflicts and _rigid(world))


def _rigid(matrix):
    axes = [matrix[i:i + 3] for i in (0, 4, 8)]
    a, b, c = axes
    cross = (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])
    scale_sq = sum(value * value for value in a)
    if scale_sq <= 0:
        return False
    volume = sum(lhs * rhs for lhs, rhs in zip(cross, c))
    return (all(isclose(sum(value * value for value in axis), scale_sq, rel_tol=1e-5) for axis in axes)
            and isclose(volume, scale_sq ** 1.5, rel_tol=1e-5))


def read_trunk(game_root: Path, name: str):
    match = _NAME.fullmatch(name.encode('ascii'))
    if match is None:
        raise GeometryError(f'unsupported static tree model {name!r}')
    family = match[1].decode('ascii')
    archive = game_root / f'Model/{family}.Nin_NX_NVN.zs'
    asset = _Bfres(_resource_member(archive, 'output.bfres'))
    model = asset.model(name)
    skeleton = asset.u64(model + 24)
    asset.extent(skeleton, 64, 'tree skeleton')
    if asset.data[skeleton:skeleton + 4] != b'FSKL' or asset.u16(skeleton + 56) != 1:
        raise GeometryError('expected one rigid tree root bone')
    bone = asset.u64(skeleton + 16)
    asset.extent(bone, 96, 'tree root bone')
    if (asset.name(asset.u64(bone)) != 'Root' or asset.u16(bone + 42) != 0xffff
            or unpack_from('<10f', asset.data, bone + 56) != _ROOT):
        raise GeometryError('expected an identity tree root bone')
    material = _TRUNK[family]
    trunks = [part for part in asset.sections(name) if part.material == material]
    if len(trunks) != 1 or trunks[0].mesh_count != 1:
        raise GeometryError('expected one trunk mesh from the observed tree model')
    shape = asset.named_record(asset.u64(model + 40), asset.u16(model + 106), 96, b'FSHP', trunks[0].name)
    if asset.u16(shape + 84) != 0 or asset.data[shape + 90] != 0:
        raise GeometryError('trunk uses skin or a non-root attachment')
    geometry = asset.decode(name, trunks[0].name, 0, with_texcoords=True)
    if any(texture.endswith('_OP') for texture in geometry.texture_names):
        raise GeometryError('opaque trunk preview cannot use alpha-masked sections')
    return archive, trunks[0], geometry


def load_tree_trunks(capture, game_root: Path, *, cells):
    """Load explicitly verified visible field cells as opaque rigid trunk previews."""
    cells = tuple(tuple(cell) for cell in cells)
    if len(cells) != len(set(cells)):
        raise ValueError('duplicate field tree cell selection')
    candidates = select_foreground(capture, tree_labels(game_root))
    meshes, instances, sections = [], [], []
    slots = {}
    for cell in cells:
        matches = [tree for tree in candidates if tree.cell == cell]
        if len(matches) != 1:
            raise ValueError(f'expected one observed tree at field cell {cell}')
        tree = matches[0]
        if tree.world is None or tree.slot_scale != 1 or not _rigid(tree.world):
            raise ValueError(f'tree at {cell} lacks a verified rigid pose with unit slot scale')
        if tree.name not in slots:
            _, section, geometry = read_trunk(game_root, tree.name)
            slots[tree.name] = len(meshes)
            meshes.append(Mesh(geometry.positions, geometry.indices))
            sections.append(dict(model=tree.name, shape=section.name, material=section.material,
                                 texture_refs=list(geometry.texture_names),
                                 triangles=len(geometry.indices) // 3))
        instances.append(Instance(slots[tree.name], (0.63, 0.40, 0.18, 1), tree.world))
    return meshes, instances, dict(frame=capture.frame, cells=list(cells), sections=sections, material='flat bark preview')
