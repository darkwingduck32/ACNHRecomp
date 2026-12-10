"""Authored bone and material visibility for each BFRES shape."""
from ..bfres_geometry import GeometryError


def section_visibility(asset, model, skeleton, shape):
    start = asset.u64(model + 40)
    index, remainder = divmod(shape - start, 96)
    bone, material = asset.u16(shape + 84), asset.u16(shape + 82)
    if (remainder or not 0 <= index < asset.u16(model + 106) or bone >= asset.u16(skeleton + 56) or
            material >= asset.u16(model + 108)):
        raise GeometryError('shape visibility index differs from the authored skeleton or material table')
    bone_entry = asset.u64(skeleton + 16) + 96 * bone
    material_entry = asset.u64(model + 56) + 168 * material
    asset.extent(bone_entry, 96, 'shape visibility bone')
    asset.extent(material_entry, 168, 'shape visibility material')
    if asset.data[material_entry:material_entry + 4] != b'FMAT':
        raise GeometryError('shape visibility material is not an FMAT entry')
    authored = bool(asset.u32(bone_entry + 0x34) & asset.u32(material_entry + 4) & 1)
    return dict(shape=index, bone=bone, material=material, authored=authored)
