"""Observe evaluated Island Designer picker panes in the private scene build."""
import json
from pathlib import Path
import shutil

from ..reference_capture.overlay import in_function, insert, verify_inputs


def install(exefs, analysis, generated, output, catalog, *, hud_text=False, nook_phone=False, reaction_wheel=False):
    verify_inputs(exefs, analysis)
    with analysis.open('rb') as stream:
        stream.seek(0x27D6E8)
        if int.from_bytes(stream.read(4), 'little') != 0x39017268:
            raise ValueError('unexpected Island Designer pane instruction')
        if reaction_wheel:
            for address, instruction in ((0x30D88C0, 0xD10243FF), (0x30D8F80, 0xD10383FF)):
                stream.seek(address)
                if int.from_bytes(stream.read(4), 'little') != instruction:
                    raise ValueError('unexpected reaction wheel assignment instruction')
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
    if reaction_wheel:
        capture += '\n    native_reaction_wheel::observe(x19);'
        headers += '#include "native_reaction_wheel.h"\n'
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
    if reaction_wheel:
        for header in ('native_reaction_wheel.h', 'reaction_atlas_layout.h'):
            shutil.copyfile(Path(__file__).with_name(header), output / header)
        shutil.copyfile(catalog / 'live_reaction_wheel_catalog.h', output / 'live_reaction_wheel_catalog.h')
        unit = 'code_1067.cpp'
        source = Path(mapping.get(unit, generated / unit)).read_text(encoding='utf-8-sig')
        for address, stack in (('030D88C0', '0x90'), ('030D8F80', '0xe0')):
            source = in_function(source, address, lambda body: insert(
                body, f'// sub sp, sp, #{stack}', '    native_reaction_wheel::observe_assignments(x0);'))
        dest = output / unit
        dest.write_text('#include "native_reaction_wheel.h"\n' + source, encoding='utf-8')
        mapping[unit] = str(dest)
    mapping_file.write_text(json.dumps(mapping, indent=2), encoding='utf-8')
