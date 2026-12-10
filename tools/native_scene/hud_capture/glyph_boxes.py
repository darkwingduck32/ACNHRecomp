"""Decode measured pre-encoding boxes for the six solved clock text panes."""
from dataclasses import dataclass
from math import isfinite

from .solved import NAMES, solved_panes, solved_text


@dataclass(frozen=True)
class GlyphBoxes:
    text: str
    font_size: tuple[float, float]
    line_spacing: float
    character_spacing: float
    local_boxes: tuple[tuple[float, float, float, float], ...]


def glyph_boxes(capture):
    part, _ = solved_panes(capture)
    text = solved_text(capture, part)
    panes = {r.subtype: (r.fields[0], r.fields[5]) for r in capture.rows
             if r.frame == capture.frame and r.kind == 105}
    grouped = {}
    for row in capture.rows:
        if row.frame != capture.frame or row.kind not in (106, 107):
            continue
        if row.kind == 107:
            raise ValueError('HUD glyph observation exceeded its frame budget')
        pane, buffer, start, site, count, vtable = row.fields
        if (panes.get(row.subtype) != (pane, vtable) or not buffer or site != 0x28984C or
                not 1 <= count <= 15 or start % 6 or start >= count):
            raise ValueError('invalid typed clock glyph observation')
        values = row.floats(0, min(count - start, 6) * 4)
        boxes = tuple(tuple(values[i:i + 4]) for i in range(0, len(values), 4))
        style = row.floats(24, 4)
        if (not all(map(isfinite, values + style)) or min(style[:2]) <= 0 or
                any(min(box[:2]) < 0 for box in boxes)):
            raise ValueError('invalid clock glyph geometry')
        name = NAMES[row.subtype]
        selected, batches = grouped.setdefault(name, ((buffer, count, style), {}))
        if selected != (buffer, count, style) or (start in batches and batches[start] != boxes):
            raise ValueError(f'ambiguous clock glyph boxes for {name}')
        batches[start] = boxes
    result = {}
    for name, ((_, count, style), batches) in grouped.items():
        label, _ = text[name]
        if count != len(label) or batches.keys() != set(range(0, count, 6)):
            raise ValueError(f'incomplete single-glyph-per-character run for {name}')
        boxes = tuple(box for offset in range(0, count, 6) for box in batches[offset])
        result[name] = GlyphBoxes(label, style[:2], style[2], style[3], boxes)
    return result
