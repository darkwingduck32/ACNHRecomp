"""Join the typed WaveSimulation geometry to the original indexed consumers."""
from argparse import ArgumentParser
import json
from pathlib import Path
from struct import iter_unpack, pack

from ..capture import read_capture
from .verify_wave import HEIGHT, NORMAL, STAGES, VERTEX, _attachments


SOURCE_SITES = (0x14CA14C, 0x14CA560)
CONSUMER_SITES = (0x14CA194, 0x14CA5A8)
QUAD = {(-1, 1, 0, 0), (1, 1, 1, 0), (-1, -1, 0, 1), (1, -1, 1, 1)}


def _single(capture, phase, kind):
    rows = [row for row in capture.rows if row.frame == capture.frame and row.kind == kind and row.subtype == phase]
    if len(rows) != 1:
        raise ValueError(f'expected one WaveSimulation row kind {kind} phase {phase}, got {len(rows)}')
    return rows[0]


def joined_sources(capture, log, constants):
    owners, buffers, sources = set(), set(), []
    for phase, (source_site, consumer_site, expected) in enumerate(
        zip(SOURCE_SITES, CONSUMER_SITES, constants, strict=True)
    ):
        authored = _single(capture, phase, 23)
        issued = _single(capture, phase, 24)
        owner, buffer, address, size, site, padding = authored.fields
        origin_owner, origin_buffer, indices, index_type, count, draw_site = issued.fields
        if (not owner or not buffer or not address or size != 64 or padding or site != source_site or
                (origin_owner, origin_buffer) != (owner, buffer) or not indices or index_type > 2 or
                count != 4 or draw_site != consumer_site):
            raise ValueError(f'WaveSimulation phase {phase} has an inconsistent typed source or indexed draw')
        if capture.rows.index(authored) >= capture.rows.index(issued):
            raise ValueError('the source was recorded after the indexed consumer')
        vertices = tuple(iter_unpack('<4f', authored.words[:64]))
        if set(vertices) != QUAD:
            raise ValueError(f'WaveSimulation phase {phase} has unexpected interleaved quad coordinates')
        tag = (HEIGHT, NORMAL)[phase]
        fragment = STAGES[tag]
        origin = f'river-wave origin {VERTEX} {fragment} {draw_site + 4:x} {capture.frame} {buffer:x} 5'
        if log.splitlines().count(origin) != 1:
            raise ValueError(f'WaveSimulation phase {phase} was not replayed from the exact recorded origin')
        owners.add(owner)
        buffers.add(buffer)
        sources.append(dict(phase=phase, owner=hex(owner), command_buffer=hex(buffer), vertex_buffer=hex(address),
                            byte_count=size, index=hex(indices), index_type=index_type, count=count,
                            vertex_bind_site=hex(site), draw_site=hex(draw_site), vertices=vertices,
                            replay_constants=expected, fragment_uniforms=uniform_origins(log, tag, capture.frame,
                                                                                         buffer, expected)))
    if len(owners) != 1 or len(buffers) != 1:
        raise ValueError('the wave height and normal phases use different current owners')
    return dict(source=capture.frame, replay=capture.frame + 1, stages=sources)


def uniform_origins(log, tag, frame, buffer, expected):
    rows = [line.split()[2:] for line in log.splitlines() if line.startswith('river-wave uniform ')]
    addresses = {(int(address, 16), int(size)) for kind, address, size in rows if int(kind, 16) == tag}
    if len(addresses) != 1:
        return []
    (address, size), = addresses
    words = pack('<8f', *expected)
    result = []
    for line in log.splitlines():
        if not line.startswith('river-wave uniform-origin '):
            continue
        source, lr, cb, stage, slot, gpu, *values = line.split()[2:]
        if (int(source), int(cb, 16), int(gpu, 16)) != (frame, buffer, address):
            continue
        raw = pack('<8I', *(int(value, 16) for value in values))
        result.append(dict(address=hex(address), bytes=size, lr=hex(int(lr, 16)), stage=int(stage), slot=int(slot),
                           matches_replay=raw == words))
    return result


def verify(case, frame):
    capture = read_capture(case / 'scene.raw', frame=frame)
    height, normal, _, _ = _attachments(case)
    log = (case / 'stdout.log').read_text(encoding='utf-8', errors='replace')
    return joined_sources(capture, log, (height, normal))


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('case', type=Path)
    parser.add_argument('--frame', type=int, default=1380)
    args = parser.parse_args()
    try:
        result = verify(args.case, args.frame)
    except (OSError, ValueError) as error:
        parser.error(str(error))
    print(json.dumps(result, indent=2))


if __name__ == '__main__':
    main()
