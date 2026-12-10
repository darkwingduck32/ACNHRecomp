"""Keep authored world model recipes while omitting their converted meshes and textures."""
import json

from tools.maxwell.bntx import find_textures

from ..albedo import decode_albedo
from ..bfres_geometry import _Bfres, _resource_member
from ..snapshot import Instance, Mesh, Scene, SkinInfluence, Texture
from ..tree_capture.canopy import _untile_base
from ..tree_capture.foreground_assets import SUFFIX
from .skin import IDENTITY, matrix_bindings, vertex_influences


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


def world_recipes(scene, room, field, facilities):
    recipes = {}
    for group in (room, field, *facilities):
        if not group:
            continue
        for name, model in group['entries'].items():
            archive = model.get('archive', name)
            rendered = [section for section in model['sections'] if 'triangles' in section]
            if len(rendered) != model['mesh_count']:
                raise ValueError(f'invalid mesh recipe count for {name}')
            for offset, section in enumerate(rendered):
                slot = model['first_mesh'] + offset
                mesh = scene.meshes[slot]
                recipes[slot] = dict(archive=archive, model=name, shape=section['shape'], color=section['color'],
                                     opacity=section['opacity'], joints=mesh.joint_count, cutoff=mesh.alpha_cutoff,
                                     blend=mesh.alpha_blend, bindings=model.get('bindings', ()))
            for expression in model.get('expressions', ()):
                first = model['first_mesh'] + expression['section']
                for variant in expression['variants']:
                    slot = variant['mesh']
                    if slot == first or slot in recipes:
                        continue
                    color = archive, expression['material'] + f'_Alb.{variant["ordinal"]}'
                    recipes[slot] = dict(recipes[first], color=color)
    return recipes


def write_world_recipes(recipes, output):
    manifest = output / 'live-world-models.tsv'
    data = ''.join(f'{index}\t{json.dumps(recipes[index], separators=(",",":"))}\n'
                   for index in sorted(recipes)).encode('ascii')
    manifest.write_bytes(data)
    return data


def decode(recipe, directory, untiler, assets, texture_maps, materials):
    from PIL import Image

    def path(name):
        candidate = (directory / (name + SUFFIX)).resolve()
        if candidate.parent != directory:
            raise ValueError('model archive is outside the local game directory')
        return candidate

    def source(reference):
        archive = path(reference[0])
        if archive not in texture_maps:
            texture_maps[archive] = tuple(find_textures(str(archive)))
        matches = [item for item in texture_maps[archive] if item.name == reference[1]]
        if len(matches) != 1:
            raise ValueError(f'expected one authored texture {reference[1]} in {archive.name}')
        return matches[0]

    archive = path(recipe['archive'])
    if archive not in assets:
        assets[archive] = _Bfres(_resource_member(archive, 'output.bfres'))
    asset = assets[archive]
    name = recipe['model']
    model = asset.model(name)
    shape = asset.named_record(asset.u64(model+40), asset.u16(model+106), 96, b'FSHP', recipe['shape'])
    color = recipe.get('color')
    opacity = recipe.get('opacity')
    if opacity and not color:
        raise ValueError('a streamed model mask requires a color map')
    texture = None
    if color:
        material = tuple(color), tuple(opacity or ())
        if material not in materials:
            rgba = decode_albedo(source(color), untiler)
            if opacity:
                image = _untile_base(source(opacity), untiler).convert('L')
                albedo = Image.frombytes('RGBA', (rgba.width, rgba.height), rgba.rgba)
                albedo = albedo.resize(image.size, Image.Resampling.BILINEAR)
                albedo.putalpha(image)
                rgba = Texture(*image.size, albedo.tobytes())
            materials[material] = rgba
        texture = materials[material]
    geometry = asset.decode(name, recipe['shape'], 0, with_texcoords=texture is not None)
    skin = ()
    joints = recipe['joints']
    if joints:
        skeleton = asset.u64(model+24)
        if asset.data[shape+90]:
            skin = vertex_influences(asset, shape, len(matrix_bindings(asset, skeleton)))
        else:
            bone = asset.u16(shape+84)
            slot = next((index for index, (parent, inverse) in enumerate(recipe['bindings'])
                         if tuple(inverse) == IDENTITY and parent == bone), None)
            if slot is None:
                raise ValueError('streamed model rigid attachment differs from its authored matrix slot')
            skin = (SkinInfluence((slot, 0, 0, 0), (255, 0, 0, 0)),) * len(geometry.positions)
    mesh = Mesh(geometry.positions, geometry.indices, geometry.texcoords, 0 if texture else None,
                recipe['cutoff'], skin=skin, joint_count=joints, alpha_blend=recipe['blend'])
    instance = Instance(0, (1, 1, 1, 1), IDENTITY, 0 if joints else None)
    camera = (*IDENTITY, 0, 0, 0, 1)
    return Scene(1, 1, camera, (mesh,), (instance,), (texture,) if texture else (),
                 bone_palette=(IDENTITY,)*joints)
