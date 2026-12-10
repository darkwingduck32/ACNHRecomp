"""Load the proven worn shirt using its native world palette and exact item maps."""
from pathlib import Path

from tools.maxwell.bntx import find_textures

from ..bfres_geometry import GeometryError, _Bfres, _resource_member
from ..snapshot import Texture
from ..tree_capture.canopy import _assignments, _dictionary_names, _render_state, _untile_base
from .body import _smooth_part
from .cap import load_bc7_albedo
from .item_asset import item_asset_name
from .selection import select_equipment


def pack_opacity(color, opacity):
    from PIL import Image

    if color.mode != 'RGBA' or opacity.mode != 'L':
        raise ValueError('expected RGBA shirt albedo and single-channel opacity')
    image = color.convert('RGB').resize(opacity.size, Image.Resampling.BILINEAR).convert('RGBA')
    image.putalpha(opacity)
    return Texture(image.width, image.height, image.tobytes())


def load_player_tops(capture, game_root: Path, untiler: Path, *, bone_palette=None):
    return _load_masked_clothing(
        capture, game_root, untiler, 'tops', 12115, 'PlayerTopsTopTshirtsH',
        'TopsTexTopTshirtsHHellofr0', 'mTops', (20, 16, 0), (320, 320), (256, 256),
        bone_palette=bone_palette,
    )


def _load_masked_clothing(capture, game_root, untiler, kind, item_id, name, texture_name,
                          material_name, skeleton, color_size, mask_size, *, bone_palette):
    worn = [item for item in select_equipment(capture) if item.kind == kind]
    if len(worn) != 1 or worn[0].item_words != (item_id, 0):
        raise ValueError(f'expected the verified worn {kind} and base variant')
    if item_asset_name(game_root, item_id) != texture_name:
        raise ValueError(f'unexpected {kind} item texture archive')
    parts = [part for part in worn[0].assembly.parts if part.name == name]
    bone_count = skeleton[0]
    if len(parts) != 1 or len(parts[0].bones) != bone_count:
        raise ValueError(f'expected the verified {kind} model and complete native palette')
    asset = _Bfres(_resource_member(game_root / f'Model/{name}.Nin_NX_NVN.zs', 'output.bfres'))
    model = asset.model(name)
    section = f'Body__{material_name}'
    shape = asset.named_record(asset.u64(model + 40), asset.u16(model + 106), 96, b'FSHP', section)
    textures = asset.material_textures(model, shape, material_name)
    material = asset.u64(model + 56) + 168 * asset.u16(shape + 82)
    state = _render_state(asset, material)
    assign = asset.u64(material + 32)
    asset.extent(assign, 64, 'clothing shader assignment')
    shader_samplers = _assignments(asset, asset.u64(assign + 32), asset.u64(assign + 40))
    samplers = _dictionary_names(asset, asset.u64(material + 72))
    bindings = dict(zip(samplers, textures))
    options = _assignments(asset, asset.u64(assign + 48), asset.u64(assign + 56))
    if (len(samplers) != len(textures)
            or bindings.get(shader_samplers.get('_a0')) != f'{material_name}_Alb'
            or bindings.get(shader_samplers.get('_op0')) != f'{material_name}_OP'
            or any(options.get(key) != '0' for key in ('albed_texcoord', 'opacity_texcoord', 'tex_coord0_uv'))):
        raise GeometryError('unexpected clothing color, opacity or UV assignment')
    archive = game_root / f'Model/{texture_name}.Nin_NX_NVN.zs'
    color = load_bc7_albedo(archive, untiler, f'{material_name}_Alb', color_size)
    masks = [tex for tex in find_textures(str(archive)) if tex.name == f'{material_name}_OP']
    if len(masks) != 1 or (masks[0].format, masks[0].width, masks[0].height, masks[0].levels) != (0x1D01, *mask_size, 9):
        raise ValueError('unexpected authored clothing opacity layout')
    opacity = _untile_base(masks[0], untiler)
    packed = pack_opacity(color, opacity)
    cutoff = state['gsys_alpha_test_value']
    geometry, mesh, instance = _smooth_part(
        asset, name, section, parts[0].bones, skeleton, textured=True,
        alpha_cutoff=cutoff, bone_palette=bone_palette,
    )
    return mesh, instance, packed, dict(
        frame=capture.frame, model=name, shape=section, material=material_name, maps=texture_name,
        vertices=len(mesh.positions), triangles=len(geometry.indices) // 3, bones=bone_count, alpha_cutoff=cutoff,
        root=list(worn[0].assembly.world[3::4]), opacity_grid=opacity.size, albedo_grid=color.size,
        rgb_policy='authored color base mip, bilinear to opacity grid',
    )
