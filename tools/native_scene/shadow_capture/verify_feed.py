"""Read the pre-encoding shadow sidecar and optionally verify stock raster inputs."""
from argparse import ArgumentParser
from collections import Counter
from dataclasses import dataclass
from hashlib import sha256
import json
from math import isfinite
from pathlib import Path
from struct import Struct, unpack

from ..capture import read_capture
from ..reference_capture.live_assets import base_mesh
from ..snapshot import Instance, Scene, write_snapshot
from .witness import IDENTITY, camera_report, matches_geometry, one, shadow_rows

HEADER = Struct('<4sIQ')
FRAME = Struct('<QII')
FRAME_COUNT = 3
MAX_CASE_CASTERS = 1500


@dataclass(frozen=True)
class SourceFrame:
    id: int
    enrolled: int
    light: bytes
    camera: bytes
    wave: bytes
    drum: bytes
    models: tuple[bytes, ...]

    @property
    def frame_inputs(self):
        return self.camera + self.wave + self.drum


def take(source, size):
    data = source.read(size)
    if len(data) != size:
        raise ValueError('truncated typed shadow source')
    return data


def floats(data):
    values = unpack(f'<{len(data) // 4}f', data)
    if not all(map(isfinite, values)):
        raise ValueError('nonfinite typed shadow source')
    return values


def read_feed(source):
    magic, count, first = HEADER.unpack(take(source, HEADER.size))
    if magic != b'NST1' or count != FRAME_COUNT or not 0 < first < 2**64 - count:
        raise ValueError('invalid typed shadow header')
    frames = []
    for expected in range(first, first + count):
        stamp, selected, enrolled = FRAME.unpack(take(source, FRAME.size))
        if stamp != expected or not 0 < selected <= enrolled <= MAX_CASE_CASTERS:
            raise ValueError('invalid typed shadow source frame or count')
        light = take(source, 12)
        camera = take(source, 112)
        wave, drum = take(source, 16), take(source, 16)
        matrices = floats(camera)
        if tuple(-v for v in floats(light)) != matrices[8:11]:
            raise ValueError('typed shadow camera axis differs from its light')
        floats(wave)
        floats(drum)
        models = tuple(take(source, 48) for _ in range(selected))
        for model in models:
            floats(model)
        frames.append(SourceFrame(stamp, enrolled, light, camera, wave, drum, models))
    if source.read(1):
        raise ValueError('trailing data after typed shadow source')
    return frames


def verify_against_stock(typed, capture, mesh):
    replay_frame = typed.id + 1
    camera = camera_report(capture, replay_frame)
    if sha256(typed.camera).hexdigest() != camera['camera_sha256']:
        raise ValueError(f'typed shadow camera differs from replay {replay_frame}')
    stats = one(shadow_rows(capture, replay_frame, 8), 'shadow pass completion')
    geometry = shadow_rows(capture, replay_frame, 9)
    geometry_keys = {row.fields[1] for row in geometry if matches_geometry(row, mesh)}
    models = shadow_rows(capture, replay_frame, 7)
    if stats.fields[-1] != stats.fields[3] or len(models) != stats.fields[-1] or not geometry_keys:
        raise ValueError('incomplete stock Base_0 roster')
    stock = [row for row in models if row.fields[4] in geometry_keys]
    stock_matrices = tuple(row.words[:48] for row in sorted(stock, key=lambda row: row.fields[3]))
    if Counter(typed.models) != Counter(stock_matrices):
        raise ValueError(f'typed Base_0 caster roster differs from replay {replay_frame}')
    if not all(row.words[48:64] == typed.wave and row.words[68:76] == typed.drum[4:12] for row in stock):
        raise ValueError(f'typed wave or used Drum fields differ from replay {replay_frame}')
    # Draw order can differ because publication is dense enqueue index order.
    return dict(replay_frame=replay_frame, exact_casters=len(stock), same_issue_order=typed.models == stock_matrices,
                total_d16_draws=stats.fields[1], stock_geometry_streams=len(geometry_keys),
                camera_matches_current_author=camera['matches_current_author'])


def write_fixture(path, frame, mesh):
    path.mkdir(parents=True)
    instances = tuple(Instance(0, (1, 1, 1, 1), floats(model)) for model in frame.models)
    scene = Scene(1536, 1536, IDENTITY, (mesh,), instances)
    write_snapshot(path / 'casters.nxs', scene)
    (path / 'frame.bin').write_bytes(frame.frame_inputs)


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('sidecar', type=Path)
    parser.add_argument('--stock', type=Path, help='Optional replay witness for independence checks')
    parser.add_argument('--romfs', type=Path, required=True)
    parser.add_argument('--source', type=int)
    parser.add_argument('--fixture', type=Path)
    args = parser.parse_args()
    try:
        with args.sidecar.open('rb') as source:
            frames = read_feed(source)
        mesh = base_mesh(args.romfs)
        stock = read_capture(args.stock) if args.stock else None
        reports = []
        for frame in frames:
            report = dict(source_frame=frame.id, enrolled=frame.enrolled, selected=len(frame.models),
                          light=floats(frame.light), camera_sha256=sha256(frame.camera).hexdigest())
            if stock:
                report.update(verify_against_stock(frame, stock, mesh))
            reports.append(report)
        if args.fixture:
            write_fixture(args.fixture, one((f for f in frames if f.id == args.source), 'requested source'), mesh)
        print(json.dumps({'sources': reports}, indent=2))
    except (OSError, ValueError) as error:
        parser.error(str(error))


if __name__ == '__main__':
    main()
