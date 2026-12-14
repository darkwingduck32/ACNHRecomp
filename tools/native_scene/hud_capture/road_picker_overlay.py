"""Observe evaluated picker and reaction menu panes in the private scene build."""
import json
from pathlib import Path
import shutil

from ..reference_capture.overlay import in_function, insert, verify_inputs


def install(exefs, analysis, generated, output, catalog, *, hud_text=False, nook_phone=False,
            reaction_wheel=False, reaction_list=False, critterpedia=False, nook_miles=False):
    verify_inputs(exefs, analysis)
    with analysis.open('rb') as stream:
        stream.seek(0x27D6E8)
        if int.from_bytes(stream.read(4), 'little') != 0x39017268:
            raise ValueError('unexpected Island Designer pane instruction')
        if nook_miles:
            stream.seek(0x3DB422C)
            if int.from_bytes(stream.read(4), 'little') != 0x94053C19:
                raise ValueError('unexpected Passport photo decode call')
            stream.seek(0x31E6688)
            if int.from_bytes(stream.read(4), 'little') != 0x943476AA:
                raise ValueError('unexpected software keyboard HID poll')
        if reaction_wheel:
            for address, instruction in ((0x30D88C0, 0xD10243FF), (0x30D8F80, 0xD10383FF)):
                stream.seek(address)
                if int.from_bytes(stream.read(4), 'little') != instruction:
                    raise ValueError('unexpected reaction wheel assignment instruction')
        if reaction_list:
            for address, instruction in ((0x30D4740, 0xD10403FF), (0x30D4CE4, 0xA9BB7BFD)):
                stream.seek(address)
                if int.from_bytes(stream.read(4), 'little') != instruction:
                    raise ValueError('unexpected reaction list page instruction')
    mapping_file = output / 'mapping.json'
    mapping = json.loads(mapping_file.read_text(encoding='utf-8'))
    unit = 'code_054.cpp'
    source = Path(mapping.get(unit, generated / unit)).read_text(encoding='utf-8-sig')
    if 'native_road_picker.h' in source:
        raise ValueError('Island Designer pane observer is already installed')
    capture = '    native_road_picker::observe(x19);'
    headers = '#include "native_road_picker.h"\n'
    if hud_text:
        headers += '#if __has_include("native_menu_art.h")\n#include "native_tool_ring.h"\n#include "native_home_storage.h"\n#include "native_wardrobe.h"\n#endif\n'
        capture += '\n#if __has_include("native_menu_art.h")\n    native_tool_ring::observe(x19);\n    native_home_storage::observe(x19);\n    native_wardrobe::observe(x19);\n#endif'
    if nook_phone:
        capture += '\n    native_nook_phone::observe(x19, NXB);'
        headers += '#include "native_nook_phone.h"\n'
    if critterpedia:
        capture += '\n    native_critterpedia::observe(x19);'
        headers += '#include "native_critterpedia.h"\n'
    if nook_miles:
        capture += '\n    native_nook_miles::observe(x19);'
        headers += '#include "native_nook_miles.h"\n#include "native_passport.h"\n'
        capture += '\n    native_passport::observe(x19);'
    if reaction_wheel:
        capture += '\n    native_reaction_wheel::observe(x19);'
        headers += '#include "native_reaction_wheel.h"\n'
    if reaction_list:
        capture += '\n    native_reaction_list::observe(x19);'
        headers += '#include "native_reaction_list.h"\n'
    scope = 'native_dialogue::SolvedPaneReads solved_pane_reads(x19);'
    marker = scope if scope in source else '// strb w8, [x19, #0x5c]'
    source = in_function(source, '0027D4C0', lambda body: insert(body, marker, capture, after=True))
    dest = output / unit
    dest.write_text(headers + source, encoding='utf-8')
    for header in ('native_road_picker.h', 'road_picker_atlas_layout.h'):
        shutil.copyfile(Path(__file__).with_name(header), output / header)
    shutil.copyfile(catalog / 'live_road_picker_catalog.h', output / 'live_road_picker_catalog.h')
    if hud_text:
        shutil.copyfile(Path(__file__).with_name('native_dialogue.h'), output / 'native_dialogue.h')
        shutil.copyfile(catalog / 'live_dialogue_catalog.h', output / 'live_dialogue_catalog.h')
        for header in ('native_tool_ring.h', 'tool_ring_atlas.h', 'native_home_storage.h', 'home_storage_atlas.h', 'native_wardrobe.h', 'wardrobe_atlas.h', 'layout_atlas.h'):
            shutil.copyfile(Path(__file__).with_name(header), output / header)
    if nook_phone:
        for header in ('native_nook_phone.h', 'phone_atlas_layout.h', 'native_camera_guide.h',
                       'camera_guide_atlas.h', 'camera_filter_atlas.h', 'layout_atlas.h'):
            shutil.copyfile(Path(__file__).with_name(header), output / header)
        if (catalog / 'live-nook-phone-atlas-slot.txt').is_file():
            shutil.copyfile(catalog / 'live_nook_phone_catalog.h', output / 'live_nook_phone_catalog.h')
        else:
            (output / 'live_nook_phone_catalog.h').unlink(missing_ok=True)
    if critterpedia:
        for header in ('native_critterpedia.h', 'critterpedia_atlas.h'):
            shutil.copyfile(Path(__file__).with_name(header), output / header)
    if nook_miles:
        for header in ('native_nook_miles.h', 'nook_miles_atlas.h', 'native_passport.h',
                       'native_passport_title.h', 'passport_atlas.h',
                       'software_keyboard_atlas.h'):
            shutil.copyfile(Path(__file__).with_name(header), output / header)
        keyboard = Path(__file__).with_name('native_software_keyboard.h')
        bridge = keyboard.parent.parent / 'viewer_keyboard.h'
        (output / keyboard.name).write_text(keyboard.read_text(encoding='utf-8').replace(
            '../viewer_keyboard.h', bridge.as_posix()), encoding='utf-8')
        photo = Path(__file__).with_name('passport_photo_channel.h')
        channel = photo.parent.parent / 'windows_channel.h'
        (output / photo.name).write_text(photo.read_text(encoding='utf-8').replace(
            '../windows_channel.h', channel.as_posix()), encoding='utf-8')
    if critterpedia or nook_miles:
        shutil.copyfile(Path(__file__).with_name('layout_atlas.h'), output / 'layout_atlas.h')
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
    if reaction_list:
        for header in ('native_reaction_list.h', 'reaction_list_atlas_layout.h'):
            shutil.copyfile(Path(__file__).with_name(header), output / header)
        shutil.copyfile(catalog / 'live_reaction_list_catalog.h', output / 'live_reaction_list_catalog.h')
        unit = 'code_1066.cpp'
        source = Path(mapping.get(unit, generated / unit)).read_text(encoding='utf-8-sig')
        for address, instruction in (('030D4740', '// sub sp, sp, #0x100'),
                                     ('030D4CE4', '// stp x29, x30, [sp, #-0x50]!')):
            source = in_function(source, address, lambda body: insert(
                body, instruction, '    native_reaction_list::observe_page(x0);'))
        dest = output / unit
        dest.write_text('#include "native_reaction_list.h"\n' + source, encoding='utf-8')
        mapping[unit] = str(dest)
    mapping_file.write_text(json.dumps(mapping, indent=2), encoding='utf-8')
