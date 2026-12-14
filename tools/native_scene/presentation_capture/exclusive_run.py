"""Play the copied outdoor save through a native viewer with guest graphics disabled."""
from argparse import ArgumentParser
from datetime import datetime
from hashlib import file_digest
import json
from math import dist, isfinite
import os
from pathlib import Path
import re
from struct import Struct, unpack_from
import subprocess
from unittest.mock import patch
from uuid import uuid4

from . import run as present
from .exclusive_overlay import AUXILIARY_SCENE_PASSES
from ..water_capture.direct_channel_run import CANOPY, CATALOG, GRASS_EDGE_VIEWER, VALIDATION, viewer_frames


STREAM = Struct('<4sIIQI64s')
FRAME = Struct('<Q4I64x')
FRAME_PARAMETERS = ((1, 32), (2, 68), (16, 20), (32, 68), (64, 32), (256, 128), (512, 144))
SURFACE_EMISSION_MOTION = 128
SURFACE_EMISSION_RECORD = Struct('<II5f')
FRAME_FLAGS = 4 | 8 | SURFACE_EMISSION_MOTION | sum(bit for bit, _ in FRAME_PARAMETERS)
INSTANCE_SIZE = 68
BONE = Struct('<12f')
STATS = re.compile(r'^native-exclusive frame (\d+) (\d+) (\d+) (\d+) (\d+) (\d+) (\d+)$', re.MULTILINE)
PUBLICATIONS = re.compile(r'^native scene channel frame (\d+) (sent|busy)$', re.MULTILINE)
GRAPHICS_STATE = re.compile(r'^native-exclusive graphics state (\d+) ([01]) ([01]) ([01])$', re.MULTILINE)
COMMAND_STATE = re.compile(r'^native-exclusive command state (\d+) (\d+) (\d+) (\d+)$', re.MULTILINE)
HANDLE_FREE_STATE = re.compile(r'^native-exclusive handle-free state (\d+) (\d+) (\d+)$', re.MULTILINE)
ACCOUNTING_STATE = re.compile(r'^native-exclusive accounting state (\d+) (\d+)$', re.MULTILINE)
PASS_TRIAL = re.compile(r'^native-exclusive scene pass (\d+) (guest|skipped) (\d+)$', re.MULTILINE)
AUXILIARY_TRIAL = re.compile(r'^native-exclusive auxiliary pass (\d+) (\d+) (guest|skipped) (\d+)$', re.MULTILINE)
DEPTH_TRIAL = re.compile(r'^native-exclusive depth traversal (\d+) (guest|skipped)$', re.MULTILINE)
TERRAIN_STAGING = re.compile(r'^native scene terrain staging retired (\d+) (\d+)$', re.MULTILINE)


def verify_launch_isolation(source, last, stats, *, require_no_vulkan=False, require_logical_handles=False,
                            require_no_handles=False, require_account_only=False):
    require_no_handles = require_no_handles or require_account_only
    if require_logical_handles and require_no_handles:
        raise ValueError('select one command handle mode')
    expected = list(range(0, last + 1, 60))
    result = {}
    graphics = [tuple(map(int, row)) for row in GRAPHICS_STATE.findall(source)]
    if graphics or require_no_vulkan:
        samples = [row for row in graphics if row[0] <= last]
        if ([row[0] for row in samples] != expected or any(any(row[1:]) for row in graphics) or
                'native-exclusive unexpected Vulkan' in source):
            raise ValueError('the game process did not stay free of Vulkan from launch')
        result.update(vulkan_loader=False, vulkan_instance=False, vulkan_device=False,
                      graphics_state_samples=len(samples), last_graphics_sample=samples[-1][0])
    commands = [tuple(map(int, row)) for row in COMMAND_STATE.findall(source)]
    if commands or require_logical_handles or require_no_handles:
        samples = [row for row in commands if row[0] <= last]
        if ([row[0] for row in samples] != expected or any(row[3] for row in commands) or
                any(row[3] for row in stats) or 'native-exclusive unexpected command-list access' in source):
            raise ValueError('the route reached the legacy command-list storage or replay queue')
        sampled_at, issued, submitted, _ = samples[-1]
        if require_no_handles:
            empty = [tuple(map(int, row)) for row in HANDLE_FREE_STATE.findall(source)]
            empty_samples = [row for row in empty if row[0] <= last]
            if ([row[0] for row in empty_samples] != expected or not empty_samples[-1][1] or
                    any(row[2] for row in empty) or any(row[1] or row[2] for row in commands) or
                    'native-exclusive unexpected handle argument' in source):
                raise ValueError('the route did not keep every command handle empty from launch')
            result.update(retired_recording_ends=empty_samples[-1][1], nonempty_handle_arguments=0)
        elif not issued or not submitted:
            raise ValueError('the route did not exercise logical command handles and submits')
        result.update(legacy_command_list_accesses=0, discarded_legacy_lists=0, command_state_frame=sampled_at,
                      logical_handles_issued=issued, logical_handles_submitted=submitted)
    if require_account_only:
        accounting = [tuple(map(int, row)) for row in ACCOUNTING_STATE.findall(source)]
        if ([frame for frame, _ in accounting if frame <= last] != expected or any(row[1] for row in accounting) or
                'native-exclusive unexpected legacy record' in source or not stats or not stats[-1][1]):
            raise ValueError('the route did not stay on payload-free command accounting')
        result.update(legacy_record_entries=0, account_only=True)
    return result


def read_motion_size(count):
    if not 0 < count <= 256:
        raise ValueError('invalid surface emission motion count')
    return count * SURFACE_EMISSION_RECORD.size


def frame_parameter_end(data, offset, flags):
    offset += sum(size for bit, size in FRAME_PARAMETERS if flags & bit)
    if flags & SURFACE_EMISSION_MOTION:
        count, = unpack_from('<I', data, offset)
        offset += 4 + read_motion_size(count)
    return offset


def resident_walk(stream, mesh, first, last, digest, *, field_grass_meshes=(), waterfall_meshes=(),
                  field_model_meshes=(), road_meshes=()):
    data = stream.read_bytes()
    magic, _, _, source, count, catalog = STREAM.unpack_from(data)
    if magic != b'NXF1' or (source, count) != (first, last - first + 1) or catalog.decode() != digest:
        raise ValueError('exclusive walk stream has a different source window or catalog')
    offset = STREAM.size
    origins = []
    lighting_frames = 0
    tracked = {name: (frozenset(slots), []) for name, slots in
               (('field_grass', field_grass_meshes), ('waterfall', waterfall_meshes),
                ('field_model', field_model_meshes), ('road', road_meshes)) if slots}
    for expected in range(first, last + 1):
        frame, flags, instances, bones, sprites = FRAME.unpack_from(data, offset)
        if frame != expected or flags & ~FRAME_FLAGS:
            raise ValueError('exclusive walk stream has an invalid typed frame')
        lighting_frames += bool(flags & 32)
        offset = frame_parameter_end(data, offset + FRAME.size, flags)
        instance_meshes = [unpack_from('<I', data, offset + index * INSTANCE_SIZE)[0]
                           for index in range(instances)]
        bodies = [index for index, instance_mesh in enumerate(instance_meshes) if instance_mesh == mesh]
        for slots, counts in tracked.values():
            counts.append(sum(instance_mesh in slots for instance_mesh in instance_meshes))
        if len(bodies) != 1 or not flags & 4:
            raise ValueError(f'expected one moving resident body at source {frame}')
        palettes = offset + instances * INSTANCE_SIZE
        bone_start, = unpack_from('<I', data, palettes + bodies[0] * 4)
        if bone_start >= bones:
            raise ValueError(f'resident body has no live palette at source {frame}')
        pose = BONE.unpack_from(data, palettes + instances * 4 + bone_start * BONE.size)
        if not all(map(isfinite, pose)):
            raise ValueError(f'invalid world-space resident palette at source {frame}')
        if frame > first:
            origins.append((pose[3], pose[11]))
        offset += instances * INSTANCE_SIZE + bones * BONE.size + sprites * 52
        offset += instances * 4 * (bool(flags & 4) + bool(flags & 8))
    if offset != len(data):
        raise ValueError('unconsumed exclusive walk stream data')
    motion = max(dist(origins[0], current) for current in origins)
    if motion < 1 or len(set(origins)) < 3:
        raise ValueError('the typed resident did not move after the takeover')
    motion_proof = dict(unique_resident_palette_positions=len(set(origins)), max_horizontal_displacement=motion)
    if lighting_frames:
        motion_proof['outdoor_lighting_frames'] = lighting_frames
    for name, (_, counts) in tracked.items():
        if name in ('field_grass', 'field_model') and not any(counts):
            raise ValueError(f'the walk did not publish any of the catalogued {name.replace("_", " ")} meshes')
        motion_proof[f'{name}_frames'] = sum(count > 0 for count in counts)
        motion_proof[f'peak_{name}_instances'] = max(counts)
    return motion_proof


def verify(case, log, frame, count, catalog, *, from_launch=False, guest_pass=None, auxiliary_passes=None,
           depth_traversal=None, no_handles=False, account_only=False, skip_terrain_staging=False, live_field=False):
    last = frame + count - 1
    source = (case / 'stdout.log').read_text(encoding='utf-8', errors='replace')
    publications = [(int(source_id), outcome) for source_id, outcome in PUBLICATIONS.findall(source)]
    if [source_id for source_id, _ in publications] != list(range(frame, last + 1)):
        raise ValueError('the live source did not produce every scene in the walk')
    sent = [source_id for source_id, outcome in publications if outcome == 'sent']
    if not sent or sent[0] != frame or sent[-1] != last:
        raise ValueError('the viewer did not receive the handoff and final scene')
    presented = viewer_frames(log, sent)
    starts = re.findall(r'^native-exclusive (launch|handoff) (\d+)$', source, re.MULTILINE)
    first = 0 if from_launch else frame + 1
    expected_start = ('launch', '0') if from_launch else ('handoff', str(frame))
    rows = [tuple(map(int, row)) for row in STATS.findall(source)]
    rows = [row for row in rows if row[0] <= last]
    if starts != [expected_start] or [row[0] for row in rows] != list(range(first, last + 1)):
        raise ValueError(f'exclusive mode did not cover the walk through source {last}')
    if any(stray or invalid for _, _, stray, _, _, _, invalid in rows):
        raise ValueError('exclusive mode recorded an unexpected GPU command or unmapped CPU counter')
    walk = [row for row in rows if row[0] > frame]
    if any(later[1] <= earlier[1] or later[4] <= earlier[4] or later[5] <= earlier[5]
           for earlier, later in zip(walk, walk[1:])):
        raise ValueError('expected live graphics submission and CPU counter activity during the walk')
    _, omitted, _, lists, submits, counters, _ = rows[-1]
    trial = {}
    if no_handles or account_only or skip_terrain_staging or any(
            mode is not None for mode in (guest_pass, auxiliary_passes, depth_traversal)):
        if not from_launch:
            raise ValueError('the guest scene pass trial requires launch-exclusive mode')
        accounting = account_only or skip_terrain_staging
        trial.update(verify_launch_isolation(source, last, rows, require_no_vulkan=True,
                                             require_logical_handles=not (no_handles or accounting),
                                             require_no_handles=no_handles, require_account_only=accounting))
    if guest_pass is not None:
        outcome = 'skipped' if guest_pass == '1' else 'guest'
        measured = [(int(source_id), mode) for source_id, mode, _ in PASS_TRIAL.findall(source)]
        if measured != [(source_id, outcome) for source_id in sent]:
            raise ValueError('guest scene pass trial must match the published native frames')
        trial.update(guest_pass_outcome=outcome, guest_pass_frames=len(measured))
    if auxiliary_passes is not None:
        outcome = 'skipped' if auxiliary_passes == '1' else 'guest'
        receipts = set(sent)
        stages = {str(stage): 0 for stage, _, _ in AUXILIARY_SCENE_PASSES}
        seen = set()
        for source_id, stage, mode, _ in AUXILIARY_TRIAL.findall(source):
            key = int(source_id), stage
            if key[0] not in receipts or stage not in stages or key in seen or mode != outcome:
                raise ValueError('auxiliary pass trial did not match the same-frame native publications')
            seen.add(key)
            stages[stage] += 1
        if not seen:
            raise ValueError('the walk did not exercise any auxiliary scene passes')
        trial.update(auxiliary_pass_outcome=outcome, auxiliary_pass_frames=stages)
    if depth_traversal is not None:
        outcome = 'skipped' if depth_traversal == '1' else 'guest'
        trials = DEPTH_TRIAL.findall(source)
        sources = [int(source_id) for source_id, _ in trials]
        if not sources or sources != sorted(sources) or sources[0] < frame or sources[-1] > last:
            raise ValueError('the depth traversal trial did not match the native walk')
        if any(mode != outcome for _, mode in trials):
            raise ValueError('the depth traversal trial reported conflicting modes')
        trial.update(depth_traversal_outcome=outcome, depth_traversal_frames=len(set(sources)),
                     depth_traversal_calls=len(sources))
    if skip_terrain_staging:
        retired = [(int(source_id), int(nodes)) for source_id, nodes in TERRAIN_STAGING.findall(source)]
        sources = [source_id for source_id, _ in retired]
        if (not retired or sources != sorted(set(sources)) or sources[0] < frame or sources[-1] > last or
                any(nodes <= 0 for _, nodes in retired)):
            raise ValueError('the terrain staging bypass did not match the native walk')
        trial.update(terrain_staging_frames=len(sources), terrain_nodes_without_staging=sum(nodes for _, nodes in retired))
    if live_field:
        patches = [tuple(map(int, row)) for row in re.findall(
            r'^native scene live field grid: frame (\d+) covered (\d+) terrain (\d+) rivers (\d+)$',
            source, re.MULTILINE)]
        if ([row[0] for row in patches] != list(range(frame, last + 1)) or
                any(not covered for _, covered, _, _ in patches)):
            raise ValueError('the viewer did not receive the expanded live field on every source frame')
        trial.update(live_field_frames=len(patches), min_live_field_overlap=min(row[1] for row in patches),
                     peak_live_field_terrain=max(row[2] for row in patches), peak_live_field_rivers=max(row[3] for row in patches))
    profile = json.loads(catalog.with_suffix('.json').read_text(encoding='utf-8'))
    field = profile.get('field_models', {})
    field_start = field.get('first_mesh', 0)
    roads = profile.get('road_models', {})
    road_start = roads.get('first_mesh', 0)
    motion = resident_walk(case / 'native-scene.nxf', profile['first_actor_mesh'], frame, last, profile['asset_sha256'],
                           field_grass_meshes=profile.get('field_grass_meshes', ()),
                           waterfall_meshes=profile.get('waterfall_meshes', ()),
                           field_model_meshes=range(field_start, field_start + field.get('mesh_count', 0)),
                           road_meshes=range(road_start, road_start + roads.get('mesh_count', 0)))
    foreground = {}
    if 'foreground' in profile:
        objects = [(int(source_id), int(count)) for source_id, count in re.findall(
            r'^native scene live foreground: frame (\d+) objects (\d+) instances \d+$', source, re.MULTILINE)]
        if not objects or any(not frame <= source_id <= last or count <= 0 for source_id, count in objects):
            raise ValueError('the expanded scene did not publish any registered foreground objects')
        foreground = dict(foreground_frames=len(objects), max_foreground_objects=max(count for _, count in objects))
    return dict(scene_source_frames=count, viewer_source_frames=len(presented),
                viewer_busy_source_frames=[source_id for source_id, outcome in publications if outcome == 'busy'],
                first_exclusive_frame=first,
                last_exclusive_frame=last, omitted_graphics_commands=omitted, discarded_lists=lists,
                skipped_gpu_submits=submits, cpu_counter_completions=counters, **motion, **foreground, **trial)


def run(case, player, frame, count, *, from_launch=False, assets=CATALOG, viewer=GRASS_EDGE_VIEWER,
        yaw=0.0, pitch=0.0, zoom=1.0, clock=None, orbit=False, guest_pass=None, auxiliary_passes=None,
        depth_traversal=None, no_handles=False, account_only=False, skip_terrain_staging=False, shadows=False,
        live_field=False, deadline_trace=False):
    import run_game

    if case.exists() or any(not path.is_file() for path in (player, assets, viewer)):
        raise ValueError('choose a new local case and existing player, asset catalog and viewer files')
    if not all(map(isfinite, (yaw, pitch, zoom))) or zoom <= 0:
        raise ValueError('choose finite camera angles and a positive zoom')
    if guest_pass is not None and (guest_pass not in ('0', '1') or not from_launch):
        raise ValueError('the guest scene pass trial requires --from-launch and a mode of 0 or 1')
    if auxiliary_passes is not None and (auxiliary_passes not in ('0', '1') or not from_launch):
        raise ValueError('the auxiliary scene pass trial requires --from-launch and a mode of 0 or 1')
    if depth_traversal is not None and (depth_traversal not in ('0', '1') or not from_launch):
        raise ValueError('the depth traversal trial requires --from-launch and a mode of 0 or 1')
    if no_handles and not from_launch:
        raise ValueError('--no-handles requires --from-launch')
    if account_only and not no_handles:
        raise ValueError('--account-only requires --no-handles')
    if skip_terrain_staging and not account_only:
        raise ValueError('--skip-terrain-staging requires --account-only')
    if deadline_trace and not from_launch:
        raise ValueError('--deadline-trace requires --from-launch')
    profile = json.loads(assets.with_suffix('.json').read_text(encoding='utf-8'))
    channel = 'exclusive-' + uuid4().hex
    viewer_log = case.with_name(case.name + '-viewer.log')
    environment = dict(os.environ, VK_LAYER_PATH=str(VALIDATION), VK_INSTANCE_LAYERS='VK_LAYER_KHRONOS_validation',
                       VK_LAYER_VALIDATE_SYNC='1')
    create_run = run_game.create_run

    def configure(run_dir, clock, cold, walk_start, walk_end, startup_a_until):
        if guest_pass is not None:
            startup_a_until = min(startup_a_until, 1200)
        env = create_run(run_dir, clock, cold or from_launch, walk_start, walk_end, startup_a_until)
        env.update(NX_NATIVE_SCENE_TAKEOVER_AFTER=str(0 if from_launch else frame),
                   NX_VISIBLE_GROUP='0', NX_DRAW_MERGE='0',
                   NX_LIVE='0', NX_FRAMEGEN='0')
        if guest_pass is not None:
            env['NX_NATIVE_SCENE_SKIP_GUEST_PASS'] = guest_pass
        if auxiliary_passes is not None:
            env['NX_NATIVE_SCENE_SKIP_AUXILIARY_PASSES'] = auxiliary_passes
        if depth_traversal is not None:
            env['NX_NATIVE_SCENE_SKIP_DEPTH_TRAVERSAL'] = depth_traversal
        if no_handles:
            env['NX_NATIVE_SCENE_NO_HANDLES'] = '1'
        if account_only:
            env['NX_NATIVE_SCENE_ACCOUNT_ONLY'] = '1'
        if skip_terrain_staging:
            env['NX_NATIVE_SCENE_SKIP_TERRAIN_STAGING'] = '1'
        if live_field:
            env['NX_NATIVE_SCENE_LIVE_FIELD_MAP'] = '1'
        if deadline_trace:
            env['NX_NATIVE_SCENE_DEADLINES'] = '1'
        if orbit:
            orbit_end = min(frame + count, frame + 192)
            env['NX_INPUT'] += ''.join(f',{source_id}:RRight' for source_id in range(frame + 32, orbit_end, 8))
        return env

    command = [str(viewer), str(assets), '--follow', channel, '--frustum-cull']
    if shadows:
        command.append('--shadows')
    deadline_log = case.with_name(case.name + '-viewer-deadlines.bin')
    minimum_finish_frame = 0
    if deadline_trace:
        command.extend(('--deadline-trace', str(deadline_log)))
        # The source flushes its binary trace every 60 frames, including after the viewer closes.
        last = frame + count - 1
        minimum_finish_frame = (last + 59) // 60 * 60 + 2
    with viewer_log.open('xb') as log:
        viewer_process = subprocess.Popen(command, env=environment, stdout=log,
                                          stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL)
        try:
            with patch.object(run_game, 'create_run', configure):
                present.run(case, player, None, None, assets, frame, 18, 150, early=True, resident=True,
                            live_only=True, count=count, river=True, oak_canopy=CANOPY, shoreline=True,
                            grass_shapes=True, house=True, clock_hud=True, oak_color=True, mouth_base=True,
                            eye_base=True, river_bed=True, terrain_albedo=True, minimap=True, minimap_geography=True,
                            external_channel=channel, headless_source=True, export_stream=True,
                            foreground='foreground' in profile,
                            room=any(key in profile for key in ('room', 'facility', 'facilities')),
                            field_grass=bool(profile.get('field_grass_meshes')),
                            waterfalls=bool(profile.get('waterfall_meshes')),
                            field_models='field_models' in profile,
                            yaw=yaw, pitch=pitch, zoom=zoom, clock_at=None if clock is None else int(clock.timestamp()),
                            minimum_finish_frame=minimum_finish_frame)
            if viewer_process.wait(timeout=15):
                raise RuntimeError('the native viewer exited with an error')
        finally:
            if viewer_process.poll() is None:
                viewer_process.terminate()
                viewer_process.wait(timeout=10)
    viewer_output = viewer_log.read_text(encoding='utf-8', errors='replace')
    proof = verify(case, viewer_output, frame, count, assets,
                   from_launch=from_launch, guest_pass=guest_pass, auxiliary_passes=auxiliary_passes,
                   depth_traversal=depth_traversal, no_handles=no_handles, account_only=account_only,
                   skip_terrain_staging=skip_terrain_staging, live_field=live_field)
    proof.update(camera=dict(yaw=yaw, pitch=pitch, zoom=zoom, orbit=orbit),
                 clock=clock.isoformat() if clock else '2026-11-22T10:00:00')
    if shadows:
        stats = re.search(r'^shadow_frames=(\d+) shadow_draws=(\d+)$', viewer_output, re.MULTILINE)
        if stats is None or int(stats[1]) == 0:
            raise RuntimeError('the native viewer did not render any outdoor shadows')
        proof.update(shadow_frames=int(stats[1]), shadow_draws=int(stats[2]))
    if deadline_trace:
        from .deadlines import summarize

        proof['deadlines'] = summarize(case / 'source-deadlines.bin', deadline_log, frame, frame + count - 1)
    with player.open('rb') as file:
        proof['player_sha256'] = file_digest(file, 'sha256').hexdigest()
    (case / 'exclusive-proof.json').write_text(json.dumps(proof, indent=2) + '\n', encoding='utf-8')
    return proof


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('--case', required=True, type=Path)
    parser.add_argument('--player', required=True, type=Path)
    parser.add_argument('--assets', type=Path, default=CATALOG)
    parser.add_argument('--viewer', type=Path, default=GRASS_EDGE_VIEWER)
    parser.add_argument('--frame', type=int, default=1378)
    parser.add_argument('--frames', type=int, default=121)
    parser.add_argument('--from-launch', action='store_true', help='Disable guest graphics before the first frame')
    parser.add_argument('--yaw', type=float, default=0.0)
    parser.add_argument('--pitch', type=float, default=0.0)
    parser.add_argument('--zoom', type=float, default=1.0)
    parser.add_argument('--clock', type=datetime.fromisoformat, help='Freeze the local game clock at this ISO date and time')
    parser.add_argument('--orbit', action='store_true', help='Sweep the camera while walking')
    parser.add_argument('--shadows', action='store_true', help='Render native directional shadows')
    parser.add_argument('--deadline-trace', action='store_true', help='Measure source and viewer slack against the game pacer')
    parser.add_argument('--live-field', action='store_true', help='Render distant terrain from the live field grid')
    parser.add_argument('--guest-pass', choices=('0', '1'), help='Measure or retire the captured guest scene pass')
    parser.add_argument('--auxiliary-passes', choices=('0', '1'),
                        help='Measure or retire the follow-up guest scene passes')
    parser.add_argument('--depth-traversal', choices=('0', '1'),
                        help='Measure or retire the guest depth list traversal')
    parser.add_argument('--no-handles', action='store_true', help='Use empty command handles from launch')
    parser.add_argument('--account-only', action='store_true', help='Bypass payload processing in the NVN handlers')
    parser.add_argument('--skip-terrain-staging', action='store_true',
                        help='Bypass guest draw staging for terrain already captured by the native source')
    args = parser.parse_args()
    if args.frame <= 18 or not 4 <= args.frames <= 601:
        parser.error('choose a walking source frame and 4 to 601 frames')
    try:
        print(json.dumps(run(args.case.resolve(), args.player.resolve(), args.frame, args.frames,
                             from_launch=args.from_launch, assets=args.assets.resolve(), viewer=args.viewer.resolve(),
                             yaw=args.yaw, pitch=args.pitch, zoom=args.zoom, clock=args.clock, orbit=args.orbit,
                             guest_pass=args.guest_pass, auxiliary_passes=args.auxiliary_passes,
                             depth_traversal=args.depth_traversal, no_handles=args.no_handles,
                             account_only=args.account_only, skip_terrain_staging=args.skip_terrain_staging,
                             shadows=args.shadows, live_field=args.live_field, deadline_trace=args.deadline_trace), indent=2))
    except (OSError, RuntimeError, ValueError) as error:
        parser.error(str(error))


if __name__ == '__main__':
    main()
