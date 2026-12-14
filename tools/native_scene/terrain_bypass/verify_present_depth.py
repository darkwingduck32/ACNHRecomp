"""Verify the held in-pass depth catalog against the prepared native scene and stock control."""

import argparse
from collections import defaultdict
import json
from pathlib import Path
from struct import pack

import numpy as np
from PIL import ImageFilter

from authored_config import wave_bytes
from depth_meshes import MESHES
from verify import ROOT, expected_coverage, read_capture
from verify_catalog import capture_depth, depth_comparison
from tools.native_scene.camera import OUTDOOR_BENT_VIEW_CALLER, vulkan_view_projection
from tools.native_scene.reference_capture.verify_live import with_authored_drum
from tools.native_scene.terrain_selection import camera_rows, projection_row, unique_camera_matrix


def prepared_input(capture):
    source = capture.frame
    view = unique_camera_matrix(capture, list(camera_rows(capture, 3, OUTDOOR_BENT_VIEW_CALLER)), 48, 'held view')
    projection = projection_row(capture, 0x3883AB0, 100000, 16 / 9)
    camera = vulkan_view_projection(capture.rows[view].floats(0, 12), capture.rows[projection].floats(0, 16))
    drum = [row.floats(0, 8) for row in capture.rows if row.kind == 50 and row.frame == source]
    authored = [row for row in capture.rows if row.kind == 68]
    if len(drum) != 1 or len(authored) != 1 or authored[0].frame != source + 1 or authored[0].fields[0] != source:
        raise ValueError('Expected one prepared depth input for the measured replay')
    if pack('<24f', *camera, *drum[0]) != authored[0].words[:96]:
        raise ValueError('The prepared Vulkan camera or Drum values differ from the independent source frame')


def measure(case, forced, *, fallback=None, allow_guarded_fallback=False, game=ROOT / 'private/game'):
    capture = with_authored_drum(read_capture(case / 'scene.raw'), wave_bytes(game))
    prepared_input(capture)
    source = capture.frame
    replay = source + 1
    rows = defaultdict(list)
    for row in capture.rows:
        rows[row.frame, row.kind].append(row)
    attempts = {row.fields[0] for row in rows[source, 8] if row.subtype == 2}
    members = {row.fields[0]: row for row in rows[source, 16] if row.fields[0] in attempts}
    direct = {row.fields[0]: row for row in rows[source, 59] if row.fields[0] in attempts}
    if set(members) != direct.keys() or len(members) != sum(mesh[3] for mesh in MESHES):
        raise ValueError('The composed selector-2 pass did not record the complete held catalog through direct pairs')
    if any(row.fields[0] in members for row in rows[source, 60]):
        raise ValueError('A composed depth pair also entered the stock CallCommands HLE')
    spans = [row for row in rows[replay, 15] if row.word(21) and row.word(23)]
    if len(spans) != len(MESHES) or {row.word(24) for row in spans} != set(range(len(MESHES))):
        raise ValueError('Expected all seven verified depth spans')
    if fallback:
        comparison = read_capture(fallback / 'scene.raw')
        stock_order = [row.word(24) for row in comparison.rows if row.kind == 15 and row.frame == replay and
                       row.word(21) and row.word(23) and row.subtype == 7]
        if stock_order != [row.word(24) for row in spans]:
            raise ValueError('Native and forced-stock depth spans differ in order')
    child_replay = [row for row in rows[replay, 10] if row.fields[0] in members]
    uniforms = [row for row in rows[replay, 61] if row.fields[0] in members]
    sealed = defaultdict(list)
    for row in capture.rows:
        if row.kind == 12 and row.subtype == 1 and row.fields[0] in members:
            sealed[row.fields[1], row.fields[3]].append(row.fields[0])
    snapshots = {row.subtype: row for row in rows[replay, 63]}
    expected_uniforms, expected_child_draws, depths = [], [], []
    omitted = set()
    for span in spans:
        slot = span.word(24)
        first, parent, _, start, end, count = span.fields
        geometry = MESHES[slot][:3]
        sequence = sealed[parent, start]
        stock = span.subtype != 0
        if ((forced and span.subtype != 7) or (not forced and stock and not allow_guarded_fallback) or
                count != MESHES[slot][3] or start != end or
                len(sequence) != count or sequence[0] != first or any(direct[seq].subtype != slot for seq in sequence)):
            raise ValueError(f'Composed depth marker changed the held identity or outcome for {geometry}')
        if stock:
            snapshot = snapshots.get(slot)
            if snapshot is None or snapshot.fields[:5] != (first, parent, count, 1, 1):
                raise ValueError(f'Missing stock depth snapshots for {geometry}')
            expected_child_draws.extend(sequence)
        else:
            if (span.word(6), span.word(7), span.word(9), span.word(22)) != (97, 126, 1, 3):
                raise ValueError(f'Missing exact native D32 pipeline or snapshots for {geometry}')
            omitted.update(sequence)
        for index in range(count) if stock else (count - 1,):
            seq = sequence[index]
            address = direct[seq].fields[5]
            expected_uniforms.append((int(not stock), seq, parent, index, address, address, 192))

        before, after = capture_depth(case, slot)
        mask = expected_coverage(capture.rows, source, parent, start, end, count, drum=True, geometry=geometry)
        changed = before != after
        outside = np.asarray(mask.filter(ImageFilter.MaxFilter(5))) == 0
        if np.any(after > before) or np.any(changed & outside):
            raise ValueError(f'Composed depth output escaped the owned geometry for {geometry}')
        entry = dict(shape='/'.join(geometry), instances=count, outcome=span.subtype,
                     changed_depth_pixels=int(changed.sum()))
        if fallback:
            entry['comparison'] = depth_comparison(before, after, *capture_depth(fallback, slot))
        depths.append(entry)

    if [row.fields[0] for row in child_replay] != expected_child_draws:
        raise ValueError('The selected depth child order differs from its guarded fallback')
    for row in child_replay:
        original = members[row.fields[0]]
        if (row.fields[2:4] != (original.fields[1], original.fields[3]) or row.fields[5] != original.fields[4] or
                (row.word(6), row.word(7)) != (1, 1)):
            raise ValueError('A forced depth child changed its original handle, epoch, fingerprint or draw result')
    if [(row.subtype, *row.fields) for row in uniforms] != expected_uniforms:
        raise ValueError('The composed depth replay changed the original bank-1 bindings')
    if not any(entry['changed_depth_pixels'] for entry in depths[1:]):
        raise ValueError('No additional composed mesh changed D32')
    return dict(frame=source, fallback=forced, direct_pairs=len(members), native_depth_draws=sum(row.subtype == 0 for row in spans),
                actual_stock_depth_draws=len(child_replay), depth_spans=depths), frozenset(omitted)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('case', type=Path)
    parser.add_argument('--forced-stock', action='store_true')
    parser.add_argument('--compare-fallback', type=Path)
    parser.add_argument('--allow-guarded-fallback', action='store_true', help='Verify actual stock fallback in a mixed active capture')
    args = parser.parse_args()
    if args.forced_stock and args.compare_fallback:
        parser.error('Compare the active case to a separate stock fallback case')
    report, _ = measure(args.case, args.forced_stock, fallback=args.compare_fallback,
                        allow_guarded_fallback=args.allow_guarded_fallback)
    (args.case / 'present-depth.json').write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
    print(json.dumps(report))


if __name__ == '__main__':
    main()
