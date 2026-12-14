"""Observe evaluated UI text, choices and Pockets state before frame publication."""
import json
from pathlib import Path
import shutil

from ..reference_capture.overlay import in_function, insert, verify_inputs
from ..tree_capture.overlay import check_words


def install(exefs, analysis, generated, output, catalog):
    verify_inputs(exefs, analysis)
    check_words(analysis, ((0x27D6E8, 0x39017268),))
    mapping_file = output / 'mapping.json'
    mapping = json.loads(mapping_file.read_text(encoding='utf-8'))
    unit = 'code_054.cpp'
    source = Path(mapping.get(unit, generated / unit)).read_text(encoding='utf-8-sig')
    text = in_function(source, '0027D4C0', lambda body: insert(
        body, '// strb w8, [x19, #0x5c]',
        '    native_dialogue::observe(x19, NXB);\n'
        '    native_dialogue_choices::observe(x19, NXB);\n'
        '    native_pockets::observe(x19, NXB);', after=True))
    dest = output / unit
    dest.write_text('#include "native_dialogue_choices.h"\n#include "native_pockets.h"\n' + text, encoding='utf-8')
    for header in ('native_dialogue.h', 'native_dialogue_choices.h', 'native_pockets.h', 'pocket_atlas_layout.h'):
        shutil.copyfile(Path(__file__).with_name(header), output / header)
    shutil.copyfile(catalog / 'live_dialogue_catalog.h', output / 'live_dialogue_catalog.h')
    mapping[unit] = str(dest)
    mapping_file.write_text(json.dumps(mapping, indent=2), encoding='utf-8')
