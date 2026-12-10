"""Read the measured submission boundary around a native presentation."""


FIELDS = ('frame', 'scene_ready', 'top_lists', 'commands', 'draws', 'dispatches', 'counters', 'counter_type0',
          'uniform_updates', 'copy_to_cpu', 'copy_from_cpu', 'texture_copy', 'unresolved')


def read_submit_audit(lines):
    rows = []
    for line in lines:
        _, marker, values = line.partition('native scene submit audit ')
        if marker:
            row = values.split()
            if len(row) != len(FIELDS) or any(not value.isdigit() for value in row):
                raise ValueError('Malformed native submit audit row')
            rows.append(dict(zip(FIELDS, map(int, row))))
    return rows
