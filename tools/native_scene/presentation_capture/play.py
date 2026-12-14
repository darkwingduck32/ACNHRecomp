"""Play an isolated save in the Windows native Vulkan viewer."""

from argparse import ArgumentParser, SUPPRESS
from configparser import ConfigParser
from contextlib import contextmanager
import ctypes
from ctypes import wintypes
from datetime import datetime
from hashlib import file_digest
import json
import mmap
import os
from pathlib import Path
import subprocess
from time import monotonic, sleep
from uuid import uuid4

from ..reference_capture.live_assets import terrain_catalog
from ..reference_capture.overlay import verify_inputs
from .run import validate_resident_assets


SESSION_FILE = 'native-session.json'
MANAGED_PLAYER = b'native scene managed session attached'
GAME_DIRECTORIES = ('analysis', 'exefs', 'romfs', 'spirv')
SAVE_FILES = ('main.dat', 'mainHeader.dat')


def read_profile(assets, player):
    profile = json.loads(assets.with_suffix('.json').read_text(encoding='ascii'))
    with assets.open('rb') as snapshot:
        digest = file_digest(snapshot, 'sha256').hexdigest()
    if digest != profile.get('asset_sha256'):
        raise ValueError('The native scene catalog differs from its manifest')
    if profile.get('clock_runtime'):
        clock_slot = assets.with_name('live-clock-atlas-slot.txt')
        if not clock_slot.is_file() or clock_slot.read_text(encoding='ascii').strip() != str(profile['clock_texture']):
            raise ValueError('The runtime clock slot differs from the scene catalog')
    picker = profile.get('road_picker', {})
    if picker.get('runtime'):
        picker_slot = assets.with_name('live-road-picker-atlas-slot.txt')
        if not picker_slot.is_file() or picker_slot.read_text(encoding='ascii').strip() != str(picker['texture']):
            raise ValueError('The runtime road picker slot differs from the scene catalog')
    if 'nook_phone' in profile:
        phone_slot = assets.with_name('live-nook-phone-atlas-slot.txt')
        if not phone_slot.is_file() or phone_slot.read_text(encoding='ascii').strip() != str(profile['nook_phone']['texture']):
            raise ValueError('The runtime phone slot differs from the scene catalog')
    if 'reaction_wheel' in profile:
        wheel_slot = assets.with_name('live-reaction-wheel-atlas-slot.txt')
        if not wheel_slot.is_file() or wheel_slot.read_text(encoding='ascii').strip() != str(profile['reaction_wheel']['texture']):
            raise ValueError('The runtime reaction wheel slot differs from the scene catalog')
    if 'reaction_list' in profile:
        list_slot = assets.with_name('live-reaction-list-atlas-slot.txt')
        if not list_slot.is_file() or list_slot.read_text(encoding='ascii').strip() != str(profile['reaction_list']['texture']):
            raise ValueError('The runtime reaction list slot differs from the scene catalog')
    dialogue = profile.get('dialogue', profile.get('hud_text', {}))
    if dialogue.get('runtime'):
        path = assets.with_name('live-dialogue-atlas.txt')
        if not path.is_file():
            raise ValueError('The runtime dialogue glyph table is missing')
        with path.open('rb') as glyphs:
            slot = glyphs.readline().strip()
            glyphs.seek(0)
            if file_digest(glyphs, 'sha256').hexdigest() != dialogue.get('atlas_sha256'):
                raise ValueError('The runtime dialogue glyph table differs from the scene catalog')
        if slot != str(dialogue['texture']).encode('ascii'):
            raise ValueError('The runtime dialogue slot differs from the scene catalog')
    with player.open('rb') as source, mmap.mmap(source.fileno(), 0, access=mmap.ACCESS_READ) as image:
        if image.find(MANAGED_PLAYER) < 0:
            raise ValueError('Link the player with the managed native scene overlay before launching')
        if image.find(digest.encode('ascii')) < 0:
            raise ValueError('The native player was linked for a different scene catalog')
    return profile


def validate_seed(assets, game, save, profile):
    if any(not (save / name).is_file() for name in SAVE_FILES):
        raise ValueError('Choose a copied device save containing main.dat and mainHeader.dat')
    terrain = dict(river_bed=bool(profile.get('river_bed')), field_grass=bool(profile.get('field_grass_meshes')),
                   waterfalls=bool(profile.get('waterfall_meshes')))
    romfs = game / 'romfs'
    validate_resident_assets(
        assets, terrain_catalog(romfs, **terrain), romfs=romfs, river=profile.get('river_mesh') is not None,
        oaks=profile.get('oak_mesh') is not None, grass=profile.get('grass_mesh') is not None,
        grass_shapes=bool(profile.get('grass_meshes')), shore_save=save if 'shoreline' in profile else None,
        house_save=save if 'house' in profile else None, clock_hud='clock_texture' in profile,
        oak_color=bool(profile.get('oak_color')), mouth_base='mouth' in profile, eye_base='eye' in profile,
        river_bed=terrain['river_bed'], terrain_albedo=bool(profile.get('terrain_albedo')),
        minimap_save=save if 'minimap_texture' in profile else None,
        minimap_geography=bool(profile.get('minimap_geography')), grass_normal='grass_normal_texture' in profile,
        grass_edge='grass_edge_texture' in profile, foreground='foreground' in profile,
        room=any(key in profile for key in ('room', 'facility', 'facilities')), field_models='field_models' in profile)


@contextmanager
def session_lock(session):
    import msvcrt

    with (session / 'native-session.lock').open('ab') as lock:
        lock.seek(0)
        try:
            msvcrt.locking(lock.fileno(), msvcrt.LK_NBLCK, 1)
        except OSError as error:
            raise ValueError('This copied session is already open') from error
        yield


def prepare_session(session, game, save, clock, identity):
    from shutil import copy2, copytree

    directories = (*GAME_DIRECTORIES, 'aoc') if (game / 'aoc').is_dir() else GAME_DIRECTORIES
    copytree(save, session / 'user/device_save')
    shell = '''
    $ErrorActionPreference = 'Stop'
    foreach ($name in $env:ACNH_NATIVE_GAME_DIRECTORIES.Split(',')) {
        New-Item -ItemType Junction -Path (Join-Path $env:ACNH_NATIVE_SESSION $name) `
            -Target (Join-Path $env:ACNH_NATIVE_GAME $name) | Out-Null
    }
    '''
    subprocess.run(['powershell.exe', '-NoProfile', '-NonInteractive', '-Command', shell], check=True,
                   env=dict(os.environ, ACNH_NATIVE_GAME_DIRECTORIES=','.join(directories),
                            ACNH_NATIVE_SESSION=str(session), ACNH_NATIVE_GAME=str(game)),
                   creationflags=subprocess.CREATE_NO_WINDOW)
    for name in ('game.ini', 'users.txt'):
        copy2(game / name, session / name)

    config = ConfigParser(interpolation=None)
    config.read(game / 'config.ini', encoding='utf-8-sig')
    for section in ('video', 'game', 'camera', 'gameplay', 'online', 'discord'):
        if not config.has_section(section):
            config.add_section(section)
    config['video'].update(fullscreen='0', mode='handheld', resolution='native', frame_rate='30',
                           temporal='off', frame_gen='off', hdr='off')
    config['game'].update(time_travel_enabled='0', time_travel_offset='0', clock_speed='1',
                          clock_frozen_at='', mods='')
    if clock is not None:
        config['game'].update(clock_speed='0', clock_frozen_at=str(int(clock.timestamp())))
    config['camera'].update(enabled='1', replace_models='1', reduce_fog='1', fov_degrees='31', reset_zoom_pct='100')
    config['gameplay']['extended_tool_durability'] = '0'
    config['online']['enabled'] = config['discord']['enabled'] = '0'
    with (session / 'config.ini').open('w', encoding='utf-8') as target:
        config.write(target)
    (session / SESSION_FILE).write_text(json.dumps(identity, indent=2) + '\n', encoding='utf-8')


def source_environment(session, logs, profile, channel, *, mute, deadlines):
    env = {name: value for name, value in os.environ.items() if not name.upper().startswith('NX_')}
    env.update(NX_DATA_ROOT=str(session), NX_LOG=str(logs / 'nx.log'), NX_MOD_FETCH='0', NX_HEADLESS='1',
               NX_LIVE='0', NX_PIPELINED='0', NX_ASYNC_GPU='0', NX_PRESENT_THREAD='0', NX_REPLAY_THREAD='0',
               NX_PARALLEL_REPLAY='0', NX_VISIBLE_GROUP='0', NX_DRAW_MERGE='0', NX_FRAMEGEN='0',
               NX_GAME_FRAME_PACING='1', NX_NATIVE_SCENE_CHANNEL=channel, NX_NATIVE_SCENE_MANAGED='1',
               NX_NATIVE_SCENE_INPUT='1', NX_NATIVE_SCENE_TAKEOVER_AFTER='0', NX_NATIVE_SCENE_NO_HANDLES='1',
               NX_NATIVE_SCENE_ACCOUNT_ONLY='1', NX_NATIVE_SCENE_LIVE_PRODUCERS='1',
               NX_NATIVE_SCENE_LIVE_TERRAIN=profile['terrain_fingerprint'], NX_NATIVE_TERRAIN_FRAME='2',
               NX_NATIVE_SCENE_LIVE_FRAMES=str((1 << 48) - 2), NX_NATIVE_SCENE_LIVE_PLAYER='1',
               NX_NATIVE_SCENE_LIVE_DRUM='1', NX_NATIVE_SCENE_LIVE_FIELD_MAP='1',
               NX_NATIVE_SCENE_SKIP_GUEST_PASS='1', NX_NATIVE_SCENE_SKIP_AUXILIARY_PASSES='1',
               NX_NATIVE_SCENE_SKIP_DEPTH_TRAVERSAL='1', NX_NATIVE_SCENE_SKIP_TERRAIN_STAGING='1')
    features = dict(RIVER=profile.get('river_mesh') is not None, OAKS=profile.get('oak_mesh') is not None,
                    SHORE='shoreline' in profile, HOUSE='house' in profile, GRASS=profile.get('grass_mesh') is not None,
                    GRASS_EDGE='grass_edge_texture' in profile, FOREGROUND='foreground' in profile,
                    ROOM=profile.get('stream_rooms') or profile.get('stream_facilities') or
                    any(key in profile for key in ('room', 'facility', 'facilities')),
                    FIELD_MODELS='field_models' in profile, CLOCK='clock_texture' in profile,
                    MINIMAP='minimap_texture' in profile, DIALOGUE='dialogue' in profile,
                    ROAD_PICKER='road_picker' in profile)
    env.update({f'NX_NATIVE_SCENE_LIVE_{name}': '1' for name, enabled in features.items() if enabled})
    if profile.get('stream_field_props'):
        env['NX_NATIVE_SCENE_STREAM_FIELD_PROPS'] = '1'
    if profile.get('stream_facilities'):
        env['NX_NATIVE_SCENE_STREAM_FACILITIES'] = '1'
    if profile.get('stream_rooms'):
        env['NX_NATIVE_SCENE_STREAM_ROOMS'] = '1'
    if features['MINIMAP']:
        env['NX_NATIVE_SCENE_LIVE_MINIMAP_FINGERPRINT'] = profile['minimap_fingerprint']
    if mute:
        env['NX_MUTE'] = '1'
    if deadlines:
        env['NX_NATIVE_SCENE_DEADLINES'] = '1'
    return env


@contextmanager
def signals(channel):
    kernel = ctypes.WinDLL('kernel32', use_last_error=True)
    kernel.CreateEventW.argtypes = (ctypes.c_void_p, wintypes.BOOL, wintypes.BOOL, wintypes.LPCWSTR)
    kernel.CreateEventW.restype = wintypes.HANDLE
    kernel.CloseHandle.argtypes = kernel.SetEvent.argtypes = (wintypes.HANDLE,)
    kernel.WaitForSingleObject.argtypes = (wintypes.HANDLE, wintypes.DWORD)
    kernel.WaitForSingleObject.restype = wintypes.DWORD
    handles = []
    try:
        for suffix in ('ready', 'stop'):
            handle = kernel.CreateEventW(None, True, False, f'Local\\ACNH.NativeScene.v1.{channel}.{suffix}')
            if not handle:
                raise ctypes.WinError(ctypes.get_last_error())
            handles.append(handle)
            if ctypes.get_last_error() == 183:  # ERROR_ALREADY_EXISTS
                raise RuntimeError('The managed native scene channel is already in use')
        ready, stop = handles
        yield (lambda: kernel.WaitForSingleObject(ready, 0) == 0,
               lambda: kernel.SetEvent(stop))
    finally:
        for handle in handles:
            kernel.CloseHandle(handle)


def supervise(player, command, env, logs, channel):
    source = viewer = None
    with signals(channel) as (ready, request_stop), (logs / 'source.log').open('xb') as source_log, \
            (logs / 'viewer.log').open('xb') as viewer_log:
        try:
            viewer_env = os.environ.copy()
            if env.get('NX_NATIVE_SCENE_FURNITURE') == '1':
                repo = str(Path(__file__).resolve().parents[3])
                inherited = viewer_env.get('PYTHONPATH')
                viewer_env['PYTHONPATH'] = os.pathsep.join((repo, inherited)) if inherited else repo
            viewer = subprocess.Popen(command, cwd=logs, stdin=subprocess.DEVNULL, stdout=viewer_log,
                                      stderr=subprocess.STDOUT, env=viewer_env)
            source = subprocess.Popen([str(player)], cwd=logs, env=env, stdin=subprocess.DEVNULL,
                                      stdout=source_log, stderr=subprocess.STDOUT, creationflags=subprocess.CREATE_NO_WINDOW)
            startup_deadline = monotonic() + 20
            attached = False
            while viewer.poll() is None and source.poll() is None:
                if not attached:
                    attached = ready()
                    if attached:
                        print('Native game source connected. Continue in the viewer.', flush=True)
                    elif monotonic() > startup_deadline:
                        raise RuntimeError('The game did not connect to the native session')
                sleep(.05)
            if source.poll() is not None:
                raise RuntimeError(f'The game source exited before shutdown with status {source.returncode}')
            if viewer.returncode:
                raise RuntimeError(f'The native viewer exited with status {viewer.returncode}')
        finally:
            try:
                if source is not None and source.poll() is None:
                    try:
                        if not request_stop():
                            raise ctypes.WinError(ctypes.get_last_error())
                        source.wait(timeout=10)
                    except (OSError, subprocess.TimeoutExpired) as error:
                        source.terminate()
                        source.wait(timeout=5)
                        raise RuntimeError('The copied game session required a forced stop') from error
            finally:
                if viewer is not None and viewer.poll() is None:
                    viewer.terminate()
                    viewer.wait(timeout=5)
        if source is not None and source.returncode:
            raise RuntimeError(f'The game source stopped with status {source.returncode}')


def play(game, save, session, player, viewer, assets, *, clock=None, mute=False, deadlines=False,
         live_assets=False, furniture_untiler=None, live_minimap=False, live_shoreline=False, live_roads=False,
         live_house=False, live_field_props=False, reaction_particles=False, authored_pocket_art=False):
    if os.name != 'nt':
        raise ValueError('The managed native viewer requires Windows')
    if session.is_relative_to(game) or game.is_relative_to(session):
        raise ValueError('Choose a session directory separate from the prepared game directory')
    if any(not (game / folder).is_dir() for folder in GAME_DIRECTORIES) or any(
            not (game / name).is_file() for name in ('game.ini', 'users.txt')):
        raise ValueError('Choose a prepared game directory with local assets and an account')
    if not viewer.is_file():
        raise ValueError('Choose a built native scene viewer')
    verify_inputs(game / 'exefs/main', game / 'analysis/main.bin')
    profile = read_profile(assets, player)
    if authored_pocket_art and not profile.get('dialogue', {}).get('runtime'):
        raise ValueError('Authored Pockets art requires the runtime dialogue atlas')
    identity = dict(format=1, game_directory=str(game), catalog_sha256=profile['asset_sha256'])
    marker = session / SESSION_FILE
    streaming = ('stream_clothing', 'stream_faces', 'stream_terrain', 'stream_world', 'stream_field_props',
                 'stream_facilities', 'stream_rooms')
    stream_assets = (live_assets or furniture_untiler is not None or any(profile.get(flag) for flag in streaming) or
                     profile.get('clock_runtime') or profile.get('dialogue', {}).get('runtime') or
                     profile.get('road_picker', {}).get('runtime') or
                     live_minimap or live_shoreline or live_roads or live_house or
                     live_field_props or reaction_particles)
    if stream_assets and not (game / 'romfs/Model').is_dir():
        raise ValueError('Live asset loading requires loose game Model archives')
    terrain_manifest = assets.with_name('live-terrain-models.tsv') if profile.get('stream_terrain') else None
    if terrain_manifest is not None:
        with terrain_manifest.open('rb') as input:
            if file_digest(input, 'sha256').hexdigest() != profile.get('terrain_manifest_sha256'):
                raise ValueError('The streamed terrain manifest differs from the bootstrap')
    world_manifest = assets.with_name('live-world-models.tsv') if profile.get('stream_world') else None
    if world_manifest is not None:
        with world_manifest.open('rb') as input:
            if file_digest(input, 'sha256').hexdigest() != profile.get('world_manifest_sha256'):
                raise ValueError('The streamed world model manifest differs from the bootstrap')
    if save is None:
        if clock is not None or not marker.is_file():
            raise ValueError('Set --save and any --clock value when creating a new session')
    else:
        if session.is_relative_to(save) or save.is_relative_to(session) or session.exists():
            raise ValueError('Choose a new session directory separate from the copied save')
        validate_seed(assets, game, save, profile)
        session.mkdir(parents=True)

    with session_lock(session):
        if save is not None:
            prepare_session(session, game, save, clock, identity)
        if json.loads(marker.read_text(encoding='utf-8')) != identity:
            raise ValueError('This copied session belongs to a different game directory or catalog')
        channel = 'play-' + uuid4().hex
        logs = session / 'runs' / channel
        logs.mkdir(parents=True)
        command = [str(viewer), str(assets), '--follow', channel, '--input', '--frustum-cull', '--shadows']
        if deadlines:
            command.extend(('--deadline-trace', str(logs / 'viewer-deadlines.bin')))
        env = source_environment(session, logs, profile, channel, mute=mute, deadlines=deadlines)
        if authored_pocket_art:
            env['NX_NATIVE_SCENE_LIVE_POCKET_ART'] = '1'
        if stream_assets:
            command.extend(('--game-assets', str(game / 'romfs')))
            env['NX_NATIVE_SCENE_FURNITURE'] = env['NX_NATIVE_SCENE_HELD_TOOLS'] = '1'
            env['NX_NATIVE_SCENE_CLOTHING'] = '1'
        if live_minimap:
            command.append('--live-minimap')
            env['NX_NATIVE_SCENE_LIVE_MINIMAP'] = env['NX_NATIVE_SCENE_STREAM_MINIMAP'] = '1'
        if live_shoreline:
            command.append('--live-shoreline')
            env['NX_NATIVE_SCENE_STREAM_SHORELINE'] = '1'
        if live_roads:
            env['NX_NATIVE_SCENE_STREAM_ROADS'] = '1'
        if live_house:
            env['NX_NATIVE_SCENE_LIVE_HOUSE'] = env['NX_NATIVE_SCENE_STREAM_HOUSE'] = '1'
        if terrain_manifest is not None:
            command.extend(('--live-terrain', str(terrain_manifest)))
        if world_manifest:
            command.extend(('--live-world-models', str(world_manifest)))
        if live_field_props:
            env['NX_NATIVE_SCENE_STREAM_FIELD_PROPS'] = '1'
        if reaction_particles:
            env['NX_NATIVE_SCENE_REACTION_PARTICLES'] = '1'
        print(f'Native session logs are in {logs}', flush=True)
        supervise(player, command, env, logs, channel)
    print('Native session closed.', flush=True)


def main():
    parser = ArgumentParser(description=__doc__)
    for option in ('game', 'session', 'player', 'viewer', 'assets'):
        parser.add_argument(f'--{option}', type=Path, required=True)
    parser.add_argument('--save', type=Path, help='Device save to copy when creating the session')
    parser.add_argument('--clock', type=datetime.fromisoformat, help='Freeze the local game clock when creating the session')
    parser.add_argument('--mute', action='store_true', help='Run without audio output')
    parser.add_argument('--deadline-trace', action='store_true', help='Save source and viewer timing traces')
    parser.add_argument('--live-assets', action='store_true', help='Enable on-demand loading from the game archives')
    parser.add_argument('--asset-untiler', '--furniture-untiler', dest='furniture_untiler', type=Path, help=SUPPRESS)
    parser.add_argument('--live-minimap', action='store_true', help='Build the minimap from the active island layout')
    parser.add_argument('--live-shoreline', action='store_true', help='Load the shore from the active exterior acres')
    parser.add_argument('--live-roads', action='store_true', help='Load standard path models from live field cells')
    parser.add_argument('--live-house', action='store_true', help='Load the evaluated primary house models')
    parser.add_argument('--live-field-props', action='store_true', help='Load newly observed rigid outdoor models')
    parser.add_argument('--reaction-particles', action='store_true', help='Enable experimental native reaction particles')
    parser.add_argument('--authored-pocket-art', action='store_true',
                        help='Use the original Pockets artwork with the updated runtime atlas viewer')
    args = parser.parse_args()
    try:
        play(args.game.resolve(), args.save.resolve() if args.save else None, args.session.resolve(),
             args.player.resolve(), args.viewer.resolve(), args.assets.resolve(),
             clock=args.clock, mute=args.mute, deadlines=args.deadline_trace,
             live_assets=args.live_assets, furniture_untiler=args.furniture_untiler,
             live_minimap=args.live_minimap, live_shoreline=args.live_shoreline, live_roads=args.live_roads,
             live_house=args.live_house, live_field_props=args.live_field_props, reaction_particles=args.reaction_particles,
             authored_pocket_art=args.authored_pocket_art)
    except (OSError, RuntimeError, ValueError, subprocess.SubprocessError) as error:
        parser.exit(1, f'{parser.prog}: {error}\n')
    except KeyboardInterrupt:
        parser.exit(130, 'Native session interrupted.\n')


if __name__ == '__main__':
    main()
