"""Compile the standard Island Designer paths from local BFRES resources."""
from dataclasses import replace

from tools.maxwell.bntx import find_textures

from ..albedo import load_albedo
from ..bfres_geometry import _Bfres, _resource_member
from ..hud_capture.minimap import read_unit_models
from ..player_capture.cap import load_bc7_albedo
from ..snapshot import Mesh, Texture
from ..tree_capture.canopy import _untile_base


FAMILIES = ('Brick', 'DarkSoil', 'FanPattern', 'Sand', 'Soil', 'Stone', 'Tile', 'Wood')


def road_family(name):
    return next((family for family in FAMILIES if name.startswith('Road' + family)), None)


def selected_roads(tiles, models):
    selectors = {(tile.road_model, tile.road_variation) for tile in tiles if tile.road_model}
    return {selector << 16 | variation: family for selector, variation in selectors
            if (family := road_family(models.get(selector, ''))) is not None}


def append_roads(scene, romfs, untiler, *, selected=None):
    from PIL import Image

    model_root = romfs / 'Model'
    shared = model_root / 'FldUnit.Nin_NX_NVN.zs'
    maps = {texture.name: texture for texture in find_textures(str(shared))}
    selectors = read_unit_models((romfs / 'Bcsv/FieldLandMakingUnitModelParam.bcsv').read_bytes())
    keys = {name: selector for selector, name in selectors.items() if name.startswith('Road')}
    if selected is not None:
        keys = {name: selector for name, selector in keys.items() if selector in {key >> 16 for key in selected}}
    meshes, textures, entries = list(scene.meshes), list(scene.textures), {}
    for family in FAMILIES:
        if selected is not None and not any(name.startswith(f'Road{family}') for name in keys):
            continue
        archive = model_root / f'FldUnitRoad{family}.Nin_NX_NVN.zs'
        material = f'mRoad{family}'
        color = material + '_Alb'
        if color in maps:
            texture = load_albedo(shared, color, untiler)
            texture_names = [color]
        else:
            mix_name, gradient_name = material + '_Mix', material + '_Grd'
            mix = maps[mix_name]
            gradient = _untile_base(maps[gradient_name], untiler)
            values = load_bc7_albedo(shared, untiler, mix_name, (mix.width, mix.height),
                                     format_code=0x2001, levels=mix.levels).getchannel('R')
            # The native base material uses a fixed row of the authored gradient.
            ramp = gradient.crop((0, 0, gradient.width, 1)).resize((256, 1), Image.Resampling.BILINEAR)
            rgb = Image.merge('RGBA', tuple(values.point(ramp.getchannel(channel).getdata())
                                            for channel in ('R', 'G', 'B', 'A')))
            texture = Texture(rgb.width, rgb.height, rgb.tobytes())
            texture_names = [mix_name, gradient_name]
        texture_slot = len(textures)
        textures.append(texture)

        asset = _Bfres(_resource_member(archive, 'output.bfres'))
        for name in asset.model_names():
            family_name, _, variation = name.rpartition('_')
            selector = keys.get(family_name)
            if selector is None or not variation.isdecimal():
                continue
            key = selector << 16 | int(variation)
            if selected is not None and key not in selected:
                continue
            sections = [section for section in asset.sections(name) if section.material == material]
            if len(sections) != 1 or sections[0].mesh_count != 1:
                raise ValueError(f'expected one authored road surface for {name}')
            shape = sections[0].name
            geometry = asset.decode(name, shape, 0, with_texcoords=True)
            if any(reference not in geometry.texture_names for reference in texture_names):
                raise ValueError(f'the authored material maps differ for {name}')
            if key in entries:
                raise ValueError(f'duplicate authored path selector {key:#x}')
            entries[key] = dict(mesh=len(meshes), name=name, family=family, texture=texture_names, shape=shape)
            meshes.append(Mesh(geometry.positions, geometry.indices, geometry.texcoords, texture_slot))
    if not entries and selected is None:
        raise ValueError('no standard path models resolved')
    return replace(scene, meshes=tuple(meshes), textures=tuple(textures)), dict(
        first_mesh=len(scene.meshes), mesh_count=len(entries), entries=entries,
    )
