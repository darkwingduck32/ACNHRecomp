"""Decode authored BFRES matrix remaps and packed vertex skin influences."""
from math import isfinite
from struct import Struct

from ..bfres_geometry import GeometryError
from ..snapshot import SkinInfluence


IDENTITY = (1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0)
AFFINE = Struct('<12f')
INDICES = {0x0302: (Struct('<B'), None), 0x0309: (Struct('<2B'), None), 0x030B: (Struct('<4B'), None)}
WEIGHTS = {0x0109: (Struct('<2B'), None), 0x010B: (Struct('<4B'), None)}


def matrix_bindings(asset, skeleton):
    """In shader slot order, return the source bone and its local inverse bind."""
    asset.extent(skeleton, 64, 'skin skeleton')
    bones, smooth, rigid = (asset.u16(skeleton + slot) for slot in (56, 58, 60))
    count = smooth + rigid
    if asset.data[skeleton:skeleton + 4] != b'FSKL' or not (0 < bones <= 256 and 0 < count <= 256):
        raise GeometryError('unsupported BFRES skin skeleton layout')
    remap, inverse = (asset.u64(skeleton + slot) for slot in (24, 32))
    if not remap or (smooth and not inverse):
        raise GeometryError('missing BFRES skin matrices')
    asset.extent(remap, count * 2, 'skin remap')
    if smooth:
        asset.extent(inverse, smooth * AFFINE.size, 'inverse bind matrices')
    bindings = tuple((asset.u16(remap + 2 * i), AFFINE.unpack_from(asset.data, inverse + i * AFFINE.size)
                      if i < smooth else IDENTITY) for i in range(count))
    if any(bone >= bones or not all(map(isfinite, matrix)) for bone, matrix in bindings):
        raise GeometryError('invalid BFRES skin matrix binding')
    return bindings


def vertex_influences(asset, shape, count):
    active, meshes = asset.data[shape + 90:shape + 92]
    if not (1 <= active <= 4 and meshes):
        raise GeometryError('unsupported BFRES vertex skin layout')
    vertex = asset.u64(shape + 16)
    index_region, vertex_region = asset.gpu_sections()
    indices = asset.vertex_stream(vertex, index_region[0], vertex_region,
                                  '_i0', 'skin indices', INDICES, active)
    weights = ((255,),) * len(indices) if active == 1 else asset.vertex_stream(
        vertex, index_region[0], vertex_region, '_w0', 'skin weights', WEIGHTS, active)
    result = []
    for joints, values in zip(indices, weights, strict=True):
        if (len(joints) != active or len(values) != active or sum(values) != 255 or
                any(index >= count for index, weight in zip(joints, values) if weight)):
            raise GeometryError('invalid BFRES vertex skin influences')
        safe_joints = tuple(index if weight else 0 for index, weight in zip(joints, values))
        padding = (0,) * (4 - active)
        result.append(SkinInfluence(safe_joints + padding, values + padding))
    return tuple(result)
