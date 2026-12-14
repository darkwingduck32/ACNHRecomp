"""Verify the authored shadow camera and produce a bounded standalone caster fixture."""
from argparse import ArgumentParser
from collections import Counter
from hashlib import sha256
import json
from math import isfinite
from pathlib import Path
from struct import unpack_from

from ..capture import read_capture
from ..reference_capture.live_assets import base_mesh
from ..snapshot import Instance, Scene, write_snapshot
from ..terrain_bypass.authored_config import wave_bytes

KIND = 85
FINAL_CAMERA_CALLER = 0x39CE504
IDENTITY = (1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1)


def one(rows, label):
    rows = list(rows)
    if len(rows) != 1:
        raise ValueError(f'expected one {label}, found {len(rows)}')
    return rows[0]


def shadow_rows(capture, frame, subtype):
    return [r for r in capture.rows if r.kind == KIND and r.frame == frame and r.subtype == subtype]


def authored_camera(capture, frame):
    return one((r for r in shadow_rows(capture, frame, 2) if r.fields[1] == FINAL_CAMERA_CALLER), 'final camera bank')


def camera_report(capture, frame):
    attach = one(shadow_rows(capture, frame, 4), 'D16 attachment')
    light = one(shadow_rows(capture, frame, 0), 'authored light')
    current = authored_camera(capture, frame)
    if shadow_rows(capture, frame, 6) or not all(attach.fields) or attach.floats(9, 1) != (1,):
        raise ValueError('missing shadow attachment state or observer exceeded its capture limit')
    if tuple(attach.word(i) for i in (0, 1, 2, 3, 4, 7, 8)) != (1536, 1536, 124, 1, 0, 0, 0):
        raise ValueError('unexpected D16 attachment contract')
    draws = shadow_rows(capture, frame, 3)
    rasters = {r.fields[:4]: r for r in shadow_rows(capture, frame, 5)}
    if not draws or len(draws) != len(rasters):
        raise ValueError('missing shadow draw or raster state')
    stock, = {r.words[:112] for r in draws}
    if not all(isfinite(value) for value in unpack_from('<28f', stock)):
        raise ValueError('nonfinite stock shadow matrices')
    if any(r.fields[0] != attach.fields[0] or tuple(r.word(i) for i in range(28, 32)) != (2, 3, 2, 1)
           for r in draws):
        raise ValueError('unexpected depth or polygon draw state')
    for draw in draws:
        raster = rasters.get(draw.fields[:4])
        if (not raster or raster.floats(0, 6) != (0, 1536, 1536, -1536, 0, 1) or
            tuple(raster.word(i) for i in range(6, 10)) != (0, 0, 1536, 1536) or
            raster.floats(10, 3) != (30, 3, 0) or tuple(raster.word(i) for i in range(13, 16)) != (2, 7, 2)):
            raise ValueError('unexpected shadow viewport, depth clamp or bias')
    previous = [r for r in shadow_rows(capture, frame - 1, 2) if r.fields[1] == FINAL_CAMERA_CALLER]
    if len(previous) > 1:
        raise ValueError('ambiguous preceding shadow camera')
    preceding_matches = len(previous) == 1 and previous[0].words[:112] == stock
    current_matches = current.words[:112] == stock
    if previous and not preceding_matches:
        raise ValueError('shadow draw differs from the preceding final camera source')
    stock_indices = [capture.rows.index(r) for r in draws]
    if capture.rows.index(current) < min(stock_indices):
        raise ValueError('the current author unexpectedly preceded every stock draw observation')
    if previous and capture.rows.index(previous[0]) >= min(stock_indices):
        raise ValueError('preceding-frame shadow author did not precede its draw')
    if current.floats(8, 3) != tuple(-value for value in light.floats(0, 3)):
        raise ValueError('authored light direction does not align with the final camera')
    return dict(replay_frame=frame, camera_sha256=sha256(stock).hexdigest(),
                matches_current_author=current_matches, matches_preceding_author=preceding_matches,
                draw_states=len(draws), light_direction=light.floats(0, 3),
                view=unpack_from('<12f', stock), projection=unpack_from('<16f', stock, 48),
                target=hex(attach.fields[0]), image=hex(attach.fields[1]), view_handle=hex(attach.fields[2]),
                storage_gpu=hex(attach.fields[3]), storage_size=attach.fields[4])


def selector_nine_sources(capture, frame):
    queued, accepted = {}, {}
    for row in capture.rows:
        if row.frame != frame:
            continue
        key = row.fields[:2]
        if row.kind == 1:
            queued[key] = row
        elif row.kind == 2 and row.subtype == 9:
            source = queued.get(key)
            if source is None:
                raise ValueError(f'selector-9 node has no same-frame placement in source frame {frame}')
            if key in accepted and (accepted[key][0].fields[3] != source.fields[3] or
                                    accepted[key][0].words[:48] != source.words[:48]):
                raise ValueError('selector-9 node changed resource or placement')
            accepted[key] = source, row
    return accepted.values()


def base_sources(capture, frame, identities):
    accepted = selector_nine_sources(capture, frame)
    base = {}
    for source, _ in accepted:
        paths = identities.get(hex(source.fields[3]), {}).get('paths', {})
        if (paths.get('Base_0') == {'base': 'model', 'offsets': [8]} and
            paths.get('FldUnit') == {'base': 'resource', 'offsets': [56, 72, 32]}):
            base[source.floats(0, 12)] = source
    return len(accepted), base


def matches_geometry(row, mesh):
    index_formats = {1: 'B', 2: 'H', 4: 'I'}
    position_formats = {(106, 12): '<3f', (97, 8): '<3e'}  # Vulkan FLOAT32×3 and FLOAT16×4.
    fmt = position_formats.get((row.fields[4], row.word(1)))
    index = index_formats.get(row.word(0))
    return (fmt is not None and index is not None and
            unpack_from(f'<6{index}', row.words, 8) == tuple(mesh.indices) and
            tuple(unpack_from(fmt, row.words, 32 + 12 * corner) for corner in range(4)) == mesh.positions)


def caster_fixture(capture, replay_frame, identities, game):
    report = camera_report(capture, replay_frame)
    if not report['matches_preceding_author']:
        raise ValueError('select a replay frame with its exact preceding pre-encoding camera')
    source_frame = replay_frame - 1
    mesh = base_mesh(game / 'romfs')
    count, base = base_sources(capture, source_frame, identities)
    stats = one(shadow_rows(capture, replay_frame, 8), 'shadow pass completion')
    geometry = shadow_rows(capture, replay_frame, 9)
    indices = {r.fields[1] for r in geometry if matches_geometry(r, mesh)}
    if not indices:
        raise ValueError('the six-index stock shadow geometry did not resolve to authored Base_0')
    models = shadow_rows(capture, replay_frame, 7)
    if stats.fields[-1] != len(models) or stats.fields[3] != len(models) + stats.fields[4]:
        raise ValueError('incomplete CBUF observation for the rigid six-index draws')
    for row in models:
        if row.fields[0] != stats.fields[0]:
            raise ValueError('caster data crossed shadow attachments')
    selected = sorted((r for r in models if r.fields[4] in indices and r.floats(0, 12) in base), key=lambda r: r.fields[3])
    if not selected:
        raise ValueError('no issued Base_0 instances matched authored placement')
    wave = wave_bytes(game)
    drum = one(shadow_rows(capture, source_frame, 10), 'preceding authored Drum values')
    if any(r.words[48:64] != wave or r.words[68:76] != drum.words[4:12] for r in selected):
        raise ValueError('stock rigid shadow waves or used Drum fields differ from game-authored inputs')
    typed_camera = authored_camera(capture, source_frame)
    fixture_frame = typed_camera.words[:112] + wave + drum.words[:16]
    instances = tuple(Instance(0, (1, 1, 1, 1), base[r.floats(0, 12)].floats(0, 12)) for r in selected)
    scene = Scene(1536, 1536, IDENTITY, (mesh,), instances)
    report.update(source_frame=source_frame, accepted_selector_nine_nodes=count, accepted_base_0_nodes=len(base),
                  issued_draws=stats.fields[1], issued_rigid_shader_draws=stats.fields[2],
                  issued_rigid_six_indices=stats.fields[3], unreadable_rigid_six_indices=stats.fields[4],
                  model_rows=len(models), issued_base_0_matches=len(instances),
                  unique_base_0_models=len({r.words[:48] for r in selected}),
                  stock_geometry_streams=len(geometry), proven_base_0_streams=len(indices),
                  indices_per_instance=len(mesh.indices), triangles=len(instances) * len(mesh.indices) // 3,
                  shadow_frame_sha256=sha256(fixture_frame).hexdigest())
    return scene, fixture_frame, report


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('capture', type=Path)
    parser.add_argument('--frame', type=int)
    parser.add_argument('--game', type=Path)
    parser.add_argument('--fixture', type=Path)
    args = parser.parse_args()
    if args.fixture and not args.game:
        parser.error('--fixture requires --game')
    try:
        capture = read_capture(args.capture)
        report = [camera_report(capture, frame) for frame in range(capture.frame - 1, capture.frame + 2)]
        result = dict(frames=report, moving_edges=sum(r['matches_preceding_author'] and not r['matches_current_author']
                                                     for r in report))
        if args.fixture:
            identity_path = Path(f'{args.capture}.identity.json')
            identities = json.loads(identity_path.read_text(encoding='utf-8-sig'))
            scene, data, detail = caster_fixture(capture, args.frame or capture.frame, identities, args.game)
            args.fixture.mkdir(parents=True)
            write_snapshot(args.fixture / 'casters.nxs', scene)
            (args.fixture / 'frame.bin').write_bytes(data)
            result['fixture'] = detail
        print(json.dumps(result, indent=2))
    except (OSError, ValueError) as error:
        parser.error(str(error))


if __name__ == '__main__':
    main()
