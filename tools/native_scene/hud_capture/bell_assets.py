"""Read the local Bells badge parts, numbered text style, and authored artwork."""
from pathlib import Path
import re
from struct import unpack_from

from .decoration import _materials
from .layout import _layout, _layout_blocks, _panes, _sarc_member
from .text import _resource_slots


ART = {
    'P_IconBase_00': ('pic1', 'PocketMenuIconBellBase^s'),
    'W_BaseL_00': ('wnd1', 'PocketMenuBellBaseCornerL^s'),
    'W_BaseStripe_00': ('wnd1', 'PocketMenuBellBaseCorner^s'),
    'P_Icon_00': ('pic1', 'IconBell^w'),
}


def amount_text(value):
    """Accept positive, already localized US English integer pane values."""
    if not re.fullmatch(r'(?:0|[1-9][0-9]{0,8}|[1-9][0-9]{0,2}(?:,[0-9]{3}){1,2})', value):
        raise ValueError('invalid US English Bells amount')
    return value


def _block_by_name(layout):
    return {layout[offset + 12:offset + 36].split(b'\0', 1)[0].decode('ascii'): (kind.decode(), offset, size)
            for kind, offset, size in _layout_blocks(layout)
            if kind in (b'pic1', b'wnd1', b'txt1', b'prt1')}


def read_bell_layout(romfs: Path):
    top, *_ = _layout(romfs, 'Bell')
    _, part, part_length = _block_by_name(top)['L_Bell_00']
    if part_length != 112 or top[part + 96:part + part_length].rstrip(b'\0') != b'LBellCounterRT':
        raise ValueError('Bell does not instantiate the verified quantity widget')
    name = 'LBellCounterRT'
    layout, blob, arch, size = _layout(romfs, name)
    blocks = _block_by_name(layout)
    slots = {kind: _resource_slots(layout, start, length)
             for kind, start, length in _layout_blocks(layout) if kind in (b'txl1', b'fnl1')}
    materials = _materials(layout)
    _, text, length = blocks['T_Num_00']
    if length != 192:
        raise ValueError('unsupported Bells number pane')
    material_slot, font_slot = unpack_from('<2H', layout, text + 88)
    font = slots[b'fnl1'][font_slot]
    if font != 'SystemB_00.fcpx':
        raise ValueError('unexpected Bells font')
    art = {}
    for pane, (expected_kind, expected_texture) in ART.items():
        kind, start, length = blocks[pane]
        if kind != expected_kind:
            raise ValueError('unexpected Bells pane kind')
        if kind == 'pic1':
            if length != 136 or unpack_from('<8f', layout, start + 104) != (0, 0, 1, 0, 0, 1, 1, 1):
                raise ValueError('unsupported Bells picture coordinates')
            binding, = unpack_from('<H', layout, start + 100)
            caps = ()
        else:
            if length != 172 or unpack_from('<BB2xIII', layout, start + 100) != (1, 11, 112, 164, 0xffffffff):
                raise ValueError('unsupported Bells window structure')
            if unpack_from('<I', layout, start + 164)[0] != 168:
                raise ValueError('unsupported Bells window frame record')
            binding, = unpack_from('<H', layout, start + 168)
            caps = unpack_from('<4H', layout, start + 92)
        mat = materials[binding]
        texture = slots[b'txl1'][unpack_from('<H', mat, 44)[0]]
        if texture != expected_texture:
            raise ValueError('unexpected Bells texture')
        art[pane] = dict(texture=texture, color=tuple(mat[40:44]), caps=caps)
    combined_start, combined_size = _sarc_member(blob, arch, size, 'timg/__Combined.bntx')
    return dict(part=name, font=font, amount_color=tuple(materials[material_slot][40:44]),
                panes={pane.name: pane for pane in _panes(layout)}, art=art,
                combined=bytes(blob[combined_start:combined_start + combined_size]))
