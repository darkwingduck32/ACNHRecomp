"""Inspect pre-draw outdoor clock pane calculations."""
from dataclasses import dataclass
from math import isfinite


NAMES = (
    'L_Clock_00', 'P_CaptureMain_00', 'P_CaptureShadow_00', 'N_Time_00',
    'N_Date_00', 'T_Hour_00', 'T_Minute_00', 'T_AmpmEnd_00', 'T_MonthBefore_00',
    'T_DayAfter_00', 'T_Week_00', 'N_WeekBase_00_USenEUen', 'P_WeekEnd_00',
    'W_WeekBase_00_USenEUen', 'W_Line_00', 'N_Pos_00', 'P_Colon_00',
    'P_Colon_01', 'N_SpaceWeekEnd_00',
)


@dataclass(frozen=True)
class SolvedPane:
    name: str
    matrix: tuple[float, ...]
    size: tuple[float, float]
    flags: int
    local_alpha: int
    effective_alpha: int
    origin: int

    def corners(self):
        """Return TL, TR, BR, BL in solved 2D layout coordinates (Y up)."""
        width, height = self.size
        left = (-width / 2, 0.0, -width)[self.origin & 3]
        top = (height / 2, 0.0, height)[(self.origin >> 2) & 3]
        right, bottom = left + width, top - height
        a, b, _, tx, d, e, _, ty = self.matrix[:8]
        return tuple(
            (a*x + b*y + tx, d*x + e*y + ty)
            for x, y in ((left, top), (right, top), (right, bottom), (left, bottom))
        )


def solved_panes(capture):
    """Return native Parts witness and unambiguous name-to-pane observations.

    The native parts pointer is a diagnostic identity. It is independent of
    the high-level Clock layout binding until that relationship is verified.
    """
    parts = set()
    panes = {}
    identities = {}
    for row in capture.rows:
        if row.frame != capture.frame or row.kind not in (103, 104):
            continue
        if row.kind == 104:
            raise ValueError('HUD solved pane observation exceeded its frame budget')
        pane, part, draw_info, site, _, vtable = row.fields
        if (row.subtype >= len(NAMES) or site != 0x27D6E8 or
                not (pane and part and draw_info and vtable)):
            raise ValueError('invalid HUD solved pane observation')
        name = NAMES[row.subtype]
        raw_name = row.words[64:89].split(b'\0', 1)[0]
        if raw_name != name.encode('ascii') or (pane == part) != (row.subtype == 0):
            raise ValueError('invalid HUD solved pane name or root')
        matrix, size = row.floats(0, 12), row.floats(12, 2)
        flags, local, effective, origin = row.words[56:60]
        if (not all(map(isfinite, matrix + size)) or min(size) < 0 or
                (origin & 3) == 3 or ((origin >> 2) & 3) == 3):
            raise ValueError('invalid HUD solved pane geometry')
        value = SolvedPane(name, matrix, size, flags, local, effective, origin)
        if name in panes and (panes[name] != value or identities[name] != pane):
            raise ValueError(f'ambiguous HUD solved pane {name}')
        parts.add(part)
        identities[name] = pane
        panes[name] = value
    if len(parts) != 1 or NAMES[0] not in panes:
        raise ValueError('expected one complete native outdoor clock Parts witness')
    return next(iter(parts)), panes


def solved_text(capture, part):
    """Return exact UTF-16 strings and the glyph-space affine per pane."""
    result = {}
    for row in capture.rows:
        if row.frame != capture.frame or row.kind != 105:
            continue
        pane, root, draw_info, site, _, vtable = row.fields
        if not (pane and draw_info and vtable) or root != part or site != 0x289788:
            raise ValueError('unbound HUD solved text observation')
        if not 5 <= row.subtype <= 10 or not 1 <= row.word(31) <= 15:
            raise ValueError('invalid HUD solved text size or role')
        name = NAMES[row.subtype]
        if row.words[64:89].split(b'\0', 1)[0] != name.encode('ascii'):
            raise ValueError('invalid HUD solved text pane name')
        size = row.word(31) * 2
        text = row.words[92:92 + size].decode('utf-16-le')
        matrix = row.floats(0, 12)
        if not all(map(isfinite, matrix)) or any(ord(char) < 32 for char in text):
            raise ValueError('invalid HUD solved text payload')
        value = text, matrix
        if name in result and result[name] != value:
            raise ValueError(f'ambiguous HUD solved text {name}')
        result[name] = value
    return result
