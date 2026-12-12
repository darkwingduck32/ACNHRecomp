"""Build an immutable terrain and resident-player live catalog in private storage."""

from argparse import ArgumentParser
from dataclasses import replace
from hashlib import sha256
import json
from pathlib import Path

from ..bfres_geometry import _Bfres, _resource_member
from ..capture import read_capture
from ..house_capture.live_assets import append_house_catalog, cpp_house_catalog
from ..hud_capture.road_picker_assets import add_nook_phone, add_reaction_list, add_reaction_wheel, add_road_picker
from ..hud_capture.dialogue_assets import add_dialogue_catalog
from ..model_capture import field_assets, room_assets
from ..model_capture.stream_world_assets import world_recipes, write_world_recipes
from ..reference_capture.live_assets import (base_ground_slot, catalog_fingerprint, catalog_snapshot, field_grass_slots,
                                             resident_sections, terrain_catalog, waterfall_bank_grass_slots, waterfall_slots,
                                             with_terrain_albedo)
from ..reference_capture.overlay import ROOT
from ..shoreline.selection import append_shoreline, outside_fingerprint
from ..snapshot import Mesh, write_snapshot
from ..terrain_material import add_certified_grass_assets, add_grass_assets, certified_grass_slots
from ..terrain_material.assets import add_grass_edge_assets, add_grass_normal
from ..terrain_material.road_assets import append_roads
from ..tree_capture import foreground_assets
from ..tree_capture.live_assets import append_oak_catalog, append_streamed_oak_catalog
from ..water_capture.surface import RIVER_MESH
from .body import _read_smooth_source, load_player_body
from .bottoms import load_player_bottoms
from .cap import load_player_cap
from .equipment_assets import MATERIAL, STANDARD_HELD_TOOLS, load_equipment_asset, load_held_tool_asset
from .eye_base import cpp_eye_profile, load_eye_base
from .face_variants import append_expression_families, cpp_expression_families
from .mouth_base import cpp_mouth_profile, load_mouth_base
from .selection import select_equipment, select_player
from .tops import load_player_tops


def cpp_float(value):
    return f'{float(value).hex()}f'


def write_bindings(header, index, bindings):
    if not bindings:
        return '{}'
    name = f'bind_{index}'
    header.append(f'inline constexpr Bind {name}[] = {{')
    for bone, matrix in bindings:
        coeffs = ', '.join(map(cpp_float, matrix))
        header.append(f'    {{{bone}, {{{coeffs}}}}},')
    header.append('};')
    return name


def player_assets(capture, romfs, untiler, *, skin_base=False, stream_clothing=False, stream_skin=False):
    """Build four verified authored meshes and their exact pose from one frame."""
    palette = []
    mesh, instance, maps, report = load_player_body(
        capture, romfs, untiler=None if stream_skin else untiler, bone_palette=palette, skin_base=skin_base,
    )
    body = (mesh, instance, maps[0] if maps else None, report)
    if stream_clothing:
        return (body,), tuple(palette)
    parts = (
        body,
        load_player_cap(capture, romfs, untiler),
        load_player_tops(capture, romfs, untiler, bone_palette=palette),
        load_player_bottoms(capture, romfs, untiler, bone_palette=palette),
    )
    if len(palette) != 59:
        raise ValueError('expected 59 composed skin matrices')
    return parts, tuple(palette)


def player_expression(loader, capture, romfs, untiler, body_palette):
    expression_palette = []
    mesh, instance, texture, report = loader(capture, romfs, untiler, bone_palette=expression_palette)
    if mesh.joint_count != len(expression_palette) or tuple(expression_palette) != body_palette[:mesh.joint_count]:
        raise ValueError('the face and resident body use different skin matrices')
    return mesh, instance, texture, report


def generate(raw, romfs, untiler, output, *, frame=None, river=False, oak_canopy=None, grass=False, grass_shapes=False,
             shoreline_from=None, skin_base=False, house_from=None, clock_hud=False, minimap_from=None,
             minimap_geography=False, oak_color=False, mouth_from=None,
             eye_from=None, eye_frame=None, river_bed=False, terrain_albedo=False, grass_normal=False, grass_edge=False,
             foreground=False, room_from=None, room_open_log=None, room_shell_family=False, field_grass=False,
             waterfalls=False, field_from=None, field_open_log=None, roads=False, equipment_from=(), held_tools=(),
             road_picker=False, facility_from=None, facility_open_log=None, dialogue=False,
             expression_families=False, npc_expressions=False, model_visibility=False, stream_clothing=False,
             stream_faces=False, stream_terrain=False, stream_world=False, stream_field_props=False,
             stream_facilities=False, stream_rooms=False, stream_oak=False):
    if stream_oak and (oak_canopy is not None or not stream_world):
        raise ValueError('streamed mature oak requires --stream-world-models and uses the original canopy')
    if stream_faces and (mouth_from is not None or eye_from is not None or expression_families):
        raise ValueError('choose --stream-faces or a recorded expression profile')
    if stream_clothing and equipment_from:
        raise ValueError('streamed clothing uses the live equipment item instead of recorded outfit variants')
    if (mouth_from is not None or eye_from is not None) and not skin_base:
        raise ValueError('face materials require the resident skin selector')
    if eye_frame is not None and eye_from is None:
        raise ValueError('the eye frame requires an eye capture')
    if expression_families and mouth_from is None and eye_from is None:
        raise ValueError('expression families require an observed eye or mouth binding')
    if minimap_geography and minimap_from is None:
        raise ValueError('geographic minimap requires --minimap-from')
    if (grass_normal or grass_edge) and not (grass or grass_shapes or field_grass):
        raise ValueError('the Base_0 material detail requires a grass material profile')
    if (room_from is None) != (room_open_log is None):
        raise ValueError('provide both the observed room capture and its resource open log')
    if room_shell_family and room_from is None:
        raise ValueError('the standard room shell family requires an observed material profile')
    if (field_from is None) != (field_open_log is None):
        raise ValueError('provide both the observed outdoor model capture and its resource open log')
    facilities_from = (facility_from,) if isinstance(facility_from, Path) else tuple(facility_from or ())
    facility_logs = (facility_open_log,) if isinstance(facility_open_log, Path) else tuple(facility_open_log or ())
    if len(facilities_from) != len(facility_logs):
        raise ValueError('provide one resource open log for each observed facility capture')
    if npc_expressions and field_from is None and not facilities_from:
        raise ValueError('NPC expressions require an observed outdoor model or facility capture')
    if model_visibility and room_from is None and field_from is None and not facilities_from:
        raise ValueError('model visibility requires an observed room, outdoor model or facility capture')
    expression_texels = {} if npc_expressions else None
    capture = read_capture(raw, frame=frame)
    body_parts = {part.name: part for part in select_player(capture).parts}
    specs = (('PlayerBody', 'Body__mSkin', 0x497F520, 0, 0, (46, 30, 1), body_parts['PlayerBody']),)
    if not stream_clothing:
        equipment = {item.kind: item for item in select_equipment(capture)}
        specs += (
            ('CapHatBaseball0', 'Body__mCap', 0x4984AD8, 0xBDD0, 9763, (1, 0, 1),
             equipment['cap'].assembly.parts[0]),
            ('PlayerTopsTopTshirtsH', 'Body__mTops', 0x4985068, 0xBDE8, 12115, (20, 16, 0),
             equipment['tops'].assembly.parts[0]),
            ('PlayerBottomsPantsNormal', 'Body__mBottoms', 0x49849C8, 0xBDF0, 4186, (15, 13, 0),
             equipment['bottoms'].assembly.parts[0]),
        )
    parts, palette = player_assets(capture, romfs, untiler, skin_base=skin_base and not stream_faces,
                                   stream_clothing=stream_clothing, stream_skin=stream_faces)
    catalog = terrain_catalog(romfs, river_bed=river_bed, field_grass=field_grass, waterfalls=waterfalls)
    terrain = catalog_snapshot(catalog)
    if terrain_albedo:
        terrain = with_terrain_albedo(terrain, catalog, romfs, untiler)
    first_actor_mesh = len(terrain.meshes)
    meshes = [*terrain.meshes]
    textures = [*terrain.textures]
    header = ['// Generated from the validated local resident BFRES sources.',
              f'inline constexpr uint32_t actor_mesh_start = {first_actor_mesh};']
    entries = []
    for i, (spec, player_asset) in enumerate(zip(specs, parts, strict=True)):
        model, shape, actor, slot, item_id, layout, part = spec
        mesh, _, texture, report = player_asset
        if part.name != model or (report['model'], report['shape']) != (model, shape):
            raise ValueError('live actor and authored resident asset identities differ')
        if mesh.joint_count != layout[1]:
            raise ValueError('live actor mesh and bind counts differ')
        bindings = ()
        if mesh.joint_count:
            archive = romfs / f'Model/{model}.Nin_NX_NVN.zs'
            asset = _Bfres(_resource_member(archive, 'output.bfres'))
            _, _, _, remap, inverses = _read_smooth_source(asset, model, shape, part.bones, layout)
            bindings = tuple(zip(remap, inverses, strict=True))
        bind_ref = write_bindings(header, i, bindings)
        entries.append(f'    {{{json.dumps(model)}, {actor:#x}, {slot:#x}, {item_id}, {layout[0]}, {bind_ref}}},')
        if i == 0 and stream_faces:
            # Reserve the resident slot used by the catalog's actor indices.
            meshes.append(Mesh(((0, 0, 0),) * 3, (0, 1, 2)))
        else:
            meshes.append(replace(mesh, texture=len(textures)))
            textures.append(texture)

    variants = []
    enrolled = {(name, actor, slot, (item, 0)) for name, _, actor, slot, item, _, _ in specs}
    for raw_equipment in equipment_from:
        witness = read_capture(raw_equipment)
        for equipment in select_equipment(witness):
            if equipment.kind not in MATERIAL:
                continue
            part, = equipment.assembly.parts
            key = (part.name, equipment.actor_type, equipment.slot, equipment.item_words)
            if key in enrolled:
                continue
            if len(entries) == 32:
                raise ValueError('the resident catalog is limited to 32 observed models')
            mesh, texture, bindings, shape = load_equipment_asset(equipment, romfs, untiler)
            bind_ref = write_bindings(header, len(entries), bindings)
            item_id, _ = equipment.item_words
            entries.append(f'    {{{json.dumps(part.name)}, {equipment.actor_type:#x}, {equipment.slot:#x}, '
                           f'{item_id}, {part.bone_count}, {bind_ref}}},')
            variants.append(dict(mesh=len(meshes), model=part.name, item_id=item_id, kind=equipment.kind,
                                 shape=shape, frame=witness.frame))
            meshes.append(replace(mesh, texture=len(textures)))
            textures.append(texture)
            enrolled.add(key)
    for item_id in dict.fromkeys(held_tools):
        if len(entries) == 32:
            raise ValueError('the resident catalog is limited to 32 models')
        tool = load_held_tool_asset(romfs, untiler, item_id)
        bind_ref = write_bindings(header, len(entries), tool.bindings)
        entries.append(f'    {{{json.dumps(tool.model)}, 0, 0x1480, {item_id}, {tool.bones}, '
                       f'{bind_ref}, {tool.attachment}}},')
        variants.append(dict(mesh=len(meshes), model=tool.model, item_id=item_id, kind='tool',
                             shape=tool.shape, attachment_bone=tool.attachment,
                             joint_count=tool.mesh.joint_count))
        meshes.append(replace(tool.mesh, texture=len(textures)))
        textures.append(tool.texture)
    header.extend(('inline constexpr PartSpec actor_parts[] = {', *entries, '};'))
    skin_metadata = {}
    if skin_base and not stream_faces:
        body_report = parts[0][3]
        skin_metadata = {key: body_report[key] for key in ('skin_base', 'skin_selector', 'skin_const_color0')}
        header.append(f'#define NX_PLAYER_CATALOG_SKIN_SELECTOR {skin_metadata["skin_selector"]}')
    face_metadata = {}
    if stream_faces:
        header.append('#define NX_PLAYER_CATALOG_STREAM_FACES 1')
        header.append('#define NX_PLAYER_CATALOG_STREAM_SKIN 1')
        face_metadata.update(stream_faces=True, stream_skin=True)
    for role, raw_face, face_frame, loader, define in (
        ('mouth', mouth_from, None, load_mouth_base, cpp_mouth_profile),
        ('eye', eye_from, eye_frame, load_eye_base, cpp_eye_profile),
    ):
        if raw_face is None:
            continue
        face_capture = read_capture(raw_face, frame=face_frame)
        face_palette = []
        load_player_body(face_capture, romfs, bone_palette=face_palette)
        mesh, _, texture, face = player_expression(loader, face_capture, romfs, untiler, tuple(face_palette))
        if face['skin_selector'] != skin_metadata['skin_selector']:
            raise ValueError(f'the {role} and resident catalog use different skin selectors')
        face_metadata[f'{role}_mesh'] = len(meshes)
        face_metadata[role] = face
        header.append(define(face, len(meshes)))
        meshes.append(replace(mesh, texture=len(textures)))
        textures.append(texture)
    output.mkdir(parents=True, exist_ok=True)
    snapshot = output / 'live-player-assets.nxs'
    scene = replace(terrain, meshes=meshes, textures=textures)
    extras = {}
    static_instances = ()
    shore_metadata = {}
    grass_metadata = {}
    waterfall_metadata = {}
    house_metadata = {}
    clock_metadata = {}
    minimap_metadata = {}
    foreground_metadata = {}
    foreground_recipes = {}
    oak_recipes = {}
    room_metadata = {}
    field_metadata = {}
    road_metadata = {}
    if river:
        extras['river_mesh'] = len(scene.meshes)
        scene = replace(scene, meshes=(*scene.meshes, RIVER_MESH))
    if oak_canopy is not None or stream_oak:
        if stream_oak:
            scene, oak, oak_recipes = append_streamed_oak_catalog(scene, romfs)
        else:
            scene, oak = append_oak_catalog(scene, romfs, oak_canopy, untiler, graded=oak_color)
        extras['oak_mesh'] = oak['first_mesh']
        extras['oak_mesh_count'] = oak['mesh_count']
        if oak_color or stream_oak:
            extras['oak_color'] = 1
    if grass or grass_shapes or field_grass:
        ground = base_ground_slot(catalog)
        if grass_shapes:
            scene = add_certified_grass_assets(scene, romfs, untiler, catalog)
            grass_metadata['grass_meshes'] = list(certified_grass_slots(catalog))
        else:
            scene = add_grass_assets(scene, romfs, untiler, ground)
        blades = field_grass_slots(catalog)
        bank_grass = waterfall_bank_grass_slots(catalog)
        if field_grass and not blades:
            raise ValueError('the field grass archive had no supported blade meshes')
        if blades or bank_grass:
            meshes = list(scene.meshes)
            for slot in (*blades, *bank_grass):
                meshes[slot] = replace(meshes[slot], grass=meshes[ground].grass)
            scene = replace(scene, meshes=tuple(meshes))
        if blades:
            grass_metadata['field_grass_meshes'] = list(blades)
        extras['grass_mesh'] = ground
        # The startup seed only establishes the extent and catalog. Live inputs supply the season.
        if scene.meshes[scene.instances[0].mesh].grass is not None:
            fallback = next(index for index, mesh in enumerate(scene.meshes) if mesh.grass is None and not mesh.joint_count)
            scene = replace(scene, instances=(replace(scene.instances[0], mesh=fallback),))
    if waterfalls:
        falls = waterfall_slots(catalog)
        if not falls:
            raise ValueError('the waterfall archive had no supported water surfaces')
        waterfall_metadata['waterfall_meshes'] = list(falls)
    if shoreline_from is not None:
        scene, static_instances, shore = append_shoreline(
            scene, shoreline_from, romfs, untiler=untiler if terrain_albedo else None)
        if not static_instances:
            raise ValueError('The copied save has no exterior shoreline instances')
        shore_metadata = dict(shoreline_fingerprint=outside_fingerprint(shoreline_from),
                              shore_meshes=shore['meshes'], shore_instances=len(static_instances),
                              shoreline=shore)
    if house_from is not None:
        scene, house = append_house_catalog(scene, house_from, romfs, untiler)
        (output / 'live_house_catalog.h').write_text(cpp_house_catalog(house), encoding='ascii')
        house_metadata = dict(house=house, house_fingerprint=outside_fingerprint(house_from))
    if foreground:
        scene, objects = foreground_assets.append_foreground_catalog(scene, romfs, untiler,
                                                                     keep_mature_oak=oak_canopy is not None or stream_oak,
                                                                     stream=stream_world, hanging_fruit=stream_oak)
        foreground_recipes = objects.pop('recipes', {})
        (output / 'live_foreground_catalog.h').write_text(foreground_assets.cpp_catalog(objects), encoding='ascii')
        foreground_metadata = dict(foreground=objects)
    if room_from is not None:
        scene, room = room_assets.append_room_assets(scene, read_capture(room_from), romfs, untiler, room_open_log,
                                                    shell_family=room_shell_family, skin=True,
                                                    model_visibility=model_visibility, stream=stream_world)
        room_metadata = dict(room=room)
    if field_from is not None:
        scene, field = field_assets.append_field_assets(scene, read_capture(field_from), romfs, untiler, field_open_log,
                                                        expression_texels=expression_texels,
                                                        model_visibility=model_visibility, stream=stream_world)
        field_metadata = dict(field_models=field)
    if roads:
        scene, path_catalog = append_roads(scene, romfs, untiler)
        road_metadata = dict(road_models=path_catalog)
    runtime_hud = any((stream_clothing, stream_faces, stream_terrain, stream_world, stream_field_props,
                       stream_facilities, stream_rooms))
    if road_picker:
        scene, picker = add_road_picker(scene, output, runtime=runtime_hud)
        road_metadata['road_picker'] = picker
    else:
        (output / 'live-road-picker-atlas-slot.txt').unlink(missing_ok=True)
    if grass_edge:
        grass_metadata['grass_normal_texture'] = len(scene.textures)
        extras['grass_edge_texture'] = len(scene.textures) + 1
        scene = add_grass_edge_assets(scene, romfs, untiler, extras['grass_mesh'])
    elif grass_normal:
        grass_metadata['grass_normal_texture'] = len(scene.textures)
        scene = add_grass_normal(scene, romfs, untiler, extras['grass_mesh'])
    if clock_hud:
        from ..hud_capture.live_assets import add_clock_catalog

        scene, clock_metadata = add_clock_catalog(scene, romfs, untiler, output, runtime=runtime_hud)
    else:
        (output / 'live-clock-atlas-slot.txt').unlink(missing_ok=True)
    if minimap_from is not None:
        from ..hud_capture.minimap_atlas import add_minimap_sprite

        scene, minimap = add_minimap_sprite(scene, minimap_from, romfs, untiler, output, geography=minimap_geography)
        minimap_metadata = dict(minimap_texture=minimap['texture_slot'],
                                minimap_fingerprint=minimap['save_fingerprint'])
        if minimap_geography:
            minimap_metadata['minimap_geography'] = True
    facilities = {}
    for capture_path, open_log in zip(facilities_from, facility_logs, strict=True):
        scene, facility = field_assets.append_field_assets(scene, read_capture(capture_path), romfs, untiler,
                                                           open_log, facility=True, expression_texels=expression_texels,
                                                           model_visibility=model_visibility, stream=stream_world)
        shell = facility['shell']
        if shell in facilities:
            raise ValueError(f'facility shell {shell} has more than one capture')
        facilities[shell] = facility
    if room_metadata or field_metadata or facilities or stream_field_props or stream_facilities or stream_rooms:
        descriptions = room_metadata.get('room'), field_metadata.get('field_models'), facilities.values()
        (output / 'live_room_catalog.h').write_text(room_assets.cpp_catalog(*descriptions), encoding='ascii')
    dialogue_metadata = {}
    nook_phone = road_metadata.get('road_picker', {}).get('runtime', False)
    if dialogue or nook_phone:
        scene, dialogue_profile = add_dialogue_catalog(scene, output, romfs, runtime=runtime_hud)
        dialogue_metadata['dialogue' if dialogue else 'hud_text'] = dialogue_profile
    else:
        (output / 'live-dialogue-atlas.txt').unlink(missing_ok=True)
    if nook_phone:
        scene, road_metadata['nook_phone'] = add_nook_phone(scene, output)
        scene, road_metadata['reaction_wheel'] = add_reaction_wheel(scene, output)
        scene, road_metadata['reaction_list'] = add_reaction_list(scene, output)
    else:
        for name in ('nook-phone', 'reaction-wheel', 'reaction-list'):
            (output / f'live-{name}-atlas-slot.txt').unlink(missing_ok=True)
    if expression_families:
        scene, families = append_expression_families(scene, romfs, untiler, face_metadata,
                                                      skin_metadata['skin_const_color0'])
        face_metadata['expression_families'] = families
        header.append(cpp_expression_families(families))
    if extras or static_instances:
        lines = [f'inline constexpr uint32_t {name} = {value};' for name, value in extras.items()]
        if static_instances:
            lines.append('inline constexpr NativeSceneLiveInstance shore_instances[] = {')
            for instance in static_instances:
                color = ', '.join(map(cpp_float, instance.rgba))
                world = ', '.join(map(cpp_float, instance.model))
                lines.append(f'    {{{instance.mesh}, {{{color}}}, {{{world}}}}},')
            lines.append('};')
        source = '\n'.join(('namespace native_scene_extras {', *lines, '}', ''))
        (output / 'live_scene_extras.h').write_text(source, encoding='ascii')
    if stream_terrain:
        manifest = output / 'live-terrain-models.tsv'
        slots = list(scene.meshes)
        rows = []
        for index, section in enumerate(resident_sections(catalog)):
            mesh = slots[index]
            rows.append(f'{index}\t{section.archive}\t{section.model}\t{section.shape}\t{int(mesh.texture is not None)}')
            slots[index] = replace(mesh, positions=((0, 0, 0),)*3, indices=(0, 1, 2),
                                   texcoords=((0, 0),)*3 if mesh.texture is not None else ())
        manifest_bytes = ('\n'.join(rows)+'\n').encode('ascii')
        manifest.write_bytes(manifest_bytes)
        scene = replace(scene, meshes=tuple(slots))
    if stream_world:
        recipes = world_recipes(scene, room_metadata.get('room'), field_metadata.get('field_models'), facilities.values())
        recipes.update(oak_recipes)
        recipes.update(foreground_recipes)
        if not recipes:
            raise ValueError('streamed world models require oak, foreground, room, field or facility metadata')
        world_manifest = write_world_recipes(recipes, output)
    write_snapshot(snapshot, scene)
    digest = sha256(snapshot.read_bytes()).hexdigest()
    header.append(f'inline constexpr std::string_view actor_catalog_sha256 = "{digest}";')
    (output / 'live_player_catalog.h').write_text('\n'.join(header) + '\n', encoding='ascii')
    report = dict(frame=capture.frame, first_actor_mesh=first_actor_mesh, mesh_count=len(scene.meshes),
                  texture_count=len(scene.textures), palette_count=len(palette), asset_sha256=digest,
                  terrain_fingerprint=catalog_fingerprint(catalog), river_bed=river_bed, terrain_albedo=terrain_albedo,
                  actors=[row[3]['model'] for row in parts], **extras, **shore_metadata, **grass_metadata,
                  **skin_metadata, **house_metadata, **clock_metadata, **minimap_metadata, **face_metadata,
                  **foreground_metadata, **room_metadata, **field_metadata,
                  **road_metadata, **waterfall_metadata, **dialogue_metadata)
    if facilities:
        report['facilities'] = facilities
        if len(facilities) == 1:
            report['facility'], = facilities.values()
    if variants:
        report['equipment_variants'] = variants
    if stream_clothing:
        report['stream_clothing'] = True
    if stream_world:
        report['stream_world'] = True
        report['world_manifest_sha256'] = sha256(world_manifest).hexdigest()
    if stream_oak:
        report['stream_oak'] = True
    if stream_field_props:
        report['stream_field_props'] = True
    if stream_facilities:
        report['stream_facilities'] = True
    if stream_rooms:
        report['stream_rooms'] = True
    if stream_terrain:
        report['stream_terrain'] = True
        report['terrain_manifest_sha256'] = sha256(manifest_bytes).hexdigest()
    (output / 'live-player-assets.json').write_text(json.dumps(report, indent=2) + '\n', encoding='ascii')
    return report


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('capture', type=Path)
    parser.add_argument('romfs', type=Path)
    parser.add_argument('untiler', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--frame', type=int)
    parser.add_argument('--foreground', action='store_true', help='Include authored rigid foreground objects')
    parser.add_argument('--room-from', type=Path, help='Include the observed authored room shell and furniture')
    parser.add_argument('--room-open-log', type=Path, help='Use the matching stock resource open log for variants')
    parser.add_argument('--room-shell-family', action='store_true', help='Include standard floors, entrances and windows')
    parser.add_argument('--field-from', type=Path, help='Include evaluated outdoor structures, props and characters')
    parser.add_argument('--field-open-log', type=Path, help='Use the matching outdoor resource open log')
    parser.add_argument('--facility-from', type=Path, action='append', help='Include an evaluated public interior')
    parser.add_argument('--facility-open-log', type=Path, action='append', help='Use the corresponding facility open log')
    parser.add_argument('--roads', action='store_true', help='Include the standard authored Island Designer paths')
    parser.add_argument('--road-picker', action='store_true', help='Include the live Island Designer picker panel')
    parser.add_argument('--dialogue', action='store_true', help='Include the live native dialogue panel and font')
    parser.add_argument('--equipment-from', type=Path, action='append', default=[],
                        help='Include supported equipment variants from an additional resident capture')
    parser.add_argument('--held-tool', type=int, action='append', default=[],
                        help='Include a held tool body by its authored item ID')
    parser.add_argument('--stream-world-models', action='store_true', help='Load room, facility and field models during play')
    parser.add_argument('--stream-field-props', action='store_true', help='Discover outdoor structures from the game during play')
    parser.add_argument('--stream-facilities', action='store_true', help='Discover supported public interiors from the game during play')
    parser.add_argument('--stream-rooms', action='store_true', help='Load the evaluated house room shell and its finishes during play')
    parser.add_argument('--stream-terrain', action='store_true', help='Load authored ground geometry from the game during play')
    parser.add_argument('--stream-faces', action='store_true', help='Load resident skin and live eye and mouth expressions on demand')
    parser.add_argument('--stream-clothing', action='store_true', help='Load worn meshes during play')
    parser.add_argument('--standard-held-tools', action='store_true',
                        help='Include common fishing, gathering and traversal tools')
    parser.add_argument('--river', action='store_true')
    parser.add_argument('--river-bed', action='store_true', help='Include authored opaque riverbank and bed geometry')
    parser.add_argument('--terrain-albedo', action='store_true', help='Add the authored cliff and riverbank base albedo')
    oak = parser.add_mutually_exclusive_group()
    oak.add_argument('--oak-canopy', type=Path)
    oak.add_argument('--stream-oak', action='store_true', help='Load mature oak meshes and seasonal maps from ROMFS')
    parser.add_argument('--oak-color', action='store_true', help='Use the authored per-tree bark and foliage gradient')
    parser.add_argument('--grass', action='store_true')
    parser.add_argument('--grass-shapes', action='store_true', help='Apply the atlas to the additional witnessed terrain meshes')
    parser.add_argument('--field-grass', action='store_true', help='Include authored clumps of field grass')
    parser.add_argument('--waterfalls', action='store_true', help='Include authored waterfall surfaces and banks')
    parser.add_argument('--grass-normal', action='store_true', help='Include the authored Base_0 signed normal base mip')
    parser.add_argument('--grass-edge', action='store_true', help='Include the authored Base_0 normal and edge atlases')
    parser.add_argument('--shoreline-from', type=Path, help='Include static coast and ocean from this copied exterior save')
    parser.add_argument('--house-from', type=Path, help='Include the primary house shell and closed door from this copied save')
    parser.add_argument('--clock-hud', action='store_true', help='Include the US English clock in the live scene')
    parser.add_argument('--minimap-from', type=Path, help='Compile a static minimap atlas for this copied device save')
    parser.add_argument('--minimap-geography', action='store_true', help='Include authored exterior geography in the map atlas')
    parser.add_argument('--skin-base', action='store_true',
                        help='Bake the captured resident skin base color and bind the catalog to its selector')
    parser.add_argument('--mouth-from', type=Path, help='Include the observed mouth binding with the same skin selector')
    parser.add_argument('--eye-from', type=Path, help='Include the eye with matching albedo, Mix and iris observations')
    parser.add_argument('--eye-frame', type=int, help='Select the source frame that contains all eye observations')
    parser.add_argument('--expression-families', action='store_true',
                        help='Include authored variants selected by current eye and mouth bindings')
    parser.add_argument('--npc-expressions', action='store_true',
                        help='Include evaluated NPC eye and mouth albedo animation for outdoor models and facilities')
    parser.add_argument('--model-visibility', action='store_true',
                        help='Honor evaluated bone and material visibility, including alternate NPC beak sections')
    args = parser.parse_args()
    output = args.output.resolve()
    if not output.is_relative_to(ROOT / 'private'):
        parser.error('live player assets require a private output directory')
    if args.oak_color and args.oak_canopy is None and not args.stream_oak:
        parser.error('Provide the oak canopy archive used by the local reference')
    try:
        generate(args.capture, args.romfs, args.untiler, output, frame=args.frame,
                 river=args.river, oak_canopy=args.oak_canopy, grass=args.grass, grass_shapes=args.grass_shapes,
                 shoreline_from=args.shoreline_from, skin_base=args.skin_base, house_from=args.house_from,
                 clock_hud=args.clock_hud, minimap_from=args.minimap_from, minimap_geography=args.minimap_geography,
                 oak_color=args.oak_color,
                 mouth_from=args.mouth_from,
                 eye_from=args.eye_from, eye_frame=args.eye_frame, river_bed=args.river_bed,
                 terrain_albedo=args.terrain_albedo, grass_normal=args.grass_normal, grass_edge=args.grass_edge,
                 foreground=args.foreground, room_from=args.room_from, room_open_log=args.room_open_log,
                 room_shell_family=args.room_shell_family, field_grass=args.field_grass, waterfalls=args.waterfalls,
                 field_from=args.field_from, field_open_log=args.field_open_log, roads=args.roads,
                 facility_from=args.facility_from, facility_open_log=args.facility_open_log,
                 equipment_from=args.equipment_from,
                 held_tools=(*args.held_tool, *(STANDARD_HELD_TOOLS if args.standard_held_tools else ())),
                 road_picker=args.road_picker,
                 dialogue=args.dialogue, expression_families=args.expression_families, npc_expressions=args.npc_expressions,
                 model_visibility=args.model_visibility, stream_clothing=args.stream_clothing, stream_faces=args.stream_faces,
                 stream_terrain=args.stream_terrain, stream_world=args.stream_world_models,
                 stream_field_props=args.stream_field_props, stream_facilities=args.stream_facilities,
                 stream_rooms=args.stream_rooms, stream_oak=args.stream_oak)
    except (OSError, ValueError, KeyError) as error:
        parser.error(str(error))


if __name__ == '__main__':
    main()
