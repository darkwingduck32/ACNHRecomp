"""Import evaluated structures, props and characters from local BFRES assets."""
from dataclasses import replace
import re

from tools.maxwell.bntx import find_textures

from ..albedo import load_albedo
from ..bfres_geometry import GeometryError, _Bfres, _resource_member
from ..snapshot import Mesh, SkinInfluence
from ..tree_capture.canopy import _untile_base, render_info
from ..tree_capture.foreground_assets import RENDER_FIELDS, SUFFIX
from .asset_recipe import PLACEHOLDER_SKIN, PLACEHOLDER_TEXTURE, section_geometry
from .materials import LOCALIZED_SIGN_ALBEDOS, constant_glass_rgb, glass_back_front_only, is_alpha_blend, with_opacity
from .npc_expressions import append_expression
from .room_assets import FACILITY_MAP_MATERIALS, placements
from .skin import IDENTITY, matrix_bindings, vertex_influences
from .villagers import NPC_BODY, NPC_OUTFIT
from .visibility import section_visibility


FAMILIES = ('Strc', 'Bridge', 'Slope', 'Plaza', 'EvtobjBbs', 'EvtobjLamp', 'Ftr', 'Npc')
FACILITY_FAMILIES = ('Idr', 'Ftr', 'Npc')
FACILITY_SHELLS = frozenset(
    ('IdrAirPort00', 'IdrMarket01', 'IdrMarket02', 'IdrOffice01', 'IdrOfficeDemo01', 'IdrTailor00'))
HIDDEN_MATERIALS = {'mCapVis', 'mOutside', 'mShadow', 'mWinterSnow'}
ARCHIVE_OPEN = re.compile(r'OpenFile\(content:/Model/([A-Za-z0-9_]+)\.Nin_NX_NVN\.zs, \d+\) -> \d+')
NPC_GARMENT = re.compile(r'NpcSp(Tops|Bottoms)([A-Z][a-z]{2})([A-Za-z0-9]+)')


def append_field_assets(scene, capture, romfs, untiler, open_log, *, facility=False, expression_texels=None,
                        model_visibility=False, stream=False):
    directory = romfs / 'Model'
    opened = set(ARCHIVE_OPEN.findall(open_log.read_text(encoding='utf-8', errors='replace')))
    poses = placements(capture)
    shell = None
    if facility:
        shells = FACILITY_SHELLS.intersection(pose.name for pose in poses)
        if len(shells) != 1:
            raise ValueError('the capture must contain one supported evaluated facility shell')
        shell, = shells
        if shell not in opened:
            raise ValueError('the resource log does not contain the evaluated facility shell')
    meshes, textures = list(scene.meshes), list(scene.textures)
    resources, maps, slots = {}, {}, {}
    entries, skipped = {}, {}

    def archive(name):
        return directory / (name + SUFFIX)

    def locate(name):
        # Several variants and moving door models share their parent's archive.
        candidates = sorted((item for item in opened | {name} if name.startswith(item)),
                            key=lambda item: (-len(item), item))
        for item in candidates:
            if not archive(item).is_file():
                continue
            if item not in resources:
                resources[item] = _Bfres(_resource_member(archive(item), 'output.bfres'))
            if name in resources[item].model_names():
                return item, resources[item]
        raise GeometryError('no observed archive contains the named model')

    def texture_maps(name):
        if name not in maps:
            maps[name] = {texture.name: texture for texture in find_textures(str(archive(name)))}
        return maps[name]

    def texture_source(owner, reference):
        if reference.startswith(('mReBody_', 'mReFabric_')):
            variant = owner + reference.split('_', 1)[0][1:]
            candidates = [item for item in sorted(opened) if item.startswith(variant)
                          and reference in texture_maps(item)]
            if candidates:
                return candidates[0] if len(candidates) == 1 else None
        if reference in texture_maps(owner):
            return owner
        if facility and (garment := NPC_GARMENT.fullmatch(owner)):
            kind, character, style = garment.groups()
            stem = ('TopsTexTop' if kind == 'Tops' else 'BottomsTex') + style + character
            options = [name for name in opened if name.startswith(stem) and
                       re.fullmatch(r'[0-9]{2}', name[len(stem):]) and reference in texture_maps(name)]
            if options:
                return options[0] if len(options) == 1 else None
        sidecar = owner + '_Tex_' + reference
        if facility and sidecar in opened and reference in texture_maps(sidecar):
            return sidecar
        candidates = [item for item in (owner + '_USen', 'BridgeShareTexture', 'StrcShareTexture')
                      if item in opened and reference in texture_maps(item)]
        return candidates[0] if len(candidates) == 1 else None

    def add_texture(color, mask, tint):
        key = color, mask, tint
        if key not in slots:
            decoded = PLACEHOLDER_TEXTURE if stream else load_albedo(archive(color[0]), color[1], untiler) if color else None
            if mask and not stream:
                opacity = _untile_base(texture_maps(mask[0])[mask[1]], untiler)
                decoded = with_opacity(decoded, opacity, tint)
            slots[key] = len(textures)
            textures.append(decoded)
        return slots[key]

    observed = {}
    families = FACILITY_FAMILIES if facility else FAMILIES
    for pose in poses:
        if facility and pose.name == 'FtrClearModel':
            continue  # Resident Services evaluates placement markers that the primary color pass hides.
        if stream and (NPC_BODY.fullmatch(pose.name) or NPC_OUTFIT.fullmatch(pose.name)):
            continue
        if pose.name.startswith(families):
            observed.setdefault(pose.name, set()).add(pose.bone_count)
    for name, bone_counts in sorted(observed.items()):
        try:
            owner, asset = locate(name)
            model = asset.model(name)
            skeleton = asset.u64(model + 24)
            asset.extent(skeleton, 64, 'field model skeleton')
            bones = asset.u16(skeleton + 56)
            if asset.data[skeleton:skeleton + 4] != b'FSKL' or bone_counts != {bones}:
                raise GeometryError('authored skeleton differs from the observed model')
        except (OSError, ValueError) as error:
            skipped[name] = str(error)
            continue

        sections, parts, facial_materials = [], [], []
        visibility = []
        bindings = []
        source_bindings = None
        for section in asset.sections(name):
            if (not section.mesh_count or section.material in HIDDEN_MATERIALS or
                    (facility and section.material in FACILITY_MAP_MATERIALS) or
                    (not model_visibility and section.material == 'mBeak' and
                     section.name.startswith(('FaceBad', 'FaceGood')))):
                continue
            shape = asset.named_record(asset.u64(model + 40), asset.u16(model + 106), 96,
                                       b'FSHP', section.name)
            material = asset.u64(model + 56) + 168 * asset.u16(shape + 82)
            state = render_info(asset, material, RENDER_FIELDS)
            mode = state.get('gsys_render_state_mode')
            try:
                blend = mode == 'translucent' and is_alpha_blend(asset, material)
                if mode not in ('opaque', 'mask') and not blend:
                    continue
                refs = asset.material_textures(model, shape, section.material)
                color = next((ref for ref in refs if re.search(r'_Alb(?:Gry|\.\d+)?$', ref)), None)
                mask = next((ref for ref in refs if re.search(r'_OP(?:\.\d+)?$', ref)), None)
                color_archive = texture_source(owner, color) if color else None
                mask_archive = texture_source(owner, mask) if mask else None
                if (stream and owner.startswith('Strc') and color in LOCALIZED_SIGN_ALBEDOS and
                        color_archive == owner + '_USen'):
                    continue
                tint = constant_glass_rgb(asset, material) if blend and mask_archive and color is None else None
                if (not color_archive and tint is None) or (mask and not mask_archive) or (blend and not mask):
                    raise GeometryError('no unique authored color or opacity texture: ' + ', '.join(refs))
                cutoff = state.get('gsys_alpha_test_value') if mode == 'mask' else None
                if mode == 'mask' and (not mask or not isinstance(cutoff, (int, float)) or
                                       not 0 <= cutoff <= 1 or state.get('gsys_alpha_test_func') != 'gequal'):
                    raise GeometryError('unsupported alpha test')
                glass_back = color_archive is not None and mode == 'opaque' and glass_back_front_only(asset, material)
                if glass_back:
                    cutoff = 0.0
                positions, indices, uv, triangles = section_geometry(asset, name, section.name, shape, True, stream)
                skin = ()
                joint = asset.u16(shape + 84)
                if joint >= bones:
                    raise GeometryError('invalid shape bone')
                if asset.data[shape + 90]:
                    if source_bindings is None:
                        source_bindings = matrix_bindings(asset, skeleton)
                    # Preserve the authored shader indices at the start of the shared palette.
                    if not bindings:
                        bindings.extend(source_bindings)
                    skin = PLACEHOLDER_SKIN if stream else vertex_influences(asset, shape, len(source_bindings))
                elif joint:
                    if source_bindings is None:
                        try:
                            source_bindings = matrix_bindings(asset, skeleton)
                        except GeometryError:
                            source_bindings = ()
                        bindings.extend(source_bindings)
                    bind = (joint, IDENTITY)
                    if bind not in bindings:
                        if len(bindings) == 256:
                            raise GeometryError('too many distinct bone bindings')
                        bindings.append(bind)
                    weight = SkinInfluence((bindings.index(bind), 0, 0, 0), (255, 0, 0, 0))
                    skin = (weight,) * len(positions)
                color_source = (color_archive, color) if color_archive else None
                mask_source = (mask_archive, mask) if mask_archive else None
                rule = section_visibility(asset, model, skeleton, shape) if model_visibility else None
                texture = add_texture(color_source, mask_source, tint)
                if (expression_texels is not None and name.startswith('Npc') and not mask_source and
                        color_source == (owner, f'{section.material}_Alb.0')):
                    facial_materials.append((len(parts), section.material, asset.u16(shape + 82)))
                parts.append(Mesh(positions, indices, uv, texture, cutoff,
                                  skin=skin, joint_count=len(bindings) if skin else 0, alpha_blend=blend,
                                  vertex_coverage=(1.0,) * len(positions) if glass_back else (), front_faces_only=glass_back))
                sections.append(dict(shape=section.name, color=color_source, opacity=mask_source,
                                     triangles=triangles, posed=bool(skin),
                                     alpha_blend=blend))
                if tint is not None:
                    sections[-1]['tint'] = tint
                if rule is not None:
                    visibility.append(rule)
            except (OSError, ValueError) as error:
                sections.append(dict(shape=section.name, omitted=str(error)))
        if parts:
            flags = [int(bool(mesh.skin)) for mesh in parts]
            entry = dict(archive=owner, first_mesh=len(meshes), mesh_count=len(parts), bones=bones, wall=False,
                         outdoor=not facility, sections=sections)
            if any(flags):
                entry.update(skin_meshes=flags, bindings=bindings)
            if visibility:
                entry.update(visibility=visibility, resource_shapes=asset.u16(model + 106))
            entries[name] = entry
            meshes.extend(replace(mesh, joint_count=len(bindings)) if mesh.skin else mesh for mesh in parts)
            animations = []
            for section, material, material_index in facial_materials:
                base_mesh = entry['first_mesh'] + section
                animation = append_expression(asset, model, material, material_index, meshes[base_mesh], base_mesh,
                                              meshes, textures, expression_texels, untiler, stream=stream)
                if animation is not None:
                    animations.append(dict(section=section, **animation))
            if animations:
                entry['expressions'] = animations
        else:
            skipped[name] = sections or 'no supported visible model sections'
    if not entries:
        raise ValueError('no model sections resolved from the observed resources')
    report = dict(
        frame=capture.frame, first_mesh=len(scene.meshes), mesh_count=len(meshes) - len(scene.meshes),
        entries=entries, skipped=skipped)
    if shell is not None:
        if shell not in entries or not any('triangles' in part and
                                           part['color'][1] in ('mFloor_Alb', 'mGround_Alb')
                                           for part in entries[shell]['sections']):
            raise ValueError('the evaluated facility shell has no supported floor')
        report['shell'] = shell
        report['first_texture'] = len(scene.textures)
        report['texture_count'] = len(textures) - len(scene.textures)
    return replace(scene, meshes=tuple(meshes), textures=tuple(textures)), report
