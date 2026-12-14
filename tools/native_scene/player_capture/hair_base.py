"""Recover authored and posed hair geometry before the User0 coverage cut."""
from dataclasses import dataclass
from math import isfinite
from struct import Struct, unpack_from

from ..bfres_geometry import GeometryError, _Bfres, _resource_member
from ..snapshot import Mesh
from ..tree_capture.canopy import _dictionary_names
from .body import _AFFINE, skin_positions
from .selection import select_equipment


MODEL = 'PlayerHairCap05'
SHAPE = 'Hair__mHair'
_RGBA = Struct('<4B')


@dataclass(frozen=True)
class HairGeometry:
    positions: tuple
    indices: tuple
    texcoords: tuple
    colors: tuple


@dataclass(frozen=True)
class HairMaterialDefaults:
    force_alpha: float
    alpha_reference: float
    depth_alpha: float
    base_color: tuple[float, ...]
    highlight_color: tuple[float, ...]


def authored_hair_defaults(romfs):
    """Read the relevant FMAT defaults independently of the runtime User0 state."""
    asset = _Bfres(_resource_member(romfs / 'Model' / f'{MODEL}.Nin_NX_NVN.zs', 'output.bfres'))
    model = asset.model(MODEL)
    shape = asset.named_record(asset.u64(model + 40), asset.u16(model + 106), 96, b'FSHP', SHAPE)
    material = asset.u64(model + 56) + 168 * asset.u16(shape + 82)
    asset.extent(material, 168, 'hair material')
    if asset.data[material:material+4] != b'FMAT' or asset.name(asset.u64(material+8)) != 'mHair':
        raise GeometryError('expected the authored hair material')
    params, dictionary, data = (asset.u64(material+i) for i in (0x50, 0x58, 0x60))
    names = _dictionary_names(asset, dictionary)
    asset.extent(params, len(names) * 32, 'hair parameter records')
    lookup = {
        'material_force_alpha': 4,
        'gsys_alpha_test_ref_value': 4,
        'gsys_xlu_zprepass_alpha': 16,
        'const_color0': 16,
        'const_color1': 16,
    }
    result = {}
    for index, name in enumerate(names):
        if name not in lookup:
            continue
        record = params + 32*index
        kind, size, offset = unpack_from('<BBH', asset.data, record+16)
        if size != lookup[name] or kind != (0x0C if size == 4 else 0x0F) or name in result:
            raise GeometryError(f'unexpected authored hair parameter {name}')
        asset.extent(data + offset, size, 'hair parameter data')
        values = unpack_from(f'<{size//4}f', asset.data, data+offset)
        if not all(map(isfinite, values)):
            raise GeometryError('nonfinite authored hair default')
        result[name] = values
    if result.keys() != lookup.keys():
        raise GeometryError('incomplete authored hair parameters')
    return HairMaterialDefaults(result['material_force_alpha'][0],
                                result['gsys_alpha_test_ref_value'][0],
                                result['gsys_xlu_zprepass_alpha'][0],
                                result['const_color0'], result['const_color1'])


def load_hair_geometry(capture, romfs):
    """Decode the observed 18-bone hair palette and its 3-weight authored mesh."""
    needles = tuple(part for item in select_equipment(capture) if item.kind == 'hair'
                    for part in item.assembly.parts if part.name == MODEL)
    if len(needles) != 1 or len(needles[0].bones) != 18:
        raise ValueError('expected one generation-checked hair model with 18 bones')
    part, = needles
    archive = romfs / 'Model' / f'{MODEL}.Nin_NX_NVN.zs'
    asset = _Bfres(_resource_member(archive, 'output.bfres'))
    model = asset.model(MODEL)
    skeleton = asset.u64(model + 24)
    asset.extent(skeleton, 64, 'hair skeleton')
    if (asset.data[skeleton:skeleton + 4] != b'FSKL' or
            tuple(asset.u16(skeleton + i) for i in (56, 58, 60)) != (18, 6, 0)):
        raise GeometryError('unexpected hair skeleton layout')
    table, bind = (asset.u64(skeleton + i) for i in (24, 32))
    asset.extent(table, 12, 'hair remap')
    asset.extent(bind, 6 * _AFFINE.size, 'hair inverse bind')
    remap = tuple(asset.u16(table + 2*i) for i in range(6))
    inverse = tuple(_AFFINE.unpack_from(asset.data, bind + _AFFINE.size*i) for i in range(6))
    shape = asset.named_record(asset.u64(model + 40), asset.u16(model + 106), 96, b'FSHP', SHAPE)
    if tuple(asset.data[shape + 90:shape + 92]) != (3, 1):
        raise GeometryError('expected one three-weight hair section')
    vertex = asset.u64(shape + 16)
    gpu, region = asset.gpu_sections()
    joints = asset.vertex_stream(vertex, gpu[0], region, '_i0', 'hair indices', {0x030b: (_RGBA, None)}, 4)
    weights = asset.vertex_stream(vertex, gpu[0], region, '_w0', 'hair weights', {0x010b: (_RGBA, None)}, 4)
    colors = asset.vertex_stream(vertex, gpu[0], region, '_c0', 'hair coverage', {0x010b: (_RGBA, None)}, 4)
    if any(w[3] != 255 or sum(w[:3]) != 255 for w in weights):
        raise GeometryError('unexpected hair weight padding')
    source = asset.decode(MODEL, SHAPE, 0, with_texcoords=True)
    if source.material != 'mHair' or len(colors) != len(source.positions):
        raise GeometryError('unexpected authored hair material or coverage stream')
    positions = skin_positions(source.positions, joints, tuple((*w[:3], 0) for w in weights),
                               remap, inverse, part.bones)
    return HairGeometry(positions, source.indices, source.texcoords, colors)


def clip_hair_coverage(hair, user0, reference, force_alpha, depth_alpha):
    """Clip the posed triangles with the shader's GEQUAL scalar coverage rule."""
    if (len(user0) != 4 or not all(isfinite(v) for v in (*user0, reference, force_alpha, depth_alpha)) or
            not 0 < reference <= 1 or force_alpha <= 0 or depth_alpha <= 0):
        raise ValueError('unsupported hair alpha state')
    scalar = tuple(sum(channel * coefficient / 255 for channel, coefficient in zip(rgba, user0))
                   for rgba in hair.colors)
    positions = list(hair.positions)
    uv = list(hair.texcoords)
    indices = []
    edges = {}

    def intersection(a, b):
        key = tuple(sorted((a, b)))
        if key not in edges:
            ratio = (reference - scalar[a]) / (scalar[b] - scalar[a])
            if ratio == 0:
                return a
            if ratio == 1:
                return b
            edges[key] = len(positions)
            positions.append(tuple(x + ratio*(y-x) for x, y in zip(positions[a], positions[b])))
            uv.append(tuple(x + ratio*(y-x) for x, y in zip(uv[a], uv[b])))
        return edges[key]

    for offset in range(0, len(hair.indices), 3):
        triangle = hair.indices[offset:offset + 3]
        polygon = []
        for a, b in zip(triangle[-1:] + triangle[:-1], triangle):
            inside_a, inside_b = scalar[a] >= reference, scalar[b] >= reference
            if inside_a != inside_b:
                polygon.append(intersection(a, b))
            if inside_b:
                polygon.append(b)
        for i in range(1, len(polygon)-1):
            out = polygon[0], polygon[i], polygon[i+1]
            if len(set(out)) == 3:
                indices.extend(out)
    return Mesh(tuple(positions), tuple(indices), tuple(uv))
