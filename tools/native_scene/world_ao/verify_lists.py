"""Locate the World AO Base_0 draws and their parent recording boundaries."""

from argparse import ArgumentParser
from collections import Counter, defaultdict
import json
from pathlib import Path
from struct import pack, unpack_from

from ..capture import read_capture
from .verify import verify


CALL_LIST = 5
BIND_UNIFORM = 8
DRAW_ELEMENTS = 24


def command_address(row):
    return unpack_from('<Q', row.words)[0]


def analyze(capture, romfs, identities, source_frame):
    details, _, _, _, models = verify(capture, identities, romfs, source_frame)
    replay = source_frame + 1
    expected = [pack('<12f', *model) for model in models]
    roster = set(expected)
    index_digest = int(details['base_index_fnv64'], 16)
    color = int(details['color_texture'], 16)
    stock = {row.fields[4]: row for row in capture.rows if (row.kind, row.subtype, row.frame) == (83, 2, replay) and
             row.fields[0] == color and row.fields[3] == index_digest and row.words[:48] in roster}
    ordered_draws = sorted(stock)
    if [stock[serial].words[:48] for serial in ordered_draws] != expected:
        raise ValueError('the AO selector order differs from stock draw order')

    ancestry = {}
    by_list = defaultdict(dict)
    leaves, call_sites = [], []
    for command in capture.rows:
        if command.kind != 84 or command.frame != replay or command.fields[4] != color:
            continue
        owner, epoch, index, depth, _, prior_draw = command.fields
        root = (owner, epoch, depth)
        old = by_list[root].setdefault(index, command)
        if (old.subtype, old.words[:44]) != (command.subtype, command.words[:44]):
            raise ValueError('a captured list changed during replay')
        for level in range(depth + 1, 9):
            ancestry.pop(level, None)
        ancestry[depth] = command
        expected_draw = stock.get(prior_draw + 1)
        if command.subtype != DRAW_ELEMENTS or expected_draw is None:
            continue
        if command_address(command) != expected_draw.fields[2] or command.word(6) != 6:
            raise ValueError('recorded AO index range differs from its issued draw')
        leaves.append((owner, epoch, depth, index, command.word(10), prior_draw + 1))
        if depth and (call := ancestry.get(depth - 1)) and call.subtype == CALL_LIST and command_address(call) == owner:
            call_sites.append(call)

    if [row[-1] for row in leaves] != ordered_draws:
        raise ValueError('the baseline command witness does not contain the complete ordered Base_0 span')
    parent_lists = Counter((row.fields[0], row.fields[1], row.fields[3]) for row in call_sites)
    owners = Counter((owner, epoch, depth, index, size) for owner, epoch, depth, index, size, _ in leaves)
    intervals = []
    for (owner, epoch, depth), count in parent_lists.items():
        calls = sorted(row.fields[2] for row in call_sites if row.fields[0] == owner and row.fields[1] == epoch)
        sequence = by_list[(owner, epoch, depth)]
        pairs = sum((bind := sequence.get(index - 1)) is not None and bind.subtype == BIND_UNIFORM and
                    bind.word(6) == 0 and bind.word(7) == 1 and bind.word(2) == 192 for index in calls)
        first, last = calls[0] - (pairs == len(calls)), calls[-1]
        operations = Counter(sequence[index].subtype if index in sequence else 'missing' for index in range(first, last + 1))
        intervals.append(dict(list_handle=f'{owner:x}', epoch=epoch, depth=depth, first=first, last=last,
                              base_calls=count, adjacent_model_binds=pairs,
                              operations={str(op): value for op, value in operations.items()}))

    return dict(source_frame=source_frame, replay_frame=replay, base_draws=len(leaves),
                issued_contiguously=ordered_draws[-1] - ordered_draws[0] + 1 == len(ordered_draws),
                direct_list_shapes=[dict(handle=f'{owner:x}', epoch=epoch, depth=depth, ordinal=index, size=size, draws=count)
                                    for (owner, epoch, depth, index, size), count in owners.items()],
                parent_intervals=intervals)


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('case', type=Path)
    parser.add_argument('--frame', type=int, default=1380)
    args = parser.parse_args()
    raw = args.case / 'scene.raw'
    identities = json.loads(raw.with_suffix('.raw.identity.json').read_text(encoding='utf-8-sig'))
    result = analyze(read_capture(raw, frame=args.frame), args.case / 'romfs', identities, args.frame)
    output = json.dumps(result, indent=2)
    (args.case / 'world-ao-list.json').write_text(output + '\n', encoding='utf-8')
    print(output)


if __name__ == '__main__':
    main()
