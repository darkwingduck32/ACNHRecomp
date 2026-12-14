"""Join additional selector-0 stock draws to native catalog shapes and pre-encoding evidence."""

import argparse
from collections import Counter, defaultdict
import json
from pathlib import Path

if __package__:
    from .verify_shape_joins import ROOT, owned_shapes, resource_identity, stock_index_address
else:
    from verify_shape_joins import ROOT, owned_shapes, resource_identity, stock_index_address

from tools.native_scene.capture import read_capture
from tools.native_scene.reference_capture.live_assets import terrain_catalog


MAIN_COLOR = (0xC0AA42F5F330EF6D, 0x20BD0CFD20C2DB06)


def pair(row, index):
    return row.word(index) | row.word(index + 1) << 32


def live_join(witness, prediction, bind, entered, call, transform, geometry):
    buffer, child = call.fields[1:3]
    address, offset, digest = geometry
    if not all((witness, prediction, bind, entered)):
        return 'missing pre-encoding or stock HLE witness'
    if (witness.fields[5] != call.fields[5] or (witness.word(1), witness.word(2)) != (call.word(6), call.word(7)) or
            tuple(pair(witness, i) for i in (3, 5, 7, 9, 11)) !=
            (address, address - offset, offset, digest, call.fields[4])):
        return 'stock index pool, bytes, or child identity changed'
    if not witness.word(13) or witness.words[56:104] != transform:
        return 'stock bank-1 matrix differs from typed placement'
    if witness.word(0) != 0xFF or prediction.word(0) != 0xFF:
        return 'an upstream branch or argument guard failed'
    if (prediction.fields[3:5] != (buffer, child) or bind.fields[3:] != (buffer, prediction.fields[5], 192) or
            (bind.word(0), bind.word(1), bind.word(2)) != (0, 1, prediction.word(5)) or
            entered.fields[4:] != (buffer, child)):
        return 'predicted bank address or child differs from stock HLE'
    return 'verified'


def audit(case, game, *, require_live=False):
    capture = read_capture(case / 'scene.raw')
    identities = json.loads((case / 'scene.raw.identity.json').read_text(encoding='utf-8-sig'))
    stock = defaultdict(list)
    encoding = defaultdict(list)
    for row in capture.rows:
        stock[row.frame, row.kind].append(row)
        if row.kind in (8, 57, 58):
            encoding[row.frame].append(row)
    native_shapes = {(section.archive, section.model, section.shape) for section in terrain_catalog(game)}
    geometry_cache = {}
    frames = []
    for frame in range(capture.frame - 1, capture.frame + 2):
        sources = defaultdict(set)
        for row in stock[frame, 1]:
            if row.fields[5] == 0x146AA8C:
                sources[row.fields[:2]].add((row.fields[3], row.words[:48]))
        calls = {row.fields[0]: row for row in stock[frame, 9]}
        replay = {row.fields[0]: row for row in stock[frame + 1, 10]}
        attempts = {row.fields[0]: row for row in stock[frame, 8] if row.subtype == 0}
        compact = {row.fields[0] for row in stock[frame, 16]}
        programs = {row.fields[0]: row for row in stock[frame + 1, 13]
                    if (pair(row, 2), pair(row, 4)) == MAIN_COLOR and row.fields[0] in attempts}
        targets = {row.fields[1:3] for seq, row in programs.items() if seq in compact}
        if len(targets) != 1:
            raise ValueError(f'Expected one witnessed main color/depth target pair at source frame {frame}')
        observed = {row.fields[:5]: row for row in stock[frame, 67]}
        if len(observed) != len(stock[frame, 67]):
            raise ValueError(f'A pre-encoding color witness appeared more than once at frame {frame}')
        predicted = {}
        banked = {}
        pre_encoding = {}
        for row in encoding[frame]:
            if row.kind == 57:
                node = row.fields[:3]
                predicted[node] = row
                banked.pop(node, None)
            elif row.kind == 58:
                banked[row.fields[:3]] = row
            else:
                node = *row.fields[1:3], row.fields[5]
                pre_encoding[row.fields[0]] = predicted.pop(node, None), banked.pop(node, None)
        enters = {row.fields[0]: row for row in stock[frame, 60]}
        counts = Counter()
        pools = defaultdict(set)
        for seq, program in programs.items():
            if seq in compact:
                continue
            attempt = attempts[seq]
            state = replay[seq]
            call = calls[seq]
            if (program.fields[1:3] not in targets or any(program.fields[3:]) or program.word(13) or
                    tuple(state.word(i) for i in (1, 2, 4, 5, 6, 7, 8, 16, 26, 27, 28, 30, 31)) !=
                    (1, 1, 0, 0, 1, 1, 63, 52, 1280, 720, 0, 2, 0) or
                    (state.fields[2], state.fields[3], state.fields[5]) != (call.fields[2], call.fields[4], call.fields[5])):
                raise ValueError(f'Color draw {seq} does not have the proven main target, depth, and child state')
            origin = sources[attempt.fields[1:3]]
            if len(origin) != 1:
                raise ValueError(f'Color draw {seq} has no unambiguous typed producer')
            resource, transform = next(iter(origin))
            archive, model = identity = resource_identity(resource, identities)
            if identity not in geometry_cache:
                geometry_cache[identity] = owned_shapes(game, identity)
            shapes = geometry_cache[identity][call.word(6), call.word(7)]
            if len(shapes) != 1:
                raise ValueError(f'Color draw {seq} does not resolve a single BFRES section')
            shape, material, mesh, offset, digest = shapes[0]
            address = stock_index_address(call)
            if (address - offset) & 0xffff:
                raise ValueError(f'Color draw {seq} does not resolve an aligned archive pool')
            pools[archive].add(address - offset)
            node = *attempt.fields[1:3], attempt.fields[5]
            witness = observed.get((*node, *call.fields[1:3]))
            status = live_join(witness, *pre_encoding[seq], enters.get(seq), call,
                               transform, (address, offset, digest))
            counts[archive, model, shape, material, mesh, call.word(6), call.word(7), offset, f'{digest:016x}',
                   (archive, model, shape) in native_shapes, status] += 1
        if not counts:
            raise ValueError(f'No additional main color leaves measured for frame {frame}')
        if any(len(origins) != 1 for origins in pools.values()):
            raise ValueError(f'Color leaves use multiple stock pools for one archive at source frame {frame}')
        fields = ('archive', 'model', 'shape', 'material', 'mesh', 'index_type', 'index_count', 'index_offset',
                  'owned_index_digest', 'in_live_catalog', 'pre_encoding_status')
        geometries = [dict(zip(fields, key), calls=count) for key, count in counts.most_common()]
        eligible = [group for group in geometries if group['in_live_catalog']]
        unverified = sum(group['calls'] for group in eligible if group['pre_encoding_status'] != 'verified')
        if require_live and unverified:
            raise ValueError(f'{unverified} catalog color leaves lack a valid live witness at source frame {frame}')
        frames.append(dict(source_frame=frame, replay_frame=frame + 1, additional_leaves=sum(counts.values()),
                           leaves_in_live_catalog=sum(group['calls'] for group in eligible),
                           catalog_leaves_with_live_witness=sum(group['calls'] for group in eligible) - unverified,
                           shapes=geometries))
    return dict(frames=frames)


def uncovered_stock(case, witness, game, *, allow_catalog_fallback=False):
    capture = read_capture(case / 'scene.raw')
    identities = json.loads((case / 'scene.raw.identity.json').read_text(encoding='utf-8-sig'))
    covered_models = {(section.archive, section.model) for section in terrain_catalog(game)} if allow_catalog_fallback else set()
    producer = {(row.frame, *row.fields[:2]): row.fields[3] for row in capture.rows if row.kind == 1}
    attempts = {row.fields[0]: row for row in capture.rows if row.kind == 8 and row.subtype == 0}
    compact = {row.fields[0] for row in capture.rows if row.kind == 16}
    result = {}
    for frame in audit(witness, game, require_live=True)['frames']:
        source, replay = frame['source_frame'], frame['replay_frame']
        expected = Counter()
        for shape in frame['shapes']:
            if not shape['in_live_catalog']:
                expected[shape['archive'], shape['model']] += shape['calls']
        drawn = {row.fields[0] for row in capture.rows if row.kind == 10 and row.frame == replay and row.word(7) == 1}
        actual = Counter()
        for row in capture.rows:
            seq = row.fields[0]
            if (row.kind, row.frame) != (13, replay) or seq not in attempts or seq not in drawn or seq in compact:
                continue
            if (pair(row, 2), pair(row, 4)) != MAIN_COLOR:
                continue
            attempt = attempts[seq]
            node = attempt.fields[1:3]
            resource = producer.get((source, *node), producer.get((attempt.frame, *node)))
            if resource is None:
                raise ValueError(f'Uncovered stock color draw {seq} has no measured producer')
            actual[resource_identity(resource, identities)] += 1
        uncovered = Counter({key: count for key, count in actual.items() if key not in covered_models})
        if uncovered != expected:
            raise ValueError(f'Uncovered stock color replay changed at frame {replay}')
        result[replay] = {'/'.join(key): count for key, count in sorted(actual.items())}
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('case', type=Path)
    parser.add_argument('--game-root', type=Path, default=ROOT / 'private/game/romfs')
    parser.add_argument('--require-live', action='store_true')
    args = parser.parse_args()
    result = audit(args.case, args.game_root, require_live=args.require_live)
    (args.case / 'selector0-shape-joins.json').write_text(json.dumps(result, indent=2) + '\n', encoding='utf-8')
    for row in result['frames']:
        print(f"{row['source_frame']}: {row['additional_leaves']} additional color leaves, "
              f"{row['leaves_in_live_catalog']} covered by the catalog, "
              f"{row['catalog_leaves_with_live_witness']} verified before encoding")


if __name__ == '__main__':
    main()
