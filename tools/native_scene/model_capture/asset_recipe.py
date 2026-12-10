"""Bootstrap placeholders for authored model sections loaded during play."""
from ..snapshot import SkinInfluence, Texture


PLACEHOLDER_TEXTURE = Texture(1, 1, b'\xff\xff\xff\xff')
PLACEHOLDER_POSITIONS = ((0, 0, 0),) * 3
PLACEHOLDER_UVS = ((0, 0),) * 3
PLACEHOLDER_SKIN = (SkinInfluence((0, 0, 0, 0), (255, 0, 0, 0)),) * 3


def section_geometry(asset, name, section, shape, textured, stream):
    if stream:
        meshes = asset.u64(shape + 24)
        asset.extent(meshes, 56, 'mesh table')
        indices = asset.u32(meshes + 44)
        if not indices or indices % 3:
            raise ValueError('incomplete triangle list')
        return PLACEHOLDER_POSITIONS, (0, 1, 2), PLACEHOLDER_UVS if textured else (), indices // 3
    geometry = asset.decode(name, section, 0, with_texcoords=textured)
    return geometry.positions, geometry.indices, geometry.texcoords, len(geometry.indices) // 3
