"""Keep authored world model recipes while omitting their converted meshes and textures."""
import json

from tools.maxwell.bntx import find_textures

from ..albedo import decode_albedo
from ..bfres_geometry import _Bfres, _resource_member
from ..snapshot import FoliageTextures, Instance, Mesh, Scene, SkinInfluence
from ..tree_capture.canopy import _untile_base
from ..tree_capture.foreground_assets import SUFFIX, decode_foreground_texture
from .materials import with_opacity
from .skin import IDENTITY, matrix_bindings, vertex_influences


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
                if 'tint' in section:
                    recipes[slot]['tint'] = section['tint']
                if mesh.front_faces_only:
                    recipes[slot]['front_faces_only'] = True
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
    gradient = recipe.get('gradient')
    channel = recipe.get('channel')
    tint = recipe.get('tint')
    if tint is not None:
        tint = tuple(tint)
        if (color or not opacity or not recipe['blend'] or len(tint) != 3 or
                any(type(channel) is not int or not 0 <= channel <= 255 for channel in tint)):
            raise ValueError('invalid streamed glass tint')
    if opacity and not color and tint is None:
        raise ValueError('a streamed model mask requires a color map or authored tint')
    textures = ()
    foliage = None
    if tint is not None:
        key = tuple(opacity), tint
        if key not in materials:
            materials[key] = (with_opacity(None, _untile_base(source(opacity), untiler), tint),)
        textures = materials[key]
    elif color:
        material = bool(recipe.get('foreground')), tuple(color), tuple(opacity or ()), tuple(gradient or ()), channel
        if material not in materials:
            if gradient:
                gray = decode_foreground_texture(source(color), untiler, channel=channel)
                grade = decode_foreground_texture(source(gradient), untiler, gradient=True)
                mask = (decode_foreground_texture(source(opacity), untiler),) if opacity else ()
                materials[material] = (gray, grade, *mask)
            elif recipe.get('foreground'):
                mask = source(opacity) if opacity else None
                materials[material] = (decode_foreground_texture(source(color), untiler, mask=mask),)
            else:
                rgba = decode_albedo(source(color), untiler)
                if opacity:
                    rgba = with_opacity(rgba, _untile_base(source(opacity), untiler))
                materials[material] = (rgba,)
        textures = materials[material]
        if gradient:
            foliage = FoliageTextures(0, 1, 2 if opacity else None)
    geometry = asset.decode(name, recipe['shape'], 0, with_texcoords=bool(textures))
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
    indices = geometry.indices
    faces = recipe.get('blend_faces')
    if faces in ('back', 'both'):
        # The straight-alpha pipeline culls back faces. Preserve authored triangle order for either side.
        triangles = zip(indices[::3], indices[1::3], indices[2::3], strict=True)
        if faces == 'back':
            indices = tuple(index for a, b, c in triangles for index in (a, c, b))
        else:
            indices = tuple(index for a, b, c in triangles for index in (a, b, c, a, c, b))
    mesh = Mesh(geometry.positions, indices, geometry.texcoords, 0 if textures and not foliage else None,
                recipe['cutoff'], skin=skin, joint_count=joints, foliage=foliage, alpha_blend=recipe['blend'],
                vertex_coverage=(1.0,) * len(geometry.positions) if recipe.get('front_faces_only') else (),
                front_faces_only=recipe.get('front_faces_only', False))
    instance = Instance(0, (1, 1, 1, 1), IDENTITY, 0 if joints else None, 0.5 if foliage else None)
    camera = (*IDENTITY, 0, 0, 0, 1)
    return Scene(1, 1, camera, (mesh,), (instance,), textures,
                 bone_palette=(IDENTITY,)*joints)
