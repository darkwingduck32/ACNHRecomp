"""Observe evaluated dialogue, Pockets, and DIY Recipes panes before frame publication."""
import json
from pathlib import Path
import shutil

from ..reference_capture.overlay import in_function, insert, verify_inputs


def install(exefs, analysis, generated, output, catalog):
    verify_inputs(exefs, analysis)
    with analysis.open('rb') as stream:
        for address, expected in ((0x27D6E8, 0x39017268), (0x3363A4C, 0xD10343FF), (0x3363B8C, 0x2A1503E0)):
            stream.seek(address)
            if int.from_bytes(stream.read(4), 'little') != expected:
                raise ValueError(f'Unexpected menu instruction at {address:#x}')
    mapping_file = output / 'mapping.json'
    mapping = json.loads(mapping_file.read_text(encoding='utf-8'))
    unit = 'code_054.cpp'
    source = Path(mapping.get(unit, generated / unit)).read_text(encoding='utf-8-sig')
    text = in_function(source, '0027D4C0', solved_observers)
    dest = output / unit
    dest.write_text('#include "native_dialogue_choices.h"\n#include "native_pockets.h"\n'
                    '#include "native_diy_recipes.h"\n' + text, encoding='utf-8')
    for header in ('native_dialogue.h', 'native_dialogue_choices.h', 'native_pockets.h', 'pocket_atlas_layout.h',
                   'native_diy_recipes.h', 'diy_recipe_atlas.h', 'native_menu_art.h', 'menu_icon_key.h'):
        shutil.copyfile(Path(__file__).with_name(header), output / header)
    shutil.copyfile(catalog / 'live_dialogue_catalog.h', output / 'live_dialogue_catalog.h')
    mapping[unit] = str(dest)
    unit = 'code_1122.cpp'
    source = Path(mapping.get(unit, generated / unit)).read_text(encoding='utf-8-sig')
    source = in_function(source, '03363A4C', menu_texture_hook)
    dest = output / unit
    dest.write_text('#include "native_menu_art.h"\n' + source, encoding='utf-8')
    mapping[unit] = str(dest)
    mapping_file.write_text(json.dumps(mapping, indent=2), encoding='utf-8')


def solved_observers(body):
    body = insert(body, '// strb w8, [x19, #0x5c]',
                  '    {\n'
                  '        native_dialogue::SolvedPaneReads solved_pane_reads(x19);\n'
                  '        native_dialogue::observe(x19, NXB);\n'
                  '        native_dialogue_choices::observe(x19, NXB);\n'
                  '        native_pockets::observe(x19, NXB);\n'
                  '        native_diy_recipes::observe(x19);', after=True)
    # Other HUD installers may already have placed observations at the same store.
    return insert(body, 'L_27D6EC:;', '    }')


def menu_texture_hook(body):
    entry = "    x31 = uint64_t(uint64_t(x31) - uint64_t(0xd0ull)); // sub sp, sp, #0xd0"
    result = "    x0 = uint32_t(uint32_t(x21)); // mov w0, w21"
    body = insert(body, entry, "    const uint64_t texture_request = x0, texture_info = x2;")
    return insert(body, result, "    native_menu_art::observe_assignment(texture_request, texture_info, x0 != 0);", after=True)
