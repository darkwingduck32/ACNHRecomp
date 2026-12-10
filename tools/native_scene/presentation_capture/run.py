"""Present the private native terrain stream and compare a captured display source."""
from argparse import ArgumentParser
from dataclasses import replace
from datetime import datetime
from hashlib import sha256
import json
from math import isfinite
from pathlib import Path
import re
from struct import Struct, unpack_from
import subprocess
from unittest.mock import patch

from ..capture import read_capture
from ..house_capture.live_assets import append_house_catalog, matches_house_catalog, pose_house_instances
from ..house_capture.placement import read_player_house
from ..reference_capture import run as reference
from ..player_capture.eye_base import load_eye_base, select_iris_rgb
from ..player_capture.face_variants import expression_tail
from ..player_capture.live_assets import player_assets, player_expression
from ..player_capture.mouth_base import load_mouth_base
from ..reference_capture.live_assets import (LIVE_EXTENT, base_ground_slot, catalog_fingerprint, field_grass_slots,
                                             terrain_catalog, validate_catalog_assets, waterfall_slots, with_terrain_albedo)
from ..reference_capture.verify_live import proven_terrain_identities, reconstruct_terrain, with_authored_drum
from ..shoreline.selection import append_shoreline, outside_fingerprint
from ..snapshot import Instance, write_snapshot
from ..terrain_bypass.authored_config import wave_bytes
from ..terrain_material import add_certified_grass_assets, add_grass_assets, certified_grass_slots, select_grass_parameters
from ..tree_capture.live_assets import append_oak_catalog
from ..tree_capture.selection import _rigid, select_foreground, tree_labels
from ..water_capture.surface import RIVER_COLOR, RIVER_MESH, select_surface
from .prepare_timing import summarize_preparation
from .submit_audit import read_submit_audit

STREAM_HEADER = Struct('<4sIIQI64s')


def source_frames(frame, count):
    return range(frame, frame + count) if count is not None else range(frame - 1, frame + 2)


def verify_stream_export(case, sources, digest):
    path = case / 'native-scene.nxf'
    checksum = sha256()
    with path.open('rb') as stream:
        header = stream.read(STREAM_HEADER.size)
        expected = (b'NXF1', *LIVE_EXTENT, sources[0], len(sources), digest.encode('ascii'))
        if len(header) != STREAM_HEADER.size or STREAM_HEADER.unpack(header) != expected or path.stat().st_size == len(header):
            raise ValueError('Typed scene stream header or catalog digest differs from the selected run')
        checksum.update(header)
        for chunk in iter(lambda: stream.read(2 ** 20), b''):
            checksum.update(chunk)
    log = (case / 'stdout.log').read_text(encoding='utf-8', errors='replace')
    complete = re.findall(r'native scene stream complete (\d+) (\d+)', log)
    if complete != [(str(sources[0]), str(len(sources)))]:
        raise ValueError('The typed scene stream did not report a single complete frame range')
    return dict(first=sources[0], count=len(sources), bytes=path.stat().st_size,
                sha256=checksum.hexdigest(), asset_sha256=digest)


def verify_scene_channel(case, sources):
    log = (case / 'stdout.log').read_text(encoding='utf-8', errors='replace')
    observed = [(int(source), status) for source, status in
                re.findall(r'^native scene channel frame (\d+) (sent|busy)$', log, re.MULTILINE)]
    complete = re.findall(r'^native scene channel complete (\d+)$', log, re.MULTILINE)
    if [source for source, _ in observed] != list(sources) or complete != [str(sources[-1])]:
        raise ValueError('The live scene channel did not process the selected source range')
    if ('native scene channel failed:' in log or
            re.search(r'^native scene (?:presented frame|prepared before replay frame|prewarm)', log, re.MULTILINE)):
        raise ValueError('The external scene path did not run independently of the in-player native presenter')
    sent = [source for source, status in observed if status == 'sent']
    if not sent:
        raise ValueError('The live scene channel did not deliver a frame to its shared slot')
    return dict(first=sources[0], last=sources[-1], sent=len(sent), busy=len(observed) - len(sent),
                first_sent=sent[0], last_sent=sent[-1])


def validate_present(case, frame, image, *, early=False, resident=False, count=None, extras=(), grass=False,
                     clock_hud=False, minimap=False, mouth_base=False, eye_base=False):
    log_path = case / 'stdout.log'
    log = log_path.read_text(encoding='utf-8', errors='replace')
    completed = [(int(source), int(present)) for source, present in
                 re.findall(r'native scene presented frame (\d+) as (\d+)', log)]
    expected = [(source, source + (2 if early else 1)) for source in source_frames(frame, count)]
    if sorted(completed) != expected:
        raise ValueError(f'Expected {len(expected)} exact native presentation slots, got {completed}')
    if early:
        prepared = [(int(source), int(replay)) for replay, source in
                    re.findall(r'native scene prepared before replay frame (\d+) from (\d+)', log)]
        if sorted(prepared) != [(source, present - 1) for source, present in expected]:
            raise ValueError(f'Expected sources prepared before replay in their exact slots, got {prepared}')
    eyes = {}
    if resident:
        poses = sorted(tuple(map(int, row)) for row in re.findall(
            r'native scene live player: frame (\d+) instances (\d+) matrices (\d+)', log))
        part_count = 4 + int(mouth_base)
        if ([source for source, _, _ in poses] != [source for source, _ in expected] or
                any(not part_count <= parts <= part_count + int(eye_base) or matrices != 59
                    for _, parts, matrices in poses)):
            raise ValueError(f'Expected {part_count} resident parts and the selected optional eye with 59 matrices, got {poses}')
        if eye_base:
            eyes = {source: parts == part_count + 1 for source, parts, _ in poses}
    for part in extras:
        observations = [tuple(map(int, row)) for row in re.findall(
            rf'native scene live {part}: frame (\d+) instances (\d+)', log)]
        if sorted(source for source, _ in observations) != [source for source, _ in expected] or not any(
                added for _, added in observations):
            raise ValueError(f'The {part} stream is incomplete: {observations}')
    if grass:
        seasons = [(int(source), float(season)) for source, season in re.findall(
            r'native scene live grass: frame (\d+) season ([\d.eE+\-]+)', log)]
        if sorted(source for source, _ in seasons) != [source for source, _ in expected] or any(
                not 0 <= season <= 1 for _, season in seasons):
            raise ValueError(f'The grass season stream is incomplete: {seasons}')
    clocks = []
    if clock_hud:
        clocks = sorted(tuple(map(int, row)) for row in re.findall(
            r'native scene live clock: frame (\d+) sprites (\d+)', log))
        if [source for source, _ in clocks] != [source for source, _ in expected]:
            raise ValueError(f'The clock stream is incomplete: {clocks}')
    maps = []
    if minimap:
        maps = sorted(tuple(map(int, row)) for row in re.findall(
            r'native scene live minimap: frame (\d+) sprites (\d+)', log))
        if [source for source, _ in maps] != [source for source, _ in expected] or any(
                sprites not in (0, 1) for _, sprites in maps):
            raise ValueError(f'The minimap stream is incomplete: {maps}')
    if image is not None and (not image.is_file() or not image.stat().st_size):
        raise ValueError('The native display source was not captured')
    return clocks, eyes, maps


def validate_resident_assets(assets, catalog, *, romfs, river=False, oaks=False, grass=False, grass_shapes=False,
                             shore_save=None, house_save=None, clock_hud=False, oak_color=False, mouth_base=False,
                             eye_base=False, river_bed=False, terrain_albedo=False, minimap_save=None,
                             minimap_geography=False, grass_normal=False, grass_edge=False, foreground=False, room=False,
                             field_models=False):
    metadata = json.loads(assets.with_suffix('.json').read_text(encoding='ascii'))
    fingerprint = catalog_fingerprint(catalog)
    picker = metadata.get('road_picker')
    if picker and (picker['option_count'] != 12 or not 0 <= picker['texture'] < metadata['texture_count']):
        raise ValueError('The Island Designer picker differs from the resident texture catalog')
    dialogue = metadata.get('dialogue')
    if dialogue and (not 0 < dialogue['glyph_count'] <= 512 or not 0 <= dialogue['texture'] < metadata['texture_count']):
        raise ValueError('The dialogue atlas differs from the resident texture catalog')
    variants = metadata.get('equipment_variants', [])
    actor_count = 1 if metadata.get('stream_clothing') else 4
    variants_start = len(catalog) + actor_count
    face_start = variants_start + len(variants)
    if (len(variants) > 32 - actor_count or
            [entry['mesh'] for entry in variants] != list(range(variants_start, face_start))):
        raise ValueError('The resident equipment variant slots differ from the catalog')
    mouth_mesh = face_start if mouth_base else None
    mouth = metadata.get('mouth')
    eye_mesh = face_start + int(mouth_base) if eye_base else None
    eye = metadata.get('eye')
    base = face_start + int(mouth_base) + int(eye_base)
    river_mesh = base if river else None
    oak_mesh = base + int(river) if oaks else None
    grass_mesh = base_ground_slot(catalog) if grass else None
    grass_meshes = list(certified_grass_slots(catalog)) if grass_shapes else None
    field_grass_meshes = list(field_grass_slots(catalog)) or None
    waterfall_meshes = list(waterfall_slots(catalog)) or None
    oak_count = metadata.get('oak_mesh_count', 0)
    shore_hash = outside_fingerprint(shore_save) if shore_save is not None else None
    shore_count = metadata.get('shore_meshes', 0)
    house = metadata.get('house')
    house_hash = outside_fingerprint(house_save) if house_save is not None else None
    house_start = base + int(river) + oak_count + shore_count
    house_count = house['mesh_count'] if house is not None else 0
    if house is not None and house_save is not None:
        door = house['closed_door']
        door_count = len(door['rigid_triangles']) if door is not None else 0
        if (not matches_house_catalog(read_player_house(house_save, romfs), house) or
                house_count != 2 + door_count or door_count not in ((1, 2) if door is not None else (0,))):
            raise ValueError('The resident house catalog differs from the copied save exterior')
    foreground_catalog = metadata.get('foreground')
    foreground_count = foreground_catalog['mesh_count'] if foreground_catalog else 0
    room_catalog = metadata.get('room')
    room_count = room_catalog['mesh_count'] if room_catalog else 0
    room_start = house_start + house_count + foreground_count
    field_catalog = metadata.get('field_models')
    field_count = field_catalog['mesh_count'] if field_catalog else 0
    field_start = room_start + room_count
    roads = metadata.get('road_models')
    road_count = roads['mesh_count'] if roads else 0
    road_start = field_start + field_count
    facility_map = metadata.get('facilities', {})
    legacy_facility = metadata.get('facility')
    if legacy_facility and not facility_map:
        facility_map = {legacy_facility['shell']: legacy_facility}
    facilities = sorted(facility_map.items(), key=lambda entry: entry[1]['first_mesh'])
    mesh_end = road_start + road_count
    for shell, facility in facilities:
        if facility['shell'] != shell or facility['first_mesh'] != mesh_end or facility['mesh_count'] <= 0:
            raise ValueError('The public interior mesh ranges differ from the resident catalog')
        mesh_end += facility['mesh_count']
    minimap_hash = None
    if minimap_save is not None:
        from ..hud_capture.minimap_atlas import save_fingerprint

        minimap_hash = save_fingerprint(minimap_save)
    mesh_end, texture_count = expression_tail(metadata, mesh_end)
    texture_end = texture_count - bool(dialogue)
    if dialogue and dialogue['texture'] != texture_end:
        raise ValueError('The dialogue atlas must follow the public interior textures')
    hud_end = texture_end
    if facilities and all('first_texture' in facility for _, facility in facilities):
        hud_end = facilities[0][1]['first_texture']
        next_texture = hud_end
        for _, facility in facilities:
            if facility['first_texture'] != next_texture or facility['texture_count'] < 0:
                raise ValueError('The public interior texture ranges differ from the resident catalog')
            next_texture += facility['texture_count']
        if next_texture != texture_end:
            raise ValueError('The public interior textures do not reach the end of the catalog')
    elif facilities:
        # Older facility manifests stored their mesh ranges and only the individual HUD texture slots.
        final_hud = next((metadata[name] for name in ('minimap_texture', 'clock_texture',
                         'grass_edge_texture', 'grass_normal_texture') if metadata.get(name) is not None), None)
        if final_hud is not None:
            hud_end = final_hud + 1
    if not 0 <= hud_end <= texture_end:
        raise ValueError('The HUD texture range exceeds the resident catalog')
    minimap_slot = hud_end - 1 if minimap_hash else None
    clock_slot = hud_end - 1 - bool(minimap_hash) if clock_hud else None
    detail_slot = hud_end - 1 - bool(minimap_hash) - clock_hud
    edge_slot = detail_slot if grass_edge else None
    normal_slot = detail_slot - grass_edge if grass_normal or grass_edge else None
    if (metadata['terrain_fingerprint'] != fingerprint or metadata['first_actor_mesh'] != len(catalog) or
            metadata.get('river_bed', False) != river_bed or metadata.get('terrain_albedo', False) != terrain_albedo or
            metadata.get('mouth_mesh') != mouth_mesh or bool(mouth) != mouth_base or
            (mouth_base and (not metadata.get('skin_base') or mouth.get('skin_selector') != metadata.get('skin_selector'))) or
            metadata.get('eye_mesh') != eye_mesh or bool(eye) != eye_base or
            (eye_base and (not metadata.get('skin_base') or eye.get('skin_selector') != metadata.get('skin_selector'))) or
            metadata.get('river_mesh') != river_mesh or metadata.get('oak_mesh') != oak_mesh or
            metadata.get('grass_mesh') != grass_mesh or metadata.get('grass_meshes') != grass_meshes or
            metadata.get('field_grass_meshes') != field_grass_meshes or
            metadata.get('waterfall_meshes') != waterfall_meshes or
            metadata.get('grass_normal_texture') != normal_slot or
            metadata.get('grass_edge_texture') != edge_slot or
            metadata.get('shoreline_fingerprint') != shore_hash or bool(shore_count) != bool(shore_hash) or
            metadata.get('house_fingerprint') != house_hash or bool(house) != bool(house_hash) or
            (house is not None and house['first_mesh'] != house_start) or
            metadata.get('clock_texture') != clock_slot or
            metadata.get('clock_locale') != ('USen' if clock_hud else None) or
            metadata.get('minimap_texture') != minimap_slot or metadata.get('minimap_fingerprint') != minimap_hash or
            metadata.get('minimap_geography', False) != minimap_geography or
            bool(metadata.get('oak_color')) != oak_color or
            bool(oak_count) != oaks or bool(foreground_count) != foreground or
            (foreground_catalog and foreground_catalog['first_mesh'] != house_start + house_count) or
            bool(room_count or facilities) != room or (room_catalog and room_catalog['first_mesh'] != room_start) or
            bool(field_count) != field_models or (field_catalog and field_catalog['first_mesh'] != field_start) or
            (roads and roads['first_mesh'] != road_start) or metadata['mesh_count'] != mesh_end or
            metadata['palette_count'] != (30 if metadata.get('stream_clothing') else 59) or
            metadata['asset_sha256'] != sha256(assets.read_bytes()).hexdigest()):
        raise ValueError('The resident assets differ from the verified live terrain and player catalog')
    return metadata


def eye_matches(capture, romfs, eye):
    for subtype, role in ((2, 'albedo'), (5, 'mix')):
        digests = {unpack_from('<Q', row.words)[0] for row in capture.rows
                   if row.frame == capture.frame and row.kind == 79 and row.subtype == subtype}
        if digests != {eye[f'{role}_fingerprint']}:
            return False
    if not any(row.frame == capture.frame and row.kind == 79 and row.subtype == 4 for row in capture.rows):
        return False
    selector, rgb = select_iris_rgb(capture, romfs)
    return (selector, (*rgb, 1.0)) == (eye['iris_selector'], tuple(eye['iris_rgba']))


def add_resident(scene, capture, romfs, untiler, *, skin_base=False, mouth=None, eye=None):
    parts, palette = player_assets(capture, romfs, untiler, skin_base=skin_base)
    for loader, expected in ((load_mouth_base, mouth), (load_eye_base, eye)):
        if expected is None:
            continue
        mesh, instance, texture, observed = player_expression(loader, capture, romfs, untiler, palette)
        keys = ('material', 'archive', 'albedo_fingerprint', 'mix', 'skin_selector')
        if any(observed[key] != expected[key] for key in keys):
            raise ValueError('The current expression does not match the authored catalog profile')
        parts += ((mesh, replace(instance, palette_offset=parts[0][1].palette_offset), texture, observed),)
    meshes, instances, textures = list(scene.meshes), list(scene.instances), list(scene.textures)
    triangle_count = 0
    for mesh, instance, texture, _ in parts:
        instances.append(replace(instance, mesh=len(meshes)))
        meshes.append(replace(mesh, texture=len(textures)))
        textures.append(texture)
        triangle_count += len(mesh.indices) // 3
    return replace(scene, meshes=meshes, instances=instances, textures=textures, bone_palette=palette), triangle_count


def add_extras(scene, capture, romfs, untiler, *, river=False, oak_canopy=None, shore_save=None, house_save=None,
               oak_color=False):
    triangles = 0
    if river:
        tiles, _ = select_surface(capture)
        water = (Instance(len(scene.meshes), RIVER_COLOR, tile.transform) for tile in tiles)
        scene = replace(scene, meshes=(*scene.meshes, RIVER_MESH), instances=(*scene.instances, *water))
        triangles += len(tiles) * (len(RIVER_MESH.indices) // 3)
    if oak_canopy is not None:
        scene, report = append_oak_catalog(scene, romfs, oak_canopy, untiler, graded=oak_color)
        begin, count = report['first_mesh'], report['mesh_count']
        oaks = [tree for tree in select_foreground(capture, tree_labels(romfs)) if tree.name == 'PltTreeOak4']
        if not all(tree.world is not None and tree.slot_scale == 1 and _rigid(tree.world) for tree in oaks):
            raise ValueError('A registered mature oak lacks a verified unit-scale pose')
        if oak_color and any(tree.foliage_row is None for tree in oaks):
            raise ValueError('A registered mature oak lacks a verified color ordinate')
        forest = (Instance(mesh, (1, 1, 1, 1), tree.world, foliage_v=tree.foliage_row if oak_color else None)
                  for tree in oaks for mesh in range(begin, begin + count))
        scene = replace(scene, instances=(*scene.instances, *forest))
        triangles += len(oaks) * sum(len(mesh.indices) // 3 for mesh in scene.meshes[begin:begin + count])
    if shore_save is not None:
        scene, shore, report = append_shoreline(scene, shore_save, romfs, untiler=untiler)
        scene = replace(scene, instances=(*scene.instances, *shore))
        triangles += report['triangles']
    if house_save is not None:
        scene, house = append_house_catalog(scene, house_save, romfs, untiler)
        placed = pose_house_instances(capture, house_save, romfs, house)
        scene = replace(scene, instances=(*scene.instances, *placed))
        triangles += sum(len(scene.meshes[instance.mesh].indices) // 3 for instance in placed)
    return scene, triangles


def run(case, player, dll, renderer, assets, frame, walk_before, timeout, *, audit_submits=False, early=False,
        resident=False, untiler=None, live_only=False, count=None, river=False, oak_canopy=None, grass=False,
        shoreline=False, yaw=0, pitch=0, zoom=1, clock_at=None, measure_prepare=False, grass_shapes=False, background=False,
        house=False, prewarm=False, frustum_cull=False, queue_ordered=False, clock_hud=False, oak_color=False,
        mouth_base=False, eye_base=False, river_bed=False, terrain_albedo=False, export_stream=False, minimap=False,
        minimap_geography=False, external_channel=None, headless_source=False, grass_normal=False, grass_edge=False,
        foreground=False, room=False, field_grass=False, waterfalls=False, field_models=False, minimum_finish_frame=0):
    import run_game

    if minimap_geography and not minimap:
        raise ValueError('geographic minimap requires --minimap')
    if (grass_normal or grass_edge) and (not external_channel or not (grass or grass_shapes or field_grass)):
        raise ValueError('the Base_0 material detail uses the standalone viewer and a grass catalog')
    if foreground and not (external_channel and resident and live_only):
        raise ValueError('rigid foreground objects use the resident catalog and standalone live viewer')
    if (room or field_models) and not (external_channel and resident and live_only):
        raise ValueError('evaluated models use a composed catalog and standalone live viewer')
    if field_grass and not (resident and live_only):
        raise ValueError('field grass uses the resident live catalog')
    if waterfalls and not (resident and live_only):
        raise ValueError('waterfalls use the resident live catalog')
    romfs = run_game.SOURCE / 'romfs'
    catalog = terrain_catalog(romfs, river_bed=river_bed, field_grass=field_grass, waterfalls=waterfalls)
    oaks = oak_canopy is not None
    grass = grass or grass_shapes or field_grass
    extras = tuple(part for part, enabled in (('river', river), ('oaks', oaks), ('shore', shoreline), ('house', house)) if enabled)
    shore_save = run_game.FIXTURE if shoreline else None
    house_save = run_game.FIXTURE if house else None
    delay = 2 if early else 1
    present = frame + delay
    sources = source_frames(frame, count)
    mouth = None
    eye = None
    if resident:
        profile = validate_resident_assets(assets, catalog, romfs=romfs, river=river, oaks=oaks, grass=grass,
                                           grass_shapes=grass_shapes, shore_save=shore_save, house_save=house_save,
                                           clock_hud=clock_hud, oak_color=oak_color, mouth_base=mouth_base,
                                           eye_base=eye_base, river_bed=river_bed, terrain_albedo=terrain_albedo,
                                           minimap_save=run_game.FIXTURE if minimap else None,
                                           minimap_geography=minimap_geography, grass_normal=grass_normal,
                                           grass_edge=grass_edge, foreground=foreground, room=room, field_models=field_models)
        fingerprint = profile['terrain_fingerprint']
        skin_base = profile.get('skin_base', False)
        mouth = profile.get('mouth')
        eye = profile.get('eye')
    else:
        fingerprint = validate_catalog_assets(assets, catalog)
        skin_base = False
    original = run_game.create_run

    def setup(*values):
        env = original(*values)
        env.update(NX_PIPELINED='0', NX_ASYNC_GPU='0', NX_PRESENT_THREAD='0',
                   NX_NATIVE_SCENE_LIVE_TERRAIN=fingerprint, NX_NATIVE_SCENE_LIVE_DRUM='1')
        if external_channel:
            env.update(NX_NATIVE_SCENE_CHANNEL=external_channel, NX_NATIVE_SCENE_CHANNEL_LAST=str(sources[-1]))
            if headless_source:
                env['NX_HEADLESS'] = '1'
        else:
            env.update(NX_NATIVE_SCENE_LIVE_LIBRARY=str(dll), NX_NATIVE_SCENE_LIVE_ASSETS=str(assets),
                       NX_NATIVE_SCENE_PRESENT='1')
        if audit_submits:
            env.update(NX_NATIVE_SCENE_PRESENT_SUBMITS='1', NX_VISIBLE_GROUP='0')
        if early:
            env['NX_NATIVE_SCENE_LIVE_PRODUCERS'] = '1'
            if not external_channel:
                env['NX_NATIVE_SCENE_PRESENT_EARLY'] = '1'
        if resident:
            env['NX_NATIVE_SCENE_LIVE_PLAYER'] = '1'
        if foreground:
            env['NX_NATIVE_SCENE_LIVE_FOREGROUND'] = '1'
        if room:
            env['NX_NATIVE_SCENE_LIVE_ROOM'] = '1'
        if field_models:
            env['NX_NATIVE_SCENE_LIVE_FIELD_MODELS'] = '1'
        if river:
            env['NX_NATIVE_SCENE_LIVE_RIVER'] = '1'
        if oaks:
            env['NX_NATIVE_SCENE_LIVE_OAKS'] = '1'
        if grass:
            env['NX_NATIVE_SCENE_LIVE_GRASS'] = '1'
        if grass_edge:
            env['NX_NATIVE_SCENE_LIVE_GRASS_EDGE'] = '1'
        if shoreline:
            env['NX_NATIVE_SCENE_LIVE_SHORE'] = '1'
        if house:
            env['NX_NATIVE_SCENE_LIVE_HOUSE'] = '1'
        if count is not None:
            env['NX_NATIVE_SCENE_LIVE_FRAMES'] = str(count)
        if measure_prepare:
            env['NX_NATIVE_SCENE_PRESENT_TIMINGS'] = '1'
        if background:
            env['NX_NATIVE_SCENE_PRESENT_BACKGROUND'] = '1'
        if prewarm:
            env['NX_NATIVE_SCENE_PRESENT_PREWARM'] = '1'
        if frustum_cull:
            env['NX_NATIVE_SCENE_PRESENT_CULL'] = '1'
        if queue_ordered:
            env['NX_NATIVE_SCENE_PRESENT_QUEUE_ORDERED'] = '1'
        if clock_hud:
            env['NX_NATIVE_SCENE_LIVE_CLOCK'] = '1'
        if minimap:
            env.update(NX_NATIVE_SCENE_LIVE_MINIMAP='1',
                       NX_NATIVE_SCENE_LIVE_MINIMAP_FINGERPRINT=profile['minimap_fingerprint'])
        if resident and external_channel and 'road_picker' in profile:
            env['NX_NATIVE_SCENE_LIVE_ROAD_PICKER'] = '1'
        if resident and external_channel and 'dialogue' in profile:
            env['NX_NATIVE_SCENE_LIVE_DIALOGUE'] = '1'
        if export_stream:
            env.update(NX_NATIVE_SCENE_STREAM=str(case / 'native-scene.nxf'),
                       NX_NATIVE_SCENE_STREAM_FIRST=str(sources[0]), NX_NATIVE_SCENE_STREAM_COUNT=str(len(sources)))
        return env

    clocks = []
    maps = []
    eyes = {}

    def finish(case, frame, image):
        clock_rows, eye_slots, map_rows = validate_present(case, frame, image, early=early, resident=resident, count=count,
                                                          extras=extras, grass=grass, clock_hud=clock_hud, minimap=minimap,
                                                          mouth_base=mouth_base, eye_base=eye_base)
        clocks[:] = clock_rows
        maps[:] = map_rows
        eyes.update(eye_slots)

    with patch.object(run_game, 'create_run', setup), patch.object(reference, 'finish_reference', finish):
        reference.run(case, player, frame, timeout, yaw, pitch, zoom, walk_before=walk_before, present_delay=delay,
                      live_only=live_only, finish_frame=max(sources[-1] + delay + 14, minimum_finish_frame),
                      clock_at=clock_at)
    if external_channel:
        if (case / 'scene.raw').exists() or any((case / 'frames').glob('*.ppm')):
            raise ValueError('The live scene channel unexpectedly wrote a raw capture or readback')
        report = verify_scene_channel(case, sources)
        if headless_source and (case / 'display.bin').exists():
            raise ValueError('The headless source unexpectedly presented on a game swapchain')
        report.update(channel=external_channel, asset_sha256=profile['asset_sha256'], source_capture=False,
                      headless_source=headless_source)
        if grass_normal or grass_edge:
            report['grass_normal_texture'] = profile['grass_normal_texture']
        if grass_edge:
            log = (case / 'stdout.log').read_text(encoding='utf-8', errors='replace')
            observed = [(int(source), float(ratio)) for source, ratio in
                        re.findall(r'^native scene live grass edge: frame (\d+) ratio ([\d.e+-]+)$', log, re.MULTILINE)]
            if [source for source, _ in observed] != list(sources) or any(not 0 <= r <= 1 for _, r in observed):
                raise ValueError('The typed grass edge inputs do not cover the selected source frames')
            report.update(grass_edge_texture=profile['grass_edge_texture'], grass_edge_ratios=sorted({r for _, r in observed}))
        if export_stream:
            report['typed_scene_stream'] = verify_stream_export(case, sources, profile['asset_sha256'])
        (case / 'native-channel.json').write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
        print(json.dumps(report, sort_keys=True))
        return
    result = dict(frame=frame, present=present, frames=len(sources), prepared_before_replay=early, resident=resident,
                  extras=list(extras), grass=grass, grass_shapes=grass_shapes, skin_base=skin_base, oak_color=oak_color,
                  mouth_base=mouth_base, eye_base=eye_base, river_bed=river_bed, terrain_albedo=terrain_albedo,
                  camera=dict(yaw=yaw, pitch=pitch, zoom=zoom), frustum_cull=frustum_cull, queue_ordered=queue_ordered)
    if live_only:
        finish(case, frame, None)
        if (case / 'scene.raw').exists() or any((case / 'frames').glob('*.ppm')):
            raise ValueError('The live-only window unexpectedly wrote a capture')
        result['source_capture'] = False
        cpu_first = ((sources[0] + delay + 59) // 60) * 60
        cpu_last = ((sources[-1] + delay) // 60) * 60
        if cpu_first < cpu_last:
            trace = list(run_game.PRESENT.iter_unpack((case / 'presents.bin').read_bytes()))
            result['window_cadence'] = run_game.summarize(trace, cpu_first, cpu_last)
    else:
        identities = json.loads((case / 'scene.raw.identity.json').read_text(encoding='utf-8-sig'))
        capture = read_capture(case / 'scene.raw', frame=frame)
        typed = with_authored_drum(capture, wave_bytes(romfs.parent))
        scene, coverage = reconstruct_terrain(typed, proven_terrain_identities(identities, catalog),
                                              catalog, romfs, drum=True, river_bed=river_bed)
        if terrain_albedo:
            scene = with_terrain_albedo(scene, catalog, romfs, untiler)
        triangles = coverage['triangles']
        if resident:
            paired_eye = eye if eye is not None and eye_matches(capture, romfs, eye) else None
            if eye is not None and (paired_eye is not None) != eyes.get(frame):
                raise ValueError('The live eye and raw binding coverage differ for the paired frame')
            scene, actor_triangles = add_resident(scene, capture, romfs, untiler, skin_base=skin_base,
                                                  mouth=mouth, eye=paired_eye)
            triangles += actor_triangles
        scene, extra_triangles = add_extras(scene, capture, romfs, untiler, river=river, oak_canopy=oak_canopy,
                                            shore_save=case / 'user/device_save' if shoreline else None,
                                            house_save=case / 'user/device_save' if house else None, oak_color=oak_color)
        triangles += extra_triangles
        if grass:
            if grass_shapes:
                scene = add_certified_grass_assets(scene, romfs, untiler, catalog)
            else:
                scene = add_grass_assets(scene, romfs, untiler, base_ground_slot(catalog))
            scene = replace(scene, grass=select_grass_parameters(capture))
            result['grass_season'] = scene.grass.season
        if clock_hud:
            from ..hud_capture.atlas import build_clock_atlas
            from ..hud_capture.composition import with_clock

            scene = with_clock(scene, capture, build_clock_atlas(romfs, untiler), romfs)
            if len(scene.sprites) != dict(clocks).get(frame):
                raise ValueError('The composed clock sprite count differs from the exact native slot')
        if minimap:
            from ..hud_capture.minimap_atlas import add_minimap_sprite, save_fingerprint
            from ..hud_capture.minimap_witness import MinimapUnavailable, reduce_minimap

            device_save = case / 'user/device_save'
            if save_fingerprint(device_save) != profile['minimap_fingerprint']:
                raise ValueError('The paired minimap save differs from the immutable live atlas')
            before = len(scene.sprites)
            try:
                witness = reduce_minimap(capture, (scene.width, scene.height))
            except MinimapUnavailable as error:
                result['paired_minimap'] = dict(visible=False, reason=str(error))
            else:
                result['paired_minimap'] = {name: witness[name] for name in
                                            ('visible', 'map_pos', 'static_profile_supported', 'viewport_bounds')}
                if witness['static_profile_supported']:
                    scene, atlas = add_minimap_sprite(scene, device_save, romfs, untiler, case / 'minimap',
                                                      show=True, geography=minimap_geography)
                    if tuple(atlas['rect']) != witness['static_bounds']:
                        raise ValueError('The authored minimap sprite disagrees with the solved live bounds')
            if len(scene.sprites) - before != dict(maps).get(frame):
                raise ValueError('The independent minimap eligibility differs from the exact native slot')
        snapshot = case / 'independent.nxs'
        expected = case / 'independent.ppm'
        write_snapshot(snapshot, scene)
        subprocess.run([str(renderer), str(snapshot), str(expected)], check=True)
        actual = (case / 'frames' / f'{present:05d}.ppm').read_bytes()
        if actual != expected.read_bytes():
            raise ValueError('The measured window source differs from the independent native frame')
        result.update(width=scene.width, height=scene.height, instances=len(scene.instances), meshes=len(scene.meshes),
                      triangles=triangles, sha256=sha256(actual).hexdigest(), source_capture=True)
    if clock_hud:
        result['clock_visible_frames'] = sum(count > 0 for _, count in clocks)
        result['clock_sprite_counts'] = sorted({count for _, count in clocks})
    if minimap:
        result['minimap_frames'] = [source for source, count in maps if count]
        result['minimap_texture'] = profile['minimap_texture']
        result['minimap_geography'] = minimap_geography
    if eye_base:
        result['eye_frames'] = [source for source, present in eyes.items() if present]
    if export_stream:
        result['typed_scene_stream'] = verify_stream_export(case, sources, profile['asset_sha256'])
    if measure_prepare:
        with (case / 'stdout.log').open(encoding='utf-8', errors='replace') as stream:
            result['native_preparation'] = summarize_preparation(stream, sources, early=early)
    if background or prewarm:
        log = (case / 'stdout.log').read_text(encoding='utf-8', errors='replace')
    if background:
        prepared = [int(source) for source in re.findall(r'native scene prepared in background from (\d+)', log)]
        if not prepared or len(set(prepared)) != len(prepared) or any(source not in sources for source in prepared):
            raise ValueError(f'Background preparation did not produce a valid set of measured frames: {prepared}')
        result['background_prepared_frames'] = len(prepared)
    if prewarm:
        opens = [tuple(map(int, values)) for values in re.findall(r'native scene prewarm (\d+) (\d+) (\d+)', log)]
        if len(opens) != 1 or opens[0][1] != 1 or not sources[0] - 30 <= opens[0][0] < sources[0]:
            raise ValueError(f'Expected one successful native renderer prewarm before the source window, got {opens}')
        result['prewarm'] = dict(frame=opens[0][0], ms=opens[0][2] / 1_000_000)
    if audit_submits:
        with (case / 'stdout.log').open(encoding='utf-8', errors='replace') as stream:
            submits = read_submit_audit(stream)
        expected_replays = {source + delay - 1 for source in sources}
        if {row['frame'] for row in submits} != expected_replays:
            raise ValueError('The native submission audit is missing measured frames')
        if early and any(not row['scene_ready'] for row in submits):
            raise ValueError('Stock submissions started without a completed native image')
        (case / 'submit-audit.json').write_text(json.dumps(submits, indent=2) + '\n', encoding='utf-8')
    (case / 'native-present.json').write_text(json.dumps(result, indent=2) + '\n', encoding='utf-8')
    print(json.dumps(result, sort_keys=True))


def main():
    parser = ArgumentParser(description=__doc__)
    for name in ('case', 'player', 'assets'):
        parser.add_argument(f'--{name}', required=True, type=Path)
    for name in ('dll', 'renderer'):
        parser.add_argument(f'--{name}', type=Path)
    parser.add_argument('--frame', type=int, default=1380)
    parser.add_argument('--walk-before', type=int, default=18)
    parser.add_argument('--timeout', type=float, default=150)
    parser.add_argument('--audit-submits', action='store_true', help='Measure the stock submissions in the presentation window')
    parser.add_argument('--early', action='store_true', help='Prepare producer-only native terrain before stock replay')
    parser.add_argument('--resident', action='store_true', help='Render the four verified resident parts from live palettes')
    parser.add_argument('--mouth-base', action='store_true', help='Verify the additional live resident mouth from the catalog')
    parser.add_argument('--eye-base', action='store_true', help='Check which slots used the verified catalog eye')
    parser.add_argument('--river', action='store_true', help='Include the direct ordinary river tiles from the composed catalog')
    parser.add_argument('--river-bed', action='store_true', help='Include opaque riverbank and bed sections from the catalog')
    parser.add_argument('--terrain-albedo', action='store_true', help='Use the authored cliff and riverbank base albedo')
    parser.add_argument('--oak-canopy', type=Path, help='Include registered mature oaks from the composed catalog')
    parser.add_argument('--foreground', action='store_true', help='Include registered rigid objects from the composed catalog')
    parser.add_argument('--room', action='store_true', help='Switch to the room source when the cataloged room becomes active')
    parser.add_argument('--field-models', action='store_true', help='Publish evaluated outdoor structures, props and characters')
    parser.add_argument('--oak-color', action='store_true', help='Use the authored per-tree oak grade texture lookup')
    parser.add_argument('--grass', action='store_true', help='Use the native season-dependent Base_0 material')
    parser.add_argument('--grass-shapes', action='store_true', help='Use the same atlas on the additional witnessed terrain meshes')
    parser.add_argument('--field-grass', action='store_true', help='Use the catalog with authored field grass clumps')
    parser.add_argument('--waterfalls', action='store_true', help='Use the catalog with waterfall surfaces and banks')
    parser.add_argument('--grass-normal', action='store_true', help='Verify the standalone grass catalog with the Base_0 normal')
    parser.add_argument('--grass-edge', action='store_true', help='Verify typed Base_0 edge inputs in the standalone viewer')
    parser.add_argument('--shoreline', action='store_true', help='Include the copied fixture’s static coast and ocean')
    parser.add_argument('--house', action='store_true', help='Include the copied fixture’s primary house and closed door')
    parser.add_argument('--yaw', type=float, default=0)
    parser.add_argument('--pitch', type=float, default=0)
    parser.add_argument('--zoom', type=float, default=1)
    parser.add_argument('--clock', type=datetime.fromisoformat, help='ISO date and time for this local reference run')
    parser.add_argument('--clock-hud', action='store_true', help='Compose the verified US English outdoor clock from typed layout data')
    parser.add_argument('--minimap', action='store_true', help='Show the copied-save minimap during its verified visible state')
    parser.add_argument('--minimap-geography', action='store_true', help='Verify a minimap catalog with authored exterior geography')
    parser.add_argument('--measure-prepare', action='store_true', help='Measure publication delay and native GPU image preparation')
    parser.add_argument('--background', action='store_true', help='Prepare the next exact native image after the previous present')
    parser.add_argument('--prewarm', action='store_true', help='Upload native catalog resources before the first source frame')
    parser.add_argument('--frustum-cull', action='store_true', help='Conservatively cull rigid native instances outside the viewport')
    parser.add_argument('--queue-ordered', action='store_true', help='Enqueue the native image for the same-queue present blit')
    parser.add_argument('--untiler', type=Path, help='Texture untiler for the independent resident comparison')
    parser.add_argument('--live-only', action='store_true', help='Verify live presentation without a raw capture or readback')
    parser.add_argument('--frames', type=int, help='Render consecutive live-only source frames beginning at --frame')
    parser.add_argument('--export-stream', action='store_true', help='Write the scene inputs for standalone window playback')
    parser.add_argument('--external-channel', help='Publish directly to a standalone viewer following the named local channel')
    parser.add_argument('--headless-source', action='store_true', help='Keep the source game window hidden for the scripted channel run')
    args = parser.parse_args()
    private = reference.ROOT / 'private'
    case = args.case.resolve()
    paths = [path.resolve() if path is not None else None for path in (args.player, args.dll, args.renderer, args.assets)]
    if case.exists() or not case.is_relative_to(private):
        parser.error('Choose a new case directory under private/')
    if any(path is not None and (not path.is_file() or not path.is_relative_to(private)) for path in paths):
        parser.error('Player, DLL, renderer and assets must be private files')
    if args.external_channel is not None:
        if not re.fullmatch(r'[A-Za-z0-9_-]{1,64}', args.external_channel):
            parser.error('The external channel name must use 1–64 ASCII letters, digits, hyphens or underscores')
        if not args.live_only or not args.resident:
            parser.error('The external channel uses --live-only and the composed --resident catalog')
        if any((args.audit_submits, args.background, args.prewarm, args.queue_ordered,
                args.measure_prepare, args.frustum_cull)):
            parser.error('In-player presentation diagnostics are unavailable for an external viewer')
    elif args.dll is None or args.renderer is None:
        parser.error('Provide --dll and --renderer for in-player presentation')
    if args.headless_source and not args.external_channel:
        parser.error('A headless source requires an external scene viewer channel')
    if args.foreground and not args.external_channel:
        parser.error('Rigid foreground objects require the standalone live viewer')
    if (args.room or args.field_models) and not args.external_channel:
        parser.error('Evaluated models require the standalone live viewer')
    if ((args.grass_normal or args.grass_edge) and
            (not args.external_channel or not (args.grass or args.grass_shapes or args.field_grass))):
        parser.error('The grass material detail uses an external scene viewer and --grass or --grass-shapes')
    if args.frame < 2 or not 0 <= args.walk_before < args.frame or not isfinite(args.timeout) or args.timeout <= 0:
        parser.error('Choose a valid frame, walk lead and positive timeout')
    if args.resident and not args.live_only and (args.untiler is None or not args.untiler.is_file()):
        parser.error('Provide the texture untiler for the independent resident comparison')
    if args.minimap_geography and not args.minimap:
        parser.error('--minimap-geography requires --minimap')
    if any((args.river, args.river_bed, args.terrain_albedo, args.oak_canopy, args.grass, args.grass_shapes,
            args.shoreline, args.house, args.clock_hud, args.minimap,
            args.mouth_base, args.eye_base, args.export_stream)) and not args.resident:
        parser.error('The additional scene assets use the composed resident catalog. Enable --resident.')
    if args.oak_canopy is not None and not args.oak_canopy.is_file():
        parser.error('Provide the local oak canopy archive used by the catalog')
    if args.oak_color and args.oak_canopy is None:
        parser.error('The oak grade requires the composed oak canopy archive')
    if args.frames is not None and (not args.live_only or args.frames < 1 or args.frame + args.frames - 1 > reference.MAX_LIVE_FRAME_ID):
        parser.error('Choose a valid consecutive frame count with --live-only')
    if args.export_stream and args.frames is not None and args.frames > 10000:
        parser.error('The typed scene stream supports up to 10000 source frames')
    if not all(map(isfinite, (args.yaw, args.pitch, args.zoom))) or args.zoom <= 0:
        parser.error('Choose finite camera angles and a positive zoom')
    if (args.background or args.prewarm) and not args.early:
        parser.error('Background preparation and prewarm use the early synchronous presentation path')
    run(case, *paths, args.frame, args.walk_before, args.timeout, audit_submits=args.audit_submits, early=args.early,
        resident=args.resident, untiler=args.untiler, live_only=args.live_only, count=args.frames,
        river=args.river, oak_canopy=args.oak_canopy, grass=args.grass, shoreline=args.shoreline,
        yaw=args.yaw, pitch=args.pitch, zoom=args.zoom, clock_at=None if args.clock is None else int(args.clock.timestamp()),
        measure_prepare=args.measure_prepare, grass_shapes=args.grass_shapes, background=args.background, house=args.house,
        prewarm=args.prewarm, frustum_cull=args.frustum_cull, queue_ordered=args.queue_ordered, clock_hud=args.clock_hud,
        oak_color=args.oak_color, mouth_base=args.mouth_base, eye_base=args.eye_base, river_bed=args.river_bed,
        terrain_albedo=args.terrain_albedo, export_stream=args.export_stream, minimap=args.minimap,
        minimap_geography=args.minimap_geography, external_channel=args.external_channel,
        headless_source=args.headless_source, grass_normal=args.grass_normal, grass_edge=args.grass_edge,
        foreground=args.foreground, room=args.room, field_grass=args.field_grass, waterfalls=args.waterfalls,
        field_models=args.field_models)


if __name__ == '__main__':
    main()
