"""Reduce raw MapMiniPage and solved layout witnesses."""
import argparse
from dataclasses import asdict
import json
from math import isfinite
from pathlib import Path

from ..capture import read_capture
from .solved import SolvedPane

PANES = ('W_Base_00', 'L_MapMini_00', 'N_InOut_01', 'P_Capture_00', 'P_Map_00')


class MinimapUnavailable(ValueError):
    """A supported static sprite cannot be published for this frame."""


def reduce_minimap(capture, viewport):
    """Require a unique typed lifecycle row and a paired visible outer layout."""
    reports = set()
    pane_rows = {}
    queries = set()
    for row in capture.rows:
        if row.frame != capture.frame or row.kind not in (108, 109, 110):
            continue
        if row.kind == 110:
            raise ValueError('minimap witness frame budget exceeded')
        if row.kind == 108:
            page, layout, object_, site, part, visibility = row.fields
            if row.subtype == 3 and site in (0x2e27208, 0x2e272c0, 0x2e27318, 0x2e27388):
                raise MinimapUnavailable('minimap entered its hide or exit path')
            if not (page and layout and object_ and part):
                raise ValueError('invalid typed minimap owner')
            key, selected_at, state, lifecycle = [row.word(i) for i in range(4)]
            identity = (page, layout, object_, part, visibility)
            if site == 0x2e2729c and row.subtype in (0, 1):
                queries.add((identity, row.subtype))
                continue
            if site != 0x2e27114 or row.subtype != 2 or key not in (0, 1, 2, 0xffffffff):
                raise ValueError('invalid typed minimap update')
            if key != 0xffffffff and selected_at > capture.frame:
                raise ValueError('minimap selector is newer than its frame')
            reports.add((identity, key, selected_at, state, lifecycle,
                         row.words[16], row.words[17], row.word(5)))
            continue

        pointer, outer, draw_info, site, parent, root = row.fields
        if site != 0x27d6e8 or not 0 <= row.subtype < len(PANES) or not (pointer and draw_info and parent):
            raise ValueError('invalid solved minimap layout row')
        name = PANES[row.subtype]
        if row.words[64:89].split(b'\0', 1)[0] != name.encode('ascii'):
            raise ValueError('minimap pane role/name mismatch')
        matrix, size = row.floats(0, 12), row.floats(12, 2)
        flags, local, effective, origin = row.words[56:60]
        if (not all(map(isfinite, matrix + size)) or min(size) < 0 or
                (origin & 3) > 2 or ((origin >> 2) & 3) > 2):
            raise ValueError('invalid solved minimap pane geometry')
        value = SolvedPane(name, matrix, size, flags, local, effective, origin)
        identity = (pointer, outer, draw_info, parent, root)
        observations = pane_rows.setdefault(name, {})
        if observations.setdefault(identity, value) != value:
            raise ValueError(f'conflicting solved minimap pane {name}')

    if len(reports) != 1:
        if not reports:
            raise MinimapUnavailable('no typed minimap idle update')
        raise ValueError('expected one stable typed minimap update')
    (owner, key, selected_at, state, lifecycle, mode, allowed, countdown), = reports
    if key == 0xffffffff or lifecycle != 4 or state != 3:
        raise MinimapUnavailable('no qualified minimap idle state with a selected MapPos key')
    if len(queries) > 1 or any(query_owner != owner for query_owner, _ in queries):
        raise ValueError('ambiguous minimap transition query')
    if any(result for _, result in queries):
        raise MinimapUnavailable('minimap queued its visibility transition')
    wanted = ('W_Base_00', 'L_MapMini_00', 'N_InOut_01', 'P_Capture_00', 'P_Map_00')
    values = {}
    for name in wanted:
        observations = pane_rows.get(name, {})
        if name != wanted[0]:
            basis, _ = values[wanted[0]]
            observations = {identity: pane for identity, pane in observations.items()
                            if (identity[1], identity[2], identity[4]) == (basis[1], basis[2], basis[4])}
        if len(observations) != 1:
            if not observations:
                raise MinimapUnavailable(f'no solved minimap pane {name}')
            raise ValueError(f'expected one solved minimap pane {name}')
        (identity, value), = observations.items()
        values[name] = (identity, value)
    (base_id, base), (part_id, part), (outer_id, _), (_, capture_pane), (_, map_pane) = (
        values[name] for name in wanted)
    if ((base_id[1], base_id[4]) != (part_id[1], part_id[4]) or
            base_id[1] != outer_id[0] or base_id[4] != outer_id[4] or base_id[3] != part_id[3]):
        raise ValueError('minimap outer panes have different hierarchy owners')
    if any(not (pane.flags & 1) or pane.effective_alpha != 255 for _, pane in values.values()):
        raise MinimapUnavailable('minimap hierarchy is not fully visible')
    if key == 0 and base.size != (380.0, 320.0):
        raise ValueError('solved minimap window extent conflicts with its MapPos key')
    if capture_pane.size != (354.0, 290.0) or map_pane.size != (380.0, 380.0):
        raise ValueError('solved minimap capture panes have unexpected sizes')

    corners = base.corners()
    (left, top), (right, top_right), (right_bottom, bottom), (left_bottom, bottom_left) = corners
    if (left >= right or bottom >= top or
            (top, right, bottom, left) != (top_right, right_bottom, bottom_left, left_bottom)):
        raise ValueError('solved minimap viewport bounds are not axis-aligned')
    width, height = viewport
    if min(width, height) <= 0:
        raise ValueError('invalid occupied viewport')
    rect = (0.5 + left/1920, 0.5 - top/1080, 0.5 + right/1920, 0.5 - bottom/1080)
    return dict(frame=capture.frame, map_pos=key, selected_at_frame=selected_at,
                state=state, lifecycle=lifecycle, mode=mode, allowed=allowed, countdown_raw=countdown,
                transition_query=next(iter(queries))[1] if queries else None,
                visible=True, static_profile_supported=key == 0,
                static_bounds=rect,
                viewport_bounds=(rect[0]*width, rect[1]*height, rect[2]*width, rect[3]*height),
                panes={name: asdict(pane) for name, (_, pane) in values.items()})


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('capture', type=Path)
    parser.add_argument('--frame', type=int)
    parser.add_argument('--viewport', nargs=2, type=int, required=True, metavar=('WIDTH', 'HEIGHT'))
    args = parser.parse_args()
    report = reduce_minimap(read_capture(args.capture, frame=args.frame), args.viewport)
    print(json.dumps(report, indent=2))


if __name__ == '__main__':
    main()
