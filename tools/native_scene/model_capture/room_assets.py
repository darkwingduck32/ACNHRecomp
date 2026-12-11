"""Build room shell and furniture meshes from authored resources."""
from argparse import ArgumentParser
from dataclasses import dataclass, replace
from hashlib import sha256
import json
from pathlib import Path
import re

from tools.maxwell.bntx import find_textures

from ..albedo import load_albedo
from ..bfres_geometry import GeometryError, _Bfres, _resource_member
from ..camera import vulkan_view_projection
from ..capture import read_capture
from ..house_capture.door import world_matrix
from ..snapshot import Instance, Mesh, Scene, SkinInfluence, write_snapshot
from ..tree_capture.canopy import _untile_base, render_info
from ..tree_capture.foreground_assets import RENDER_FIELDS, SUFFIX, sections
from .asset_recipe import PLACEHOLDER_SKIN, PLACEHOLDER_TEXTURE, section_geometry
from .materials import LOCALIZED_SIGN_ALBEDOS, constant_glass_rgb, glass_back_front_only, is_alpha_blend, with_opacity
from .skin import IDENTITY, matrix_bindings, vertex_influences
from .visibility import section_visibility


MODEL_NAME = re.compile(r'[a-zA-Z0-9_]{1,63}')
ROOM_WALL = ('RoomMdlWall', 'RoomMdlWindow', 'RoomMdlCurtain')
ROOM_ROOT = ('RoomMdlFloor', 'RoomMdlStairs', *ROOM_WALL, 'Ftr', 'Furniture')
STANDARD_SHELL = re.compile(
    r'RoomMdl(?:Floor(?:4|6|8|10)x(?:4|6|8|10)|Arch|Stairs(?:Both|Down|Nml(?:Up)?|Up)'
    r'|Entrance(?:Both|Down|Nml(?:Up)?|Up)(?:2m|4m)|Window(?:Wall)?(?:Arch|Circle|Square)[A-Za-z0-9]+)')
DUMMY_ALBEDO = {'mDummyWall_Alb': 'RoomTexWall', 'mDummyFloor_Alb': 'RoomTexFloor',
                'mDummyStairs_Alb': 'RoomTexStairs', 'mDummyCurtain_Alb': 'RoomTexCurtain',
                'mDummyArch_Alb': 'RoomTexArch', 'mDummyLanding_Alb': 'RoomTexLanding'}
FACILITY_MAP_MATERIALS = {'mAirportMap', 'mOfficeMap', 'mTailorMap', 'mWallMap'}
VIEW_SITE, PROJECTION_SITES = 0x374B944, (0x37E567C, 0x3883AB0)


@dataclass(frozen=True)
class ModelPose:
    wrapper: int
    name: str
    model: tuple[float, ...]
    bone_count: int


def placements(capture):
    poses = {}
    conflicts = set()
    for row in capture.rows:
        if row.kind != 91 or row.frame != capture.frame:
            continue
        wrapper, resource, skeleton, site, bone_count, reserved = row.fields
        name = row.words[64:].split(b'\0', 1)[0].decode('ascii')
        if (not all((wrapper, resource, skeleton, bone_count)) or site != 0x38D6DAC or
                row.subtype or reserved or not MODEL_NAME.fullmatch(name)):
            raise ValueError('malformed observed model pose')
        pose = ModelPose(wrapper, name, world_matrix(row.floats(0, 16)), bone_count)
        if poses.setdefault(wrapper, pose) != pose:
            conflicts.add(wrapper)
    return tuple(pose for wrapper, pose in sorted(poses.items()) if wrapper not in conflicts)


def room_camera(capture):
    rows = [row for row in capture.rows if row.frame == capture.frame]
    views = {row.floats(0, 12) for row in rows if row.kind == 3 and row.fields[2] == VIEW_SITE}
    projections = {row.floats(0, 16) for row in rows if row.kind == 4 and row.fields[2] in PROJECTION_SITES
                   and row.floats(17, 1) == (100000,) and abs(row.floats(22, 1)[0] - 16 / 9) < 1e-5}
    if len(views) != 1 or len(projections) != 1:
        raise ValueError('expected a unique primary room camera and widescreen projection')
    view, = views
    projection, = projections
    eye = tuple(-sum(view[row * 4 + col] * view[row * 4 + 3] for row in range(3)) for col in range(3))
    return vulkan_view_projection(view, projection), eye


def front_wall(model, eye):
    return sum(model[i + 2] * (eye[i // 4] - model[i + 3]) for i in (0, 4, 8)) < 0


def visible_room_meshes(entry, near_side):
    first = entry['first_mesh']
    count = entry['mesh_count']
    if near_side:
        count = 0 if entry['wall'] else entry.get('wall_start', count)
    return range(first, first + count)


def opened_archives(log):
    # Loading the floor starts a color/material group. Keep later room-specific variant opens.
    text = log.read_text(encoding='utf-8', errors='replace')
    start = text.rfind('OpenFile(content:/Model/RoomTexShareTexture')
    if start < 0:
        raise ValueError('the stock route did not report a room archive load')
    return set(re.findall(r'OpenFile\(content:/Model/([A-Za-z0-9_]+)\.Nin_NX_NVN\.zs,', text[start:]))


def append_room_assets(scene, capture, romfs, untiler, log, *, shell_family=False, skin=False, model_visibility=False,
                       stream=False):
    observed = {pose.name: pose.bone_count for pose in placements(capture)
                if (pose.name.startswith(ROOM_ROOT) or (shell_family and STANDARD_SHELL.fullmatch(pose.name)))
                and not pose.name.startswith('RoomMdlFloorCover')}
    if not any(name.startswith('RoomMdlFloor') for name in observed) or 'RoomMdlWall' not in observed:
        raise ValueError('the selected frame has no evaluated room shell')
    opened = opened_archives(log)
    additional = []
    if shell_family:
        names = (path.name.removesuffix(SUFFIX) for path in (romfs / 'Model').glob('RoomMdl*' + SUFFIX))
        additional = sorted(name for name in names if STANDARD_SHELL.fullmatch(name) and name not in observed)
    scene, report = _append_models(scene, observed, additional, romfs, untiler, opened,
                                   skin=skin, model_visibility=model_visibility, stream=stream)
    entries = report['entries']
    if not any(name.startswith('RoomMdlFloor') for name in entries) or 'RoomMdlWall' not in entries:
        raise ValueError('could not decode an authored room shell')
    if shell_family:
        report['additional_shell_models'] = [name for name in additional if name in entries]
    return scene, report


def _append_models(scene, observed, additional, romfs, untiler, opened, *,
                   skin=False, model_visibility=False, furniture_archive=None, field=False, stream=False,
                   color_overrides=None, room_shape=None, shape_mask=None, require_identity_root=True,
                   albedo_masks=(), texture_archives=None):
    directory = romfs / 'Model'
    first_mesh = len(scene.meshes)
    textures = list(scene.textures)
    meshes = list(scene.meshes)
    slots, sources = {}, {}
    color_overrides = color_overrides or {}
    texture_archives = texture_archives or {}

    def asset_textures(archive):
        if archive not in sources:
            sources[archive] = {item.name: item for item in find_textures(str(directory / (archive + SUFFIX)))}
        return sources[archive]

    def resolve(model, texture):
        owner = furniture_archive or model
        if (owner, texture) in color_overrides:
            return owner, texture
        if texture in texture_archives:
            return texture_archives[texture], texture
        # A witnessed remake overrides the base texture in the furniture archive.
        remake = re.match(r'm(ReBody|ReFabric)_', texture)
        if furniture_archive and remake:
            matches = [name for name in opened if name.startswith(owner + remake[1])]
            if matches:
                match, = matches
                return (match, texture) if texture in asset_textures(match) else None
        if texture in asset_textures(owner):
            return owner, texture
        if field:
            shared = ('IdrShareTexture',) if owner.startswith('Idr') else ('BridgeShareTexture', 'StrcShareTexture')
            locale = () if owner.startswith('Strc') and texture in LOCALIZED_SIGN_ALBEDOS else (owner + '_USen',)
            for candidate in (owner + '_Tex_' + texture, *locale, *shared):
                if (directory / (candidate + SUFFIX)).is_file() and texture in asset_textures(candidate):
                    return candidate, texture
        if texture in DUMMY_ALBEDO:
            families = (DUMMY_ALBEDO[texture],)
            if room_shape is not None and texture == 'mDummyLanding_Alb':
                families += ('RoomTexWall',)
            matches = [name for name in opened if name.startswith(families)]
            if len(matches) == 1 and matches[0] + '_Alb' in asset_textures(matches[0]):
                return matches[0], matches[0] + '_Alb'
        if room_shape is not None and texture in asset_textures('RoomTexShareTexture'):
            return 'RoomTexShareTexture', texture
        remake = re.match(r'm(ReBody|ReFabric)_', texture)
        if remake:
            matches = [name for name in opened if name.startswith(model + remake[1])]
            if len(matches) == 1 and texture in asset_textures(matches[0]):
                return matches[0], texture

    def add(color, opacity, tint):
        key = color, opacity, tint
        if key not in slots:
            decoded = PLACEHOLDER_TEXTURE if stream else color_overrides.get(color)
            if decoded is None and color:
                archive, name = color
                decoded = load_albedo(directory / (archive + SUFFIX), name, untiler)
            if opacity and not stream:
                mask_archive, mask_name = opacity
                mask = _untile_base(asset_textures(mask_archive)[mask_name], untiler)
                decoded = with_opacity(decoded, mask, tint)
            slots[key] = len(textures)
            textures.append(decoded)
        return slots[key]

    entries, skipped = {}, {}
    for name in [*sorted(observed), *additional]:
        archive = directory / ((furniture_archive or name) + SUFFIX)
        if not archive.is_file():
            skipped[name] = 'no matching local model archive'
            continue
        try:
            asset = _Bfres(_resource_member(archive, 'output.bfres'))
            model = asset.model(name)
            skeleton = asset.u64(model + 24)
            asset.extent(skeleton, 64, 'room skeleton')
            bones = asset.u16(skeleton + 56)
            if name in observed and observed[name] != bones:
                raise GeometryError('authored room skeleton differs from the observed skeleton')
            attachments = skin and furniture_archive is not None
            model_sections = tuple(sections(asset, name, include_skin=skin, include_attachments=attachments,
                                            require_identity_root=require_identity_root and not field))
            source_bindings = None
        except GeometryError as error:
            skipped[name] = str(error)
            continue
        first = len(meshes)
        report = []
        parts = []
        bindings = []
        wall_model = name.startswith(ROOM_WALL)
        shape_table = asset.u64(model + 40)
        for section, shape, material, _ in model_sections:
            if room_shape is not None and shape != shape_table + 96 * room_shape:
                continue
            if shape_mask is not None and not shape_mask & (1 << ((shape - shape_table) // 96)):
                continue
            state = render_info(asset, material, RENDER_FIELDS)
            mode = state.get('gsys_render_state_mode')
            if section.material in ('mShadow', 'mOutside', 'mDummyCeling') or (
                    field and section.material in ('mDummy', 'mCapVis', 'mWinterSnow')):
                continue
            if field and name.startswith('Idr') and section.material in FACILITY_MAP_MATERIALS:
                continue
            try:
                blend = mode == 'translucent' and is_alpha_blend(asset, material)
                if mode not in ('opaque', 'mask') and not blend:
                    continue
                refs = asset.material_textures(model, shape, section.material)
                color_ref = next((ref for ref in refs if ref.endswith(('_Alb', '_AlbGry')) or
                                  (furniture_archive or name, ref) in color_overrides), None)
                mask_ref = next((ref for ref in refs if ref.endswith('_OP')), None)
                color = resolve(name, color_ref) if color_ref else None
                opacity = resolve(name, mask_ref) if mask_ref else None
                tint = constant_glass_rgb(asset, material) if blend and opacity and color_ref is None else None
                textured = color is not None or tint is not None
                embedded_mask = color and not mask_ref and color_ref in albedo_masks
                if furniture_archive and (mode == 'mask' and not (opacity or embedded_mask) or not textured and (
                        room_shape is None or color_ref != 'mDummyLanding_Alb')):
                    raise GeometryError('streamed furniture requires a resolved color and mask')
                if mask_ref and opacity is None:
                    continue
                if blend and not (textured and (opacity or room_shape is not None)):
                    continue
                influences = ()
                skinned = asset.data[shape + 90]
                joint = asset.u16(shape + 84)
                if skinned or joint:
                    if not textured:
                        raise GeometryError('skinned room section requires a resolved color map')
                    if joint >= bones:
                        raise GeometryError('invalid furniture attachment bone')
                    if source_bindings is None:
                        has_remap = asset.u16(skeleton + 58) or asset.u16(skeleton + 60)
                        source_bindings = matrix_bindings(asset, skeleton) if has_remap else ()
                        bindings.extend(source_bindings)
                positions, indices, uv, triangles = section_geometry(asset, name, section.name, shape, textured,
                                                                      stream)
                if skinned:
                    if not source_bindings:
                        raise GeometryError('missing furniture skin matrices')
                    influences = PLACEHOLDER_SKIN if stream else vertex_influences(asset, shape, len(source_bindings))
                elif joint:
                    bind = joint, IDENTITY
                    if bind not in bindings:
                        if len(bindings) == 256:
                            raise GeometryError('too many distinct furniture bindings')
                        bindings.append(bind)
                    weight = SkinInfluence((bindings.index(bind), 0, 0, 0), (255, 0, 0, 0))
                    influences = (weight,) * len(positions)
                rule = section_visibility(asset, model, skeleton, shape) if model_visibility else None
                texture = add(color, opacity, tint) if textured else None
            except (GeometryError, ValueError) as error:
                report.append(dict(shape=section.name, omitted=str(error)))
                continue
            wall = wall_model or (name.startswith('RoomMdlEntrance') and section.material == 'mDummyWall')
            cutoff = 0.5 if opacity and color and not blend and not field else None
            glass_back = color is not None and mode == 'opaque' and glass_back_front_only(asset, material)
            if glass_back:
                cutoff = 0.0
            if furniture_archive and mode == 'mask':
                cutoff = state.get('gsys_alpha_test_value')
                if (not isinstance(cutoff, (int, float)) or not 0 <= cutoff <= 1
                        or state.get('gsys_alpha_test_func') != 'gequal'):
                    report.append(dict(shape=section.name, omitted='unsupported authored alpha test'))
                    continue
            mesh = Mesh(positions, indices, uv, texture, cutoff, skin=influences,
                        joint_count=len(bindings) if influences else 0, alpha_blend=blend,
                        vertex_coverage=(1.0,) * len(positions) if glass_back else (), front_faces_only=glass_back)
            section_report = dict(shape=section.name, color=color, opacity=opacity,
                                  triangles=triangles, alpha_blend=blend)
            if tint is not None:
                section_report['tint'] = tint
            if color_ref and not color:
                section_report['missing_albedo'] = color_ref
            parts.append((wall, mesh, section_report, rule))
        if parts:
            parts.sort(key=lambda part: part[0])
            meshes.extend(replace(mesh, joint_count=len(bindings)) if mesh.skin else mesh for _, mesh, _, _ in parts)
            walls = sum(wall for wall, _, _, _ in parts)
            entry = dict(first_mesh=first, mesh_count=len(parts), bones=bones, wall=walls == len(parts),
                         sections=[*report, *(section for _, _, section, _ in parts)])
            if 0 < walls < len(parts):
                entry['wall_start'] = len(parts) - walls
            skin_meshes = [int(mesh.joint_count > 0) for _, mesh, _, _ in parts]
            if any(skin_meshes):
                entry.update(skin_meshes=skin_meshes, bindings=bindings)
            if model_visibility:
                entry.update(visibility=[rule for _, _, _, rule in parts], resource_shapes=asset.u16(model + 106))
            entries[name] = entry
        else:
            skipped[name] = report or 'no supported opaque or masked sections'
    report = dict(first_mesh=first_mesh, mesh_count=len(meshes) - first_mesh, entries=entries, skipped=skipped)
    return replace(scene, meshes=tuple(meshes), textures=tuple(textures)), report


def cpp_catalog(room=None, field=None, facilities=()):
    if isinstance(facilities, dict):
        facilities = (facilities,)
    interiors = [(f'facility_{catalog["shell"]}', catalog) for catalog in facilities or ()]
    definitions, tables = [], []
    for category, catalog in (('room', room), ('field', field), *interiors):
        if not catalog:
            if category == 'room':
                tables.append('inline constexpr std::array<RoomModel, 0> room_models{};')
            continue
        if category == 'field':
            tables.append('#define NX_LIVE_FIELD_MODEL_CATALOG 1')
        tables.append(f'inline constexpr RoomModel {category}_models[] = {{')
        for name, entry in sorted(catalog['entries'].items()):
            stem = f'{category}_{name}'
            bind_name = meshes_name = animation_name = visibility_name = '{}'
            if 'skin_meshes' in entry:
                bind_name, meshes_name = f'{stem}_bind', f'{stem}_skin_meshes'
                definitions.append(f'inline constexpr SkinBind {bind_name}[] = {{')
                for bone, matrix in entry['bindings']:
                    floats = ', '.join(f'{float(value).hex()}f' for value in matrix)
                    definitions.append(f'    {{{bone}, {{{floats}}}}},')
                definitions.append('};')
                flags = ', '.join(map(str, entry['skin_meshes']))
                definitions.append(f'inline constexpr uint8_t {meshes_name}[] = {{{flags}}};')
            if animations := entry.get('expressions'):
                animation_name = f'{stem}_expressions'
                animation_rows = []
                for animation in animations:
                    section = animation['section']
                    frames_name = f'{animation_name}_{section}'
                    definitions.append(f'inline constexpr MaterialFrame {frames_name}[] = {{')
                    for variant in animation['variants']:
                        definitions.append(f'    {{{variant["texture_info"]}, {variant["mesh"]}}},')
                    definitions.append('};')
                    animation_rows.append(f'    {{{section}, {animation["material_index"]}, {animation["bntx"]}, '
                                          f'"{animation["material"]}", {frames_name}}},')
                definitions.extend((f'inline constexpr MaterialAnimation {animation_name}[] = {{',
                                    *animation_rows, '};'))
            if visibility := entry.get('visibility'):
                visibility_name = f'{stem}_visibility'
                definitions.append(f'inline constexpr SectionVisibility {visibility_name}[] = {{')
                for rule in visibility:
                    definitions.append(f'    {{{rule["shape"]}, {str(rule["authored"]).lower()}}},')
                definitions.append('};')
            tables.append(f'    {{"{name}", {entry["first_mesh"]}, {entry["mesh_count"]}, '
                          f'{entry["bones"]}, {str(entry["wall"]).lower()}, {entry.get("wall_start", "UINT32_MAX")}, '
                          f'{bind_name}, {meshes_name}, {animation_name}, {visibility_name}, '
                          f'{entry.get("resource_shapes", 0)}}},')
        tables.append('};')
    if interiors:
        tables.append('#define NX_LIVE_FACILITY_CATALOGS 1')
        tables.append('inline constexpr FacilityCatalog facility_catalogs[] = {')
        tables.extend(f'    {{"{catalog["shell"]}", {category}_models}},' for category, catalog in interiors)
        tables.append('};')
    return '\n'.join((*definitions, *tables, ''))


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('capture', type=Path)
    parser.add_argument('opened_log', type=Path)
    parser.add_argument('romfs', type=Path)
    parser.add_argument('untiler', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--shell-family', action='store_true', help='Enroll other standard authored room shells')
    args = parser.parse_args()
    capture = read_capture(args.capture)
    camera, eye = room_camera(capture)
    scene, room = append_room_assets(Scene(1280, 720, camera, (), ()), capture, args.romfs, args.untiler, args.opened_log,
                                     shell_family=args.shell_family)
    output = []
    for pose in placements(capture):
        entry = room['entries'].get(pose.name)
        if entry is None:
            continue
        output.extend(Instance(mesh, (1, 1, 1, 1), pose.model)
                      for mesh in visible_room_meshes(entry, front_wall(pose.model, eye)))
    write_snapshot(args.output, replace(scene, instances=tuple(output)))
    room.update(frame=capture.frame, instances=len(output), asset_sha256=sha256(args.output.read_bytes()).hexdigest())
    args.output.with_suffix('.json').write_text(json.dumps(room, indent=2) + '\n', encoding='utf-8')


if __name__ == '__main__':
    main()
