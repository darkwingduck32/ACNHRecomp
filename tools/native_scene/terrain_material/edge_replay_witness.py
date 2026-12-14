"""Compare a guarded stock grass draw with the same frame's typed camera."""
import argparse
import json
from math import isfinite
from pathlib import Path

from ..camera import OUTDOOR_BENT_VIEW_CALLER
from ..capture import read_capture


def reduce_witness(capture, *, source_frame=None, require_typed=False):
    rows = [row for row in capture.rows if row.frame == capture.frame and row.kind == 112]
    pairs = {}
    for row in rows:
        pair = pairs.setdefault((row.fields[:3], row.word(28)), {})
        if row.subtype not in (0, 1) or row.subtype in pair:
            raise ValueError('invalid or repeated stock grass evidence row')
        pair[row.subtype] = row
    if not pairs or any(pair.keys() != {0, 1} for pair in pairs.values()):
        raise ValueError('expected paired evidence for at least one guarded stock grass draw')
    cameras = [row for row in capture.rows
               if row.frame == (source_frame if source_frame is not None else capture.frame - 1) and
               row.kind == 3 and row.subtype == 0 and
               row.fields[2] == OUTDOOR_BENT_VIEW_CALLER]
    if len({row.words[:60] for row in cameras}) > 1:
        raise ValueError('conflicting typed bent cameras')
    if require_typed and not cameras:
        raise ValueError('missing typed bent camera')
    camera = cameras[0] if cameras else None
    reports = [_draw_report(pair[0], pair[1], camera) for pair in pairs.values()]
    matching = [report for report in reports if report['view_bytes_match'] is True]
    if len(matching) > 1:
        raise ValueError('multiple packed eyes share the typed bent view')
    if require_typed and not matching:
        raise ValueError('stock grass draws do not include the typed bent view')
    result = matching[0] if matching else reports[0]
    result['other_stock_eyes'] = [report['stock_eye'] for report in reports if report is not result]
    return result


def _draw_report(data, samples, camera):
    if (not all(data.fields[:3]) or data.fields[3:5] != (0, 0x76654A029AF52D66) or
            (data.word(27) and data.word(27) + 1 != data.frame)):
        raise ValueError('invalid stock grass draw identity')
    eye = data.floats(8, 3)
    typed_eye = camera.floats(12, 3) if camera else ()
    view = data.floats(14, 12)
    ratio, exponent, normal_bias = data.floats(11, 3)
    shape = samples.floats(16, 12)
    if not all(map(isfinite, (*eye, *typed_eye, *view, *shape,
                             ratio, exponent, normal_bias))):
        raise ValueError('nonfinite grass draw constants')
    state, size = data.word(1), data.word(26)
    size_valid = 1 <= size <= 16 if state == 1 else size == 0
    if state not in (0, 1, 2) or not size_valid:
        raise ValueError('invalid stock color binding record')
    recovered_eye = tuple(-sum(view[row * 4 + col] * view[row * 4 + 3] for row in range(3))
                          for col in range(3))
    return {
        'replay_frame': data.frame,
        'recording_sequence': data.word(28) or None,
        'typed_source_frame': camera.frame if camera else None,
        'stock_eye': eye,
        'typed_eye': typed_eye or None,
        'eye_bytes_match': data.words[32:44] == camera.words[48:60] if camera else None,
        'eye_max_abs_error': max(abs(a - b) for a, b in zip(eye, typed_eye, strict=True)) if camera else None,
        'view_bytes_match': data.words[56:104] == camera.words[:48] if camera else None,
        'eye_from_rigid_inverse': recovered_eye,
        'color': {
            'attribute_count': data.word(0),
            'state': ('zero_fallback', 'readable', 'unresolved_bound_data')[state],
            'nvn_format': data.word(2),
            'vk_format': data.word(3),
            'stream': data.word(4),
            'offset': data.word(5),
            'stride': data.word(6),
            'divisor': data.word(7),
            'four_vertex_bytes': [samples.words[i:i + size].hex() for i in range(0, 64, 16)] if size else [],
        },
        'edge_ratio': ratio,
        'exponent': exponent,
        'normal_bias': normal_bias,
        'shape': shape,
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('capture', type=Path)
    parser.add_argument('--frame', type=int)
    parser.add_argument('--source-frame', type=int)
    parser.add_argument('--require-typed', action='store_true')
    args = parser.parse_args()
    report = reduce_witness(read_capture(args.capture, frame=args.frame), source_frame=args.source_frame,
                            require_typed=args.require_typed)
    print(json.dumps(report, indent=2, allow_nan=False))


if __name__ == '__main__':
    main()
