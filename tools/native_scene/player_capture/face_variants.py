"""Catalog authored face variants for a resident with witnessed base bindings."""

from dataclasses import replace
import re

from tools.maxwell.bntx import find_textures

from ..albedo import load_albedo
from ..snapshot import MAX_SNAPSHOT_TEXTURES, Texture
from .cap import load_bc7_albedo
from .expression import _fingerprint
from .eye_base import bake_eye_texture
from .mouth_base import bake_mouth_texture


def _face_mip(texture, fmt, width, levels, size):
    if (texture.format, texture.width, texture.height, texture.levels,
        texture.tile_mode, texture.layers, texture.depth, texture.samples) != (fmt, width, 128, levels, 0, 1, 1, 1):
        raise ValueError(f'unsupported authored face texture layout for {texture.name}')
    first = texture.mip_offsets[0]
    mip = bytes(texture.data[first:first + size])
    if len(mip) != size:
        raise ValueError(f'truncated authored face base mip for {texture.name}')
    return mip


def authored_pairs(textures, material):
    if material not in ('mEye', 'mMouth'):
        raise ValueError('expected an eye or mouth material')
    eye = material == 'mEye'
    width, levels, fmt = (256, 9, 0x2006) if eye else (128, 8, 0x1a06)
    roles = {'Alb': {}, 'Mix': {}}
    for texture in textures:
        match = re.fullmatch(rf'{material}_(Alb|Mix)\.([0-9]{{1,2}})', texture.name)
        if not match:
            continue
        role, suffix = match.groups()
        if suffix in roles[role]:
            raise ValueError(f'ambiguous authored face texture {texture.name}')
        code = fmt if role == 'Alb' else 0x2001
        size = width * (64 if role == 'Alb' and not eye else 128)
        roles[role][suffix] = _face_mip(texture, code, width, levels, size)
    if not roles['Alb'] or roles['Alb'].keys() != roles['Mix'].keys():
        raise ValueError(f'{material} variants do not have a complete set of authored companion maps')
    fingerprints = {}
    for suffix in sorted(roles['Alb'], key=int):
        pair = (roles['Alb'][suffix], roles['Mix'][suffix])
        key = tuple(map(_fingerprint, pair))
        if fingerprints.setdefault(key, pair) != pair:
            raise ValueError(f'ambiguous {material} face texture fingerprint')
        yield suffix, key


def append_expression_families(scene, romfs, untiler, profiles, skin_color):
    meshes, textures = list(scene.meshes), list(scene.textures)
    families = {}
    for role, material in (('mouth', 'mMouth'), ('eye', 'mEye')):
        if role not in profiles:
            continue
        profile = profiles[role]
        mesh = profiles[f'{role}_mesh']
        archive = romfs / 'Model' / profile['archive']
        variants = dict(authored_pairs(find_textures(str(archive)), material))
        suffix = profile['albedo'].rsplit('.', 1)[1]
        base = variants.pop(suffix)
        if base[0] != profile['albedo_fingerprint'] or base[1] != profile.get('mix_fingerprint', base[1]):
            raise ValueError(f'{material} base binding differs from the authored family')

        def entry(index, texture_index, suffixes, key):
            return dict(mesh=index, texture=texture_index, suffixes=suffixes,
                        albedo_fingerprint=key[0], mix_fingerprint=key[1])

        entries = {base: entry(mesh, meshes[mesh].texture, [suffix], base)}
        eye = role == 'eye'
        extent, levels = ((256, 128), 9) if eye else ((128, 128), 8)
        for suffix, key in variants.items():
            if key in entries:
                entries[key]['suffixes'].append(suffix)
                continue
            if len(textures) == MAX_SNAPSHOT_TEXTURES:
                raise ValueError('the expression families exceed the native texture catalog limit')
            albedo_name = f'{material}_Alb.{suffix}'
            mix_name = f'{material}_Mix.{suffix}'
            mix = load_bc7_albedo(archive, untiler, mix_name, extent, format_code=0x2001, levels=levels)
            if eye:
                image = load_bc7_albedo(archive, untiler, albedo_name, extent, levels=levels)
                baked = bake_eye_texture(Texture(*extent, image.tobytes()), mix.getchannel('R').tobytes(),
                                         skin_color, profile['iris_rgba'][:3])
            else:
                albedo = load_albedo(archive, albedo_name, untiler)
                baked = bake_mouth_texture(albedo, mix.getchannel('R').tobytes(), skin_color)
            entries[key] = entry(len(meshes), len(textures), [suffix], key)
            meshes.append(replace(meshes[mesh], texture=len(textures)))
            textures.append(baked)
        families[role] = list(entries.values())
    return replace(scene, meshes=meshes, textures=textures), families


def cpp_expression_families(families):
    lines = ['#define NX_PLAYER_CATALOG_EXPRESSION_FAMILIES']
    for role in ('mouth', 'eye'):
        entries = families.get(role, ())
        lines.append(f'inline constexpr std::array<FaceVariant, {len(entries)}> {role}_variants{{{{')
        for item in entries:
            lines.append(f'    {{0x{item["albedo_fingerprint"]:016x}ull, '
                         f'0x{item["mix_fingerprint"]:016x}ull, {item["mesh"]}u}},')
        lines.append('}};')
    return '\n'.join(lines)


def expression_tail(metadata, mesh_end):
    """Check the appended expression ranges before validating the earlier slots."""
    families = metadata.get('expression_families', {})
    texture_count = metadata['texture_count']
    if not families:
        return mesh_end, texture_count
    error = 'The resident expression variant ranges differ from the catalog'
    if any(role not in ('eye', 'mouth') or not entries or role not in metadata
           for role, entries in families.items()):
        raise ValueError(error)
    variants = [item for entries in families.values() for item in entries[1:]]
    first_texture = texture_count - len(variants)
    if first_texture < 0:
        raise ValueError(error)
    for role, entries in families.items():
        profile = metadata[role]
        base = entries[0]
        keys = {(item['albedo_fingerprint'], item['mix_fingerprint']) for item in entries}
        if (base['mesh'] != metadata[f'{role}_mesh'] or not 0 <= base['mesh'] < mesh_end or
                not 0 <= base['texture'] < first_texture or base['albedo_fingerprint'] != profile['albedo_fingerprint'] or
                base['mix_fingerprint'] != profile.get('mix_fingerprint', base['mix_fingerprint']) or
                len(keys) != len(entries) or any(not 0 <= value < 1 << 64 for key in keys for value in key)):
            raise ValueError(error)
    ordered = sorted((item['mesh'], item['texture']) for item in variants)
    if ordered != [(mesh_end + i, first_texture + i) for i in range(len(variants))]:
        raise ValueError(error)
    return mesh_end + len(variants), first_texture
