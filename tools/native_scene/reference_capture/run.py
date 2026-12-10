"""Run the local reference capture against a fresh copy of the private benchmark save."""
import argparse
import configparser
import datetime
import hashlib
import json
from math import isfinite
from pathlib import Path
import subprocess
import sys
import time

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
sys.path[:0] = [str(ROOT), str(ROOT / "private/perf-dec10")]
from tools.native_scene.capture import read_capture
from tools.native_scene.reference_capture.live_assets import terrain_catalog, validate_base_assets, validate_catalog_assets
from tools.native_scene.reference_capture.verify_producers import REJECTED, published_reports


MAX_LIVE_FRAME_ID = (1 << 48) - 1


def finish_reference(case, target, ppm):
    from PIL import Image

    capture = read_capture(case / "scene.raw")
    if capture.frame != target:
        raise ValueError(f"Expected frame {target}, captured {capture.frame}")
    extents = {row.fields[2:4] for row in capture.rows if row.frame == target and row.kind == 7}
    if len(extents) != 1:
        raise ValueError(f"Expected one terrain pass extent, found {extents}")
    with Image.open(ppm) as image:
        crop = image.getbbox()
        if not crop or crop[:2] != (0, 0):
            raise ValueError(f"Unexpected active source texture rectangle {crop}")
        image.crop(crop).save(case / "reference.png")
        metadata = dict(guest_frame=target, real_present=target + 1, pass_extent=extents.pop(),
                        texture_extent=image.size, active_pixel_crop=crop,
                        raw_sha256=hashlib.sha256(ppm.read_bytes()).hexdigest())
    (case / "reference.json").write_text(json.dumps(metadata, indent=2), encoding="utf-8")


def live_frames_complete(folder, expected, expected_meshes=None):
    if any(not (folder / f'frame_{frame:020d}.ppm').is_file() for frame in expected):
        return False
    try:
        rows = (folder / 'native_scene_live.tsv').read_text(encoding='utf-8').splitlines(keepends=True)
    except OSError:
        return False
    frames = set()
    for row in rows:
        if not row.endswith('\n'):
            continue
        if row.startswith('# error\t'):
            raise RuntimeError(row.removeprefix('# error\t').strip())
        fields = row.rstrip('\r\n').split('\t')
        if len(fields) != 10 or not fields[0].isdigit():
            continue
        frame = int(fields[0])
        if frame in expected and expected_meshes is not None and int(fields[3]) != expected_meshes:
            raise ValueError(f'Unexpected resident mesh count on live frame {frame}')
        frames.add(frame)
    return all(frame in frames for frame in expected)


class LiveStats:
    def __init__(self, folder, expected, expected_meshes=None):
        self.path = folder / 'native_scene_live.tsv'
        self.expected = expected
        self.expected_meshes = expected_meshes
        self.next_frame = expected.start
        self.offset = 0

    def complete(self):
        try:
            stream = self.path.open('rb')
        except OSError:
            return False
        with stream:
            stream.seek(self.offset)
            for row in stream:
                if not row.endswith(b'\n'):
                    break
                self.offset += len(row)
                if row.startswith(b'# error\t'):
                    raise RuntimeError(row.removeprefix(b'# error\t').decode('utf-8', errors='replace').strip())
                fields = row.rstrip(b'\r\n').split(b'\t')
                if not fields[0].isdigit():
                    continue
                if len(fields) != 10:
                    raise ValueError('Malformed live renderer timing row')
                frame = int(fields[0])
                if frame not in self.expected or frame != self.next_frame:
                    raise ValueError(f'Unexpected live frame {frame}, expected {self.next_frame}')
                if self.expected_meshes is not None and int(fields[3]) != self.expected_meshes:
                    raise ValueError(f'Unexpected resident mesh count on live frame {frame}')
                self.next_frame += 1
        return self.next_frame == self.expected.stop


def live_drum_frames_complete(path, expected):
    prefix = b'native scene live Drum: frame '
    frames = set()
    for row in path.read_bytes().splitlines():
        _, marker, frame = row.partition(prefix)
        if marker and frame.isdigit():
            frames.add(int(frame))
    return all(frame in frames for frame in expected)


def run(case, executable, target, timeout, yaw, pitch, zoom, live_renderer=None, live_assets=None,
        walk_before=0, live_only=False, terrain=None, live_drum=False,
        live_frames=None, live_stats_only=False, live_producers=False, present_delay=1, finish_frame=None, clock_at=None):
    import run_game

    if live_frames is not None and (live_frames < 1 or not live_stats_only):
        raise ValueError('A continuous live capture requires a positive count and stats-only output')
    if live_producers and (live_renderer is None or terrain is None):
        raise ValueError('Producer-only capture requires the opaque terrain catalog and live renderer')
    live_only = live_only or live_stats_only
    expected_live = range(target - 1, target + 2) if live_frames is None else range(target, target + live_frames)
    finish_after = expected_live.stop + 14
    if finish_frame is not None:
        finish_after = max(finish_after, finish_frame)
    before = run_game.save_manifest(run_game.FIXTURE)
    clock = int(datetime.datetime.fromisoformat("2026-11-22T10:00:00").timestamp()) if clock_at is None else clock_at
    walk_start, walk_end = (target - walk_before, finish_after) if walk_before else (target + 120, target + 120)
    env = run_game.create_run(case, clock, False, walk_start, walk_end, 1500)
    cfg = configparser.ConfigParser()
    cfg.read(case / "config.ini")
    cfg["camera"].update(enabled="1", replace_models="1", reduce_fog="1", fov_degrees="31", reset_zoom_pct="100")
    cfg["video"].update(mode="handheld", resolution="native", upscaler="fsr", temporal="off", frame_gen="off")
    with (case / "config.ini").open("w") as stream:
        cfg.write(stream)
    capture = case / "scene.raw"
    presentation = target + present_delay
    ppm = case / "frames" / f"{presentation:05d}.ppm"
    env.update(NX_NATIVE_TERRAIN_FRAME=str(target),
               NX_FREECAMERA_TRACE="1", NX_FREECAMERA_YAW=str(yaw), NX_FREECAMERA_PITCH=str(pitch),
               NX_FREECAMERA_ZOOM=str(zoom),
               NX_GAME_FRAME_PACING="1", NX_PARALLEL_REPLAY="0", NX_REPLAY_THREAD="0", NX_VK_DEFER="0")
    if not live_only:
        env.update(NX_NATIVE_TERRAIN_CAPTURE=str(capture), NX_DUMP_FRAMES=str(presentation))
    live = None
    expected_meshes = 1
    if live_renderer:
        live = case / 'native'
        live.mkdir()
        env.update(NX_NATIVE_SCENE_LIVE_LIBRARY=str(live_renderer), NX_NATIVE_SCENE_LIVE_ASSETS=str(live_assets),
                   NX_NATIVE_SCENE_LIVE_OUTPUT=str(live))
        if terrain is not None:
            fingerprint, expected_meshes = terrain
            env['NX_NATIVE_SCENE_LIVE_TERRAIN'] = fingerprint
        if live_drum:
            env['NX_NATIVE_SCENE_LIVE_DRUM'] = '1'
        if live_producers:
            env['NX_NATIVE_SCENE_LIVE_PRODUCERS'] = '1'
        if live_stats_only:
            env['NX_NATIVE_SCENE_LIVE_STATS_ONLY'] = '1'
        if live_frames is not None:
            env['NX_NATIVE_SCENE_LIVE_FRAMES'] = str(live_frames)
    stats = LiveStats(live, expected_live, expected_meshes) if live_stats_only else None
    stdout_path = case / "stdout.log"
    with stdout_path.open("wb") as stdout:
        player = subprocess.Popen([str(executable)], cwd=case, env=env, stdin=subprocess.DEVNULL,
                                  stdout=stdout, stderr=subprocess.STDOUT)
        resolver = None
        try:
            (case / "player.pid").write_text(str(player.pid), encoding="utf-8")
            if not live_only:
                resolver = subprocess.Popen([sys.executable, str(HERE / "identity.py"), "--pid", str(player.pid),
                                             "--player", str(executable), "--capture", str(capture),
                                             "--timeout", str(timeout)])
            deadline = time.monotonic() + timeout
            while time.monotonic() < deadline:
                resolver_status = resolver.poll() if resolver is not None else None
                if player.poll() is not None or resolver_status not in (None, 0):
                    raise RuntimeError(f"Capture player or resolver exited ({player.returncode}, {resolver_status})")
                if live_producers and REJECTED in run_game.log_tail(stdout_path):
                    published_reports(stdout_path)
                reference_ready = live_only or (ppm.is_file() and resolver_status == 0)
                live_ready = live is None or (stats.complete() if stats else live_frames_complete(live, expected_live, expected_meshes))
                if (reference_ready and live_ready
                        and run_game.trace_count(case / "presents.bin") >= finish_after):
                    if live_drum and not live_drum_frames_complete(stdout_path, expected_live):
                        raise ValueError('Requested native Drum frames were not accepted by the live renderer')
                    if live_producers and published_reports(stdout_path).keys() != set(expected_live):
                        raise ValueError('Requested frames did not all publish from terrain producers')
                    if not live_only:
                        finish_reference(case, target, ppm)
                    return
                time.sleep(0.2)
            if live_only:
                raise TimeoutError(f"No complete live frame set for {expected_live.start}–{expected_live.stop - 1}")
            raise TimeoutError(f"No complete scene and reference image captured at frame {target}")
        finally:
            for child in (resolver, player):
                if child is not None and child.poll() is None:
                    child.terminate()
                    child.wait(timeout=10)
            if run_game.save_manifest(run_game.FIXTURE) != before:
                raise RuntimeError("Source save changed during reference capture")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--player", required=True, type=Path)
    parser.add_argument("--case", required=True, type=Path, help="New output directory under private/")
    parser.add_argument("--frame", default=1380, type=int)
    parser.add_argument("--timeout", default=180, type=float)
    parser.add_argument("--yaw", default=0.0, type=float, help="Initial free-camera yaw in degrees")
    parser.add_argument("--pitch", default=0.0, type=float, help="Initial free-camera pitch offset in degrees")
    parser.add_argument("--zoom", default=1.0, type=float, help="Initial free-camera zoom scale")
    parser.add_argument('--walk-before', default=0, type=int, help='Start scripted walking this many frames before capture')
    parser.add_argument('--live-renderer', type=Path, help='Native diagnostic DLL under private/')
    parser.add_argument('--live-assets', type=Path, help='Native Base_0 geometry snapshot under private/')
    parser.add_argument('--live-only', action='store_true', help='Capture the three native frames without a raw scene or reference image')
    parser.add_argument('--live-terrain', action='store_true', help='Use the complete opaque terrain catalog')
    parser.add_argument('--live-drum', action='store_true', help='Use the live outdoor deformation and its camera')
    parser.add_argument('--live-producers', action='store_true', help='Publish complete terrain enrollment at pass entry')
    parser.add_argument('--live-stats-only', action='store_true', help='Write live timing rows without readback or images')
    parser.add_argument('--live-frames', type=int, metavar='COUNT',
                        help='Stream COUNT consecutive frames starting at --frame in stats-only mode')
    args = parser.parse_args()
    case = args.case.resolve()
    executable = args.player.resolve()
    if not case.is_relative_to(ROOT / "private") or case.exists():
        parser.error("--case must be a new directory under private/")
    if not executable.is_file() or not executable.is_relative_to(ROOT / "private"):
        parser.error("--player must be the linked private capture executable")
    if args.frame < 2 or not isfinite(args.timeout) or args.timeout <= 0:
        parser.error("--frame must be at least 2 and --timeout must be positive")
    if args.live_frames is not None and (args.live_frames < 1 or not args.live_stats_only):
        parser.error('--live-frames requires a positive count and --live-stats-only')
    if not 0 <= args.walk_before < args.frame:
        parser.error('--walk-before must be between zero and the capture frame minus one')
    if not all(map(isfinite, (args.yaw, args.pitch, args.zoom))) or args.zoom <= 0:
        parser.error("Camera pose must be finite and zoom must be positive")
    if (args.live_renderer is None) != (args.live_assets is None):
        parser.error('--live-renderer and --live-assets must be used together')
    if args.live_producers and not args.live_terrain:
        parser.error('--live-producers requires --live-terrain')
    if (args.live_only or args.live_terrain or args.live_drum or args.live_stats_only) and args.live_renderer is None:
        parser.error('live capture options require --live-renderer and --live-assets')
    live_renderer = args.live_renderer.resolve() if args.live_renderer else None
    live_assets = args.live_assets.resolve() if args.live_assets else None
    for path in (live_renderer, live_assets):
        if path is not None and (not path.is_file() or not path.is_relative_to(ROOT / 'private')):
            parser.error('The live renderer and assets must be files under private/')
    terrain = None
    if live_assets is not None:
        import run_game

        last_live = args.frame + (args.live_frames - 1 if args.live_frames is not None else 1)
        if last_live > MAX_LIVE_FRAME_ID:
            parser.error('The final live frame ID exceeds its 48-bit range')
        try:
            romfs = run_game.SOURCE / 'romfs'
            if args.live_terrain:
                catalog = terrain_catalog(romfs)
                terrain = validate_catalog_assets(live_assets, catalog), len(catalog)
            else:
                validate_base_assets(live_assets, romfs)
        except (OSError, ValueError) as error:
            parser.error(str(error))
    run(case, executable, args.frame, args.timeout, args.yaw, args.pitch, args.zoom, live_renderer, live_assets,
        args.walk_before, args.live_only, terrain, args.live_drum, args.live_frames, args.live_stats_only, args.live_producers)


if __name__ == "__main__":
    main()
