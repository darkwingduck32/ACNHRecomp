"""Observe evaluated Island Designer picker panes in the private scene build."""
import json
from pathlib import Path
import shutil

from ..reference_capture.overlay import in_function, insert, verify_inputs


def install(exefs, analysis, generated, output, catalog, *, hud_text=False, nook_phone=False):
    verify_inputs(exefs, analysis)
    with analysis.open('rb') as stream:
        stream.seek(0x27D6E8)
        if int.from_bytes(stream.read(4), 'little') != 0x39017268:
            raise ValueError('unexpected Island Designer pane instruction')
    mapping_file = output / 'mapping.json'
    mapping = json.loads(mapping_file.read_text(encoding='utf-8'))
    unit = 'code_054.cpp'
    source = Path(mapping.get(unit, generated / unit)).read_text(encoding='utf-8-sig')
    if 'native_road_picker.h' in source:
        raise ValueError('Island Designer pane observer is already installed')
    capture = '    native_road_picker::observe(x19);'
    headers = '#include "native_road_picker.h"\n'
    if nook_phone:
        capture += '\n    native_nook_phone::observe(x19);'
        headers += '#include "native_nook_phone.h"\n'
    source = in_function(source, '0027D4C0', lambda body: insert(
        body, '// strb w8, [x19, #0x5c]', capture, after=True))
    dest = output / unit
    dest.write_text(headers + source, encoding='utf-8')
    for header in ('native_road_picker.h', 'road_picker_atlas_layout.h'):
        shutil.copyfile(Path(__file__).with_name(header), output / header)
    shutil.copyfile(catalog / 'live_road_picker_catalog.h', output / 'live_road_picker_catalog.h')
    if hud_text:
        shutil.copyfile(Path(__file__).with_name('native_dialogue.h'), output / 'native_dialogue.h')
        shutil.copyfile(catalog / 'live_dialogue_catalog.h', output / 'live_dialogue_catalog.h')
    if nook_phone:
        for header in ('native_nook_phone.h', 'phone_atlas_layout.h'):
            shutil.copyfile(Path(__file__).with_name(header), output / header)
        shutil.copyfile(catalog / 'live_nook_phone_catalog.h', output / 'live_nook_phone_catalog.h')
    mapping[unit] = str(dest)
    mapping_file.write_text(json.dumps(mapping, indent=2), encoding='utf-8')
