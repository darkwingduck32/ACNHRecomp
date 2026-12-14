"""Verify actual forwarder omissions and the ordered physical wave issues."""
from argparse import ArgumentParser
import json
from pathlib import Path


SITES = ('14ca198', '14ca5ac')


def verify(lines, frame, expected):
    records, issues = [], []
    for line in lines:
        if line.startswith('river-wave marker '):
            _, _, action, source, *fields = line.split()
            if int(source) != frame:
                raise ValueError('A recording marker escaped the requested frame')
            if action == 'record':
                site, buffer, epoch = fields
                records.append((site, int(buffer, 16), int(epoch)))
            elif action == 'issue':
                replay, site, mode = fields
                issues.append((int(replay), site, mode))
            else:
                raise ValueError(f'Unknown wave marker action {action}')
    if tuple(site for site, _, _ in records) != SITES:
        raise ValueError('Expected exactly two ordered wave HLE omissions')
    if records[0][1] != records[1][1] or not records[0][1] or not 0 < records[0][2] <= records[1][2]:
        raise ValueError('The height and normal did not share a valid recording buffer')
    if issues != [(frame + 1, site, expected) for site in SITES]:
        raise ValueError('The physical wave issues did not match the requested replay frame and mode')
    return dict(source=frame, replay=frame + 1, command_buffer=hex(records[0][1]), draw_hle_omissions=2,
                native_draws=2 if expected == 'native' else 0, stock_draws=2 if expected == 'stock' else 0)


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('case', type=Path)
    parser.add_argument('--frame', type=int, default=1380)
    parser.add_argument('--expect', choices=('native', 'stock'), required=True)
    args = parser.parse_args()
    try:
        with (args.case / 'stdout.log').open(encoding='utf-8', errors='replace') as lines:
            print(json.dumps(verify(lines, args.frame, args.expect), indent=2))
    except (OSError, ValueError) as error:
        parser.error(str(error))


if __name__ == '__main__':
    main()
