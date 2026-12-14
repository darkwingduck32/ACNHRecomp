"""Join the final-copy marker to its source receipt and actual indexed issue."""
import re


RECORD = re.compile(r'terminal-record marker (\d+) ([\da-f]+) ([\da-f]+) ([012]) (\d+)')
REPLAY = re.compile(r'terminal-record replay (\d+) (\d+) ([\da-f]+) ([\da-f]+) ([012]) (\d+) ([01])')
PUBLICATION = re.compile(r'native scene channel frame (\d+) sent')
OPENING = re.compile(r'terminal-witness counter (\d+) ([\da-f]+) [\da-f]+')
ISSUE = re.compile(r'terminal-witness replay (\d+) (\d+) 384a400 ([\da-f]+) ([\da-f]+) ')
DECISION = re.compile(r'terminal-cut (\d+) (skip|stock) (\d+) [a-z]+')


def audit(lines, decisions, expected, *, enabled):
    markers, replays = {}, {}
    publications, openings, issues, decisions_in_trace = {}, {}, {}, {}
    for number, line in enumerate(lines):
        if line.startswith('terminal-record '):
            if not enabled:
                raise ValueError('terminal recording changed without its explicit opt-in')
            if match := RECORD.fullmatch(line):
                frame, buffer, indices, index_type, epoch = match.groups()
                frame = int(frame)
                if frame in markers:
                    raise ValueError(f'duplicate terminal marker at frame {frame}')
                markers[frame] = number, buffer, indices, int(index_type), int(epoch)
            elif match := REPLAY.fullmatch(line):
                source, frame, buffer, indices, index_type, epoch, admitted = match.groups()
                source = int(source)
                if source in replays:
                    raise ValueError(f'terminal marker replayed more than once at frame {source}')
                replays[source] = number, int(frame), buffer, indices, int(index_type), int(epoch), admitted == '1'
            else:
                raise ValueError(f'invalid terminal recording row: {line}')
        elif enabled and (match := PUBLICATION.fullmatch(line)):
            publications[int(match[1])] = number
        elif enabled and (match := OPENING.fullmatch(line)):
            openings[int(match[1])] = number, match[2]
        elif enabled and (match := ISSUE.match(line)):
            issues[int(match[1])] = number, int(match[2]), match[3], match[4]
        elif enabled and (match := DECISION.fullmatch(line)):
            decisions_in_trace[int(match[1])] = number, match[2]

    if not enabled:
        return []
    outcomes = {row['replay_frame']: row['outcome'] for row in decisions}
    skipped = {frame for frame, outcome in outcomes.items() if outcome == 'skip'}
    if not markers or markers.keys() != replays.keys() or not skipped <= markers.keys() <= set(expected):
        raise ValueError('terminal marker coverage differs from the observed draw window')

    result = []
    for frame, (recorded, buffer, indices, index_type, record_epoch) in sorted(markers.items()):
        replayed, replay_frame, replay_buffer, replay_indices, replay_type, list_epoch, admitted = replays[frame]
        opening, opening_buffer = openings.get(frame, (-1, ''))
        issued, recorded_frame, issue_buffer, issue_indices = issues.get(frame, (-1, -1, '', ''))
        if (replay_frame != frame or recorded_frame != frame or not 0 < record_epoch <= list_epoch or
            not int(buffer, 16) or not int(indices, 16) or publications.get(frame - 1, recorded) >= recorded or
            not 0 <= opening < recorded < replayed < issued or
            buffer != opening_buffer or (buffer, indices) != (issue_buffer, issue_indices) or
            (buffer, indices, index_type) != (replay_buffer, replay_indices, replay_type)):
            raise ValueError(f'terminal marker does not match its recording and issue at frame {frame}')
        outcome = outcomes.get(frame)
        decided, actual = decisions_in_trace.get(frame, (-1, None))
        if outcome is None or outcome != actual or decided <= issued or (outcome == 'skip' and not admitted):
            raise ValueError(f'terminal issue lacks an admitted recording at frame {frame}')
        result.append(dict(replay_frame=frame, command_buffer=f'0x{buffer}', indices=f'0x{indices}',
                           index_type=index_type, record_epoch=record_epoch, list_epoch=list_epoch,
                           admitted=admitted, outcome=outcome))
    return result
