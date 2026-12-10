"""Resolve NPC texture-pattern frames from the BNTX embedded in their BFRES."""
from dataclasses import replace
import re

from tools.maxwell.bntx import parse_bntx

from ..albedo import decode_albedo
from .stream_world_assets import PLACEHOLDER_TEXTURE


def append_expression(asset, model, material, material_index, part, base_mesh, meshes, textures, texels, untiler,
                      *, stream=False):
    """Catalog alternate albedos for one evaluated material and its existing mesh section."""
    if material not in ('mEye', 'mMouth') or part.alpha_cutoff is not None or part.alpha_blend:
        return None
    base = asset.data.find(b'BNTX\0\0\0\0', model)
    if base < 0:
        return None
    count = asset.u32(base + 0x24)
    if not 1 <= count <= 512:
        return None
    table = base + asset.u64(base + 0x28)
    asset.extent(table, 8 * count, 'NPC texture table')
    offsets = [asset.u64(table + 8 * index) for index in range(count)]
    pattern = re.compile(rf'{material}_Alb\.(0|[1-9][0-9]?)')
    variants = sorted((int(found[1]), offset, texture)
                      for offset, texture in zip(offsets, parse_bntx(asset.data, base), strict=True)
                      if (found := pattern.fullmatch(texture.name)))
    if len(variants) < 2 or variants[0][0] != 0 or len({item[0] for item in variants}) != len(variants):
        return None

    neutral = variants[0][2]
    def layout(texture):
        return (texture.format, texture.width, texture.height, texture.block_height_log2,
                texture.tile_mode, texture.layers, texture.depth, texture.samples)

    if any(layout(texture) != layout(neutral) for _, _, texture in variants):
        return None
    width, height = neutral.width, neutral.height
    if neutral.format not in (0x1a06, 0x2006) or (width, height) != (256, 128):
        return None
    size = (width // 4) * (height // 4) * neutral.bpb
    frames = []
    parts = {part.texture: base_mesh}
    for ordinal, offset, texture in variants:
        start = texture.mip_offsets[0]
        key = (layout(texture), asset.data[start:start + size])
        if len(key[1]) != size or size > texture.image_size:
            raise ValueError(f'truncated NPC albedo {texture.name}')
        if ordinal == 0:
            texels.setdefault(key, part.texture)
            index = part.texture
        else:
            index = texels.get(key)
            if index is None:
                index = len(textures)
                texels[key] = index
                textures.append(PLACEHOLDER_TEXTURE if stream else decode_albedo(texture, untiler))
        if index not in parts:
            parts[index] = len(meshes)
            meshes.append(replace(part, texture=index))
        frames.append(dict(ordinal=ordinal, texture_info=offset, mesh=parts[index]))
    return dict(material=material, material_index=material_index, bntx=base - model, variants=frames)
