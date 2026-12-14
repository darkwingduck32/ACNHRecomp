"""Report the pinned outdoor shadow resource and existing local capture evidence."""
from argparse import ArgumentParser
from collections import Counter, defaultdict
from hashlib import sha256
import json
from pathlib import Path
from struct import unpack_from
from zlib import crc32

from tools.maxwell.containers import read_file, sarc_files

from ..capture import read_capture
from ..terminal_cut.report import feedback_rows

D16_UNORM = 124
EXTENT = 1536
SHADOW_SELECTOR = 9
BLOOM_SEED = 0x874C2CC5E3170326


def member(archive, name):
    matches = [(start, size) for entry, start, size in sarc_files(archive, 0) if entry == name]
    if len(matches) != 1:
        raise ValueError(f'expected one SARC member named {name}')
    (start, size), = matches
    return archive[start:start + size]


def authored_light(romfs):
    archive = read_file(str(romfs / 'Env/GameEnv.szs'))
    shadow = member(member(archive, 'GameEnv.genvb'), 'env.bgsdw')
    if not shadow.startswith(b'AAMP\x02\0\0\0') or shadow[0x30:0x34] != b'gsdw' or len(shadow) != 624:
        raise ValueError('unexpected outdoor shadow resource')
    root = 0x30 + unpack_from('<I', shadow, 0x14)[0]
    _, _, lists, offset, count = unpack_from('<I4H', shadow, root)
    if lists != 0 or count != 5:
        raise ValueError('unexpected outdoor shadow object table')
    name_hash = crc32(b'light_name')
    object_strings = []
    for obj in range(root + 4 * offset, root + 4 * offset + 8 * count, 8):
        _, offset, parameters = unpack_from('<I2H', shadow, obj)
        strings = {}
        for param in range(obj + 4 * offset, obj + 4 * offset + 8 * parameters, 8):
            key, attr = unpack_from('<II', shadow, param)
            if attr >> 24 != 7:
                continue
            start = param + 4 * (attr & 0xffffff)
            end = shadow.index(0, start)
            strings[key] = shadow[start:end].decode('ascii')
        object_strings.append(strings)
    if (object_strings[0].get(name_hash) != 'Main' or object_strings[1].get(name_hash) != 'Main' or
        'DirectionalLight' not in object_strings[0].values() or 'ProjectionShadow' not in object_strings[2].values()):
        raise ValueError('authored directional light selection changed')
    return dict(archive='Env/GameEnv.szs/GameEnv.genvb/env.bgsdw', light_name='Main',
                mode='DirectionalLight', projection_shadow_group='ProjectionShadow', sha256=sha256(shadow).hexdigest())


def attachment_graph(lines):
    rows = feedback_rows(lines)
    if rows['graphics_read_limit']:
        raise ValueError('incomplete feedback descriptor graph')
    targets = [row for row in rows['render_target'] if row[5:] == (D16_UNORM, 1, EXTENT << 32 | EXTENT, 0)]
    if not targets:
        raise ValueError('no witnessed 1536-square depth attachment')
    frames = []
    for frame, begin, _, obj, image, *_ in targets:
        storage = {(r[5], r[6], r[7]) for r in rows['texture_storage'] if r[0] == frame and r[3:5] == (obj, image)}
        if len(storage) != 1:
            raise ValueError(f'ambiguous shadow storage at replay frame {frame}')
        (base, size, pool), = storage
        graphics = [r for r in rows['graphics_read'] if r[0] == frame and r[5] == image]
        compute = [r for r in rows['compute_sample'] if r[0] == frame and r[6] == image]
        if not graphics or any(r[1] <= begin for r in graphics):
            raise ValueError(f'missing or premature shadow reads at replay frame {frame}')
        roles = defaultdict(set)
        for r in rows['render_target']:
            if r[0] == frame:
                roles[r[4]].add((r[6], r[7] >> 32, r[7] & 0xffffffff))
        sinks = Counter(r[6] for r in graphics)
        mask = [r for r in rows['graphics_read'] if r[0] == frame and r[3] == BLOOM_SEED]
        if len(mask) != 1:
            raise ValueError(f'expected one bloom seed read at replay frame {frame}')
        first_bloom = min(r[1] for r in rows['render_target'] if r[0] == frame and r[4] == mask[0][6])
        aliasing = {r[4] for r in rows['texture_storage'] if r[0] == frame and r[4] != image and
                    base < r[5] + r[6] and r[5] < base + size}
        frames.append(dict(frame=frame, texture=hex(obj), image=hex(image), storage_base=hex(base),
                           storage_bytes=hex(size), pool=hex(pool), graphics_reads=len(graphics),
                           traced_compute_reads=len(compute),
                           graphics_reads_after_bloom_seed=sum(r[1] >= first_bloom for r in graphics),
                           sink_images={hex(target): dict(reads=count, attachment_shapes=sorted(roles[target]))
                                        for target, count in sinks.items()}, alias_images=sorted(map(hex, aliasing))))
    return frames


def selector_nine(capture):
    result = []
    frames = sorted({row.frame for row in capture.rows if row.kind == 2 and row.subtype == SHADOW_SELECTOR})
    for frame in frames:
        casters = [r for r in capture.rows if r.frame == frame and r.kind == 2 and r.subtype == SHADOW_SELECTOR]
        lights = [r for r in capture.rows if r.frame == frame and r.kind == 3 and r.fields[2] in (0x39cb7f8, 0x39cb9c8)]
        result.append(dict(frame=frame, accept_rows=len(casters), unique_nodes=len({r.fields[1] for r in casters}),
                           per_accept_caller={hex(key): count for key, count in
                                              Counter(r.fields[5] for r in casters).items()},
                           candidate_light_bases=[dict(site=hex(r.fields[2]), row2=r.floats(8, 3)) for r in lights]))
    if not result:
        raise ValueError('no selector-9 outdoor casters in the raw capture')
    return result


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('--feedback', type=Path, required=True)
    parser.add_argument('--capture', type=Path, required=True)
    parser.add_argument('--romfs', type=Path, required=True)
    args = parser.parse_args()
    try:
        with args.feedback.open(encoding='utf-8', errors='replace') as lines:
            graph = attachment_graph(lines)
        result = dict(authored_selection=authored_light(args.romfs), attachment_graph=graph,
                      selector_nine=selector_nine(read_capture(args.capture)))
        print(json.dumps(result, indent=2))
    except (OSError, ValueError) as error:
        parser.error(str(error))


if __name__ == '__main__':
    main()
