"""Verify the external viewer channel and AO/wave omission on the same copied save."""
from argparse import ArgumentParser
from concurrent.futures import ThreadPoolExecutor, TimeoutError as WorkerTimeout
from datetime import datetime
from hashlib import file_digest, sha256
import json
from math import isfinite
import os
from pathlib import Path
import re
from struct import pack
import subprocess
from threading import Event
import time
from unittest.mock import patch
from uuid import uuid4

from ..capture import read_capture
from ..presentation_capture import run as present
from ..reference_capture.identity import ProcessReader, resolve
from ..world_ao.inputs import ao_enrollments, base_geometry, base_instances, source_parameters
from ..world_ao.verify_splice import SPLICE, audit_recording, check_base_transition, load_attachment
from .direct_channel_overlay import PRIVATE
from .verify_wave import verify as verify_wave
from .verify_wave_record import verify as verify_marker


PROOF = 'ao-wave-proof.raw'
VIEWER = PRIVATE / 'native-island-direct-channel/native-scene-viewer-channel.exe'
CATALOG = PRIVATE / 'native-island-minimap-geography/catalog/live-player-assets.nxs'
GRASS_EDGE_VIEWER = PRIVATE / 'native-terrain-proof/viewer-build/Release/native_scene_viewer.exe'
GRASS_EDGE_CATALOG = PRIVATE / 'native-island-grass-edge/catalog/live-player-assets.nxs'
CANOPY = PRIVATE / 'native-tree-affine/camera-oak.zs'
VALIDATION = PRIVATE / 'native-terrain-proof/validation'


def resolve_proof(case, player, timeout, stop):
    raw = case / PROOF
    pid_file = case / 'player.pid'
    deadline = time.monotonic() + timeout
    while not stop.wait(.03) and time.monotonic() < deadline:
        if pid_file.is_file() and (pid := pid_file.read_text(encoding='utf-8').strip()):
            break
    else:
        raise TimeoutError('No running copied-save player available for the bounded AO sidecar')
    reader = ProcessReader(int(pid), player)
    try:
        while not stop.wait(.03) and time.monotonic() < deadline:
            try:
                data = read_capture(raw)
            except (OSError, ValueError):
                continue
            identities = resolve(data, reader.peek)
            raw.with_suffix('.raw.identity.json').write_text(json.dumps(identities, indent=2) + '\n', encoding='utf-8')
            return
        raise TimeoutError('The AO sidecar did not finish while the copied-save player was running')
    finally:
        reader.close()


def verify_ao(case, frame, native, proof=PROOF):
    raw = case / proof
    identities = json.loads(raw.with_suffix('.raw.identity.json').read_text(encoding='utf-8'))
    scene = read_capture(raw, frame=frame)
    enrolled = ao_enrollments(scene, identities, frame)
    models = base_instances(enrolled)
    replay = frame + 1
    recording = audit_recording(scene, enrolled, frame, native)
    with (case / 'stdout.log').open(encoding='utf-8', errors='replace') as stream:
        entries = [tuple(map(int, item)) for item in SPLICE.findall(stream.read())]
    issued = int(native)
    if len(entries) != 1 or entries[0][0] != replay or entries[0][2:] != (len(models), issued, 0):
        raise ValueError(f'The direct channel AO replay did not issue its planned span: {entries}')
    params, _, _ = source_parameters(scene, case / 'romfs', frame)
    positions, indices = base_geometry(case / 'romfs')
    images = {
        'base_rgba16f': load_attachment(case, replay, 3, 97, 8, '<u2'),
        'base_depth_d32': load_attachment(case, replay, 4, 126, 4, '<u4'),
        'before_base_rgba16f': load_attachment(case, replay, 5, 97, 8, '<u2'),
        'before_base_depth_d32': load_attachment(case, replay, 6, 126, 4, '<u4'),
    }
    transition = check_base_transition(images, (params, positions, indices, models))
    if transition['winning_depth_ulp_max'] > 8 or any(value for name, value in transition.items() if name.endswith('_mismatch')):
        raise ValueError(f'The direct channel AO transition differs from the independent CPU model: {transition}')
    return dict(recording=recording, issued_native_draws=issued, transition=transition,
                authored_sha256=dict(parameters=sha256(params.uniform_bytes()).hexdigest(),
                                     placements=sha256(b''.join(sorted(pack('<12f', *model) for model in models))).hexdigest()))


def viewer_frames(log, expected):
    frames = [int(item) for item in re.findall(r'^live_frame=(\d+)$', log, re.MULTILINE)]
    total = re.findall(r'^presented_frames=(\d+)$', log, re.MULTILINE)
    if frames != list(expected) or total != [str(len(frames))] or re.search(r'Validation Error|SYNC-HAZARD|VUID-', log):
        raise ValueError(f'The viewer did not present every requested source cleanly: {frames}, total={total}')
    return frames


def run(args):
    import run_game

    case, player, viewer, assets, canopy = (getattr(args, name).resolve() for name in
                                            ('case', 'player', 'viewer', 'assets', 'canopy'))
    viewer_log = case.with_name(case.name + '-viewer.log')
    if case.exists() or viewer_log.exists() or case == PRIVATE or not case.is_relative_to(PRIVATE):
        raise ValueError('Choose a new private direct-channel proof case')
    if any(not file.is_relative_to(PRIVATE) or not file.is_file() for file in (player, viewer, assets, canopy)):
        raise ValueError('Use existing private player, viewer, asset and canopy inputs')
    grass_edge = args.grass_edge
    profile = 'grass-edge' if grass_edge else 'legacy'
    clock = int(args.clock.timestamp()) if args.clock is not None else None
    channel = 'wave-ao-' + uuid4().hex
    validation = args.validation.resolve() if args.validation else None
    viewer_env = dict(os.environ)
    if validation:
        if not validation.is_relative_to(PRIVATE) or not validation.is_dir():
            raise ValueError('Choose an existing private Vulkan validation directory')
        viewer_env.update(VK_LAYER_PATH=str(validation), VK_INSTANCE_LAYERS='VK_LAYER_KHRONOS_validation',
                          VK_LAYER_VALIDATE_SYNC='1')
    create_run = run_game.create_run
    wave_mode = '1' if args.wave == 'native' else 'stock'

    def configure(*values):
        env = create_run(*values)
        (case / 'frames').mkdir()
        env.update(NX_NATIVE_TERRAIN_CAPTURE=str(case / PROOF), NX_NATIVE_WORLD_AO=args.ao,
                   NX_NATIVE_RIVER_MATERIAL_WITNESS='1', NX_NATIVE_RIVER_WAVE_WITNESS='1',
                   NX_NATIVE_RIVER_WAVE_NATIVE=wave_mode, NX_NATIVE_RIVER_WAVE_MARKER='1',
                   NX_NATIVE_RIVER_WAVE_ORIGIN='1', NX_NATIVE_RIVER_WAVE_NONZERO='1',
                   NX_DRAW_MERGE='0', NX_VISIBLE_GROUP='0', NX_PARALLEL_PLAN='0', NX_SNAP_RAW='1')
        return env

    viewer_log.parent.mkdir(parents=True, exist_ok=True)
    stop = Event()
    with viewer_log.open('xb') as log, ThreadPoolExecutor(max_workers=1) as workers:
        display = subprocess.Popen([str(viewer), str(assets), '--follow', channel], env=viewer_env,
                                   stdout=log, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL)
        try:
            identity = workers.submit(resolve_proof, case, player, args.timeout, stop)
            with patch.object(run_game, 'create_run', configure):
                present.run(case, player, None, None, assets, args.frame, args.walk_before, args.timeout, early=True,
                            resident=True, live_only=True, count=args.frames, river=True, oak_canopy=canopy,
                            shoreline=True, grass_shapes=True, house=True, clock_hud=True, oak_color=True,
                            mouth_base=True, eye_base=True, river_bed=True, terrain_albedo=True,
                            minimap=True, minimap_geography=True, external_channel=channel, headless_source=True,
                            grass_edge=grass_edge, export_stream=grass_edge, clock_at=clock)
            identity.result(timeout=5)
            if display.wait(timeout=15):
                raise RuntimeError('The standalone viewer exited with an error')
        finally:
            stop.set()
            if display.poll() is None:
                display.terminate()
                display.wait(timeout=10)

    frames = viewer_frames(viewer_log.read_text(encoding='utf-8', errors='replace'),
                           range(args.frame, args.frame + args.frames))
    with (case / 'stdout.log').open(encoding='utf-8', errors='replace') as log:
        marker = verify_marker(log, args.frame, args.wave)
    wave = verify_wave(case, expect='native' if args.wave == 'native' else 'forced-stock', stock_case=args.stock_case)
    if not wave['synthetic'] or any(wave[key]['exact_components'] != wave[key]['components']
                                    for key in ('height_cpu', 'normal_cpu')):
        raise ValueError('The direct channel wave fields differ from their independent CPU reference')
    with player.open('rb') as binary:
        player_sha256 = file_digest(binary, 'sha256').hexdigest()
    channel_report = json.loads((case / 'native-channel.json').read_text(encoding='utf-8'))
    report = dict(profile=profile, viewer_pid=display.pid, player_pid=int((case / 'player.pid').read_text(encoding='utf-8')),
                  viewer_frames=frames, channel=channel, view_validation=bool(validation), wave_marker=marker,
                  player_sha256=player_sha256, asset_sha256=channel_report['asset_sha256'],
                  wave=wave, world_ao=verify_ao(case, args.frame, args.ao == 'record'))
    if clock is not None:
        report['clock'] = clock
    if grass_edge:
        with viewer.open('rb') as binary:
            report['viewer_sha256'] = file_digest(binary, 'sha256').hexdigest()
        for key in ('grass_normal_texture', 'grass_edge_texture', 'grass_edge_ratios', 'typed_scene_stream'):
            report[key] = channel_report[key]
    if report['viewer_pid'] == report['player_pid']:
        raise ValueError('Expected the direct viewer to run in a separate process')
    if args.stock_case:
        control = json.loads((args.stock_case / 'combined-proof.json').read_text(encoding='utf-8'))
        if (control.get('profile', 'legacy') != profile or control.get('clock') != clock or
                (grass_edge and control.get('viewer_sha256') != report['viewer_sha256']) or
                control['viewer_frames'] != frames or control['player_sha256'] != player_sha256 or
                control['asset_sha256'] != report['asset_sha256'] or control['wave_marker']['stock_draws'] != 2 or
                control['world_ao']['issued_native_draws'] != 0 or
                control['world_ao']['authored_sha256'] != report['world_ao']['authored_sha256']):
            raise ValueError('The direct-channel control does not match the native viewer and authored AO inputs')
        report['paired_ao_authored_inputs_match'] = True
    (case / 'combined-proof.json').write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
    return report


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('--case', required=True, type=Path)
    parser.add_argument('--player', required=True, type=Path)
    parser.add_argument('--viewer', type=Path)
    parser.add_argument('--assets', type=Path)
    parser.add_argument('--grass-edge', action='store_true', help='Use the typed grass-edge publisher and viewer profile')
    parser.add_argument('--canopy', type=Path, default=CANOPY)
    parser.add_argument('--validation', type=Path, default=VALIDATION if VALIDATION.is_dir() else None)
    parser.add_argument('--ao', required=True, choices=('record', 'record-fallback'))
    parser.add_argument('--wave', required=True, choices=('native', 'stock'))
    parser.add_argument('--stock-case', type=Path, help='Compare the native run against a same-player direct-channel forced-stock proof')
    parser.add_argument('--frame', type=int, default=1380)
    parser.add_argument('--frames', type=int, default=3)
    parser.add_argument('--walk-before', type=int, default=16)
    parser.add_argument('--clock', type=datetime.fromisoformat, help='ISO date and time for the copied-save proof')
    parser.add_argument('--timeout', type=float, default=120)
    args = parser.parse_args()
    args.viewer = args.viewer or (GRASS_EDGE_VIEWER if args.grass_edge else VIEWER)
    args.assets = args.assets or (GRASS_EDGE_CATALOG if args.grass_edge else CATALOG)
    if args.frame < 4 or not 3 <= args.frames <= 121 or not 0 <= args.walk_before < args.frame:
        parser.error('Choose a valid source frame, walk lead and a 3–121 frame window')
    if not isfinite(args.timeout) or args.timeout <= 0:
        parser.error('Choose a finite positive timeout')
    if args.stock_case is not None and (not args.stock_case.resolve().is_relative_to(PRIVATE) or
                                        args.wave != 'native' or args.ao != 'record'):
        parser.error('The private forced-stock case can be compared with the active native pair')
    try:
        print(json.dumps(run(args), indent=2))
    except (OSError, RuntimeError, ValueError, subprocess.TimeoutExpired, WorkerTimeout) as error:
        parser.error(str(error))


if __name__ == '__main__':
    main()
