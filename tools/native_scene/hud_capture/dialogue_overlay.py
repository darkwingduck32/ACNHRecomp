"""Observe evaluated dialogue, Pockets, and DIY Recipes panes before frame publication."""
import json
from pathlib import Path
import shutil

from ..reference_capture.overlay import in_function, insert, verify_inputs
from ..tree_capture.overlay import check_words


def install(exefs, analysis, generated, output, catalog):
    verify_inputs(exefs, analysis)
    check_words(analysis, ((0x27D6E8, 0x39017268), (0x2FC0280, 0x940E8DF3), (0x2FC0284, 0x52802009)))
    mapping_file = output / 'mapping.json'
    mapping = json.loads(mapping_file.read_text(encoding='utf-8'))
    unit = 'code_054.cpp'
    source = Path(mapping.get(unit, generated / unit)).read_text(encoding='utf-8-sig')
    text = in_function(source, '0027D4C0', lambda body: insert(
        body, '// strb w8, [x19, #0x5c]',
        '    native_dialogue::observe(x19, NXB);\n'
        '    native_dialogue_choices::observe(x19, NXB);\n'
        '    native_pockets::observe(x19, NXB);\n'
        '    native_diy_recipes::observe(x19);', after=True))
    dest = output / unit
    dest.write_text('#include "native_dialogue_choices.h"\n#include "native_pockets.h"\n'
                    '#include "native_diy_recipes.h"\n' + text, encoding='utf-8')
    for header in ('native_dialogue.h', 'native_dialogue_choices.h', 'native_pockets.h', 'pocket_atlas_layout.h',
                   'native_diy_recipes.h', 'diy_recipe_atlas.h'):
        shutil.copyfile(Path(__file__).with_name(header), output / header)
    shutil.copyfile(catalog / 'live_dialogue_catalog.h', output / 'live_dialogue_catalog.h')
    mapping[unit] = str(dest)
    unit = 'code_1043.cpp'
    source = Path(mapping.get(unit, generated / unit)).read_text(encoding='utf-8-sig')
    source = in_function(source, '02FC0248', recipe_texture_hook)
    dest = output / unit
    dest.write_text('#include "native_diy_recipes.h"\n' + source, encoding='utf-8')
    mapping[unit] = str(dest)
    mapping_file.write_text(json.dumps(mapping, indent=2), encoding='utf-8')


def recipe_texture_hook(body):
    before = "    x20 = uint32_t(uint32_t(x3)); // mov w20, w3"
    after = "    x9 = uint32_t(0x100ull); // mov w9, #0x100"
    body = insert(body, before, "    const uint64_t diy_request = x0, diy_texture = x2;", after=True)
    return insert(body, after, "    native_diy_recipes::observe_thumbnail_assignment(diy_request, diy_texture, (x0 & 1) != 0);")
