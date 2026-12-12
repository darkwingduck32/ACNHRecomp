"""Add same-frame Eye/Mouth Mix qualification to an existing private face overlay."""
import json
from pathlib import Path
import shutil

from ..reference_capture.overlay import ROOT, in_function, insert, verify_inputs
from .face_binding_probe import SITE


def generate(exefs, analysis, generated, output, *, live=False, normal=False):
    output = output.resolve()
    if not output.is_relative_to(ROOT / 'private'):
        raise ValueError('face Mix probe requires a private overlay')
    verify_inputs(exefs, analysis)
    with analysis.open('rb') as stream:
        stream.seek(SITE)
        if int.from_bytes(stream.read(4), 'little') != 0xF83C6988:
            raise ValueError('unexpected face Mix bind instruction')
    mapping_file = output / 'mapping.json'
    mapping = json.loads(mapping_file.read_text(encoding='utf-8'))
    capture = output / 'native_player_capture.h'
    header = capture.read_text(encoding='utf-8')
    if 'native_face_mix_probe.h' in header:
        raise ValueError('face Mix probe is already installed')
    if not (output / 'native_face_binding_probe.h').is_file():
        raise ValueError('face Mix probe requires the albedo binding probe')
    header = insert(header, '#include "native_capture.h"', '#include "native_face_mix_probe.h"', after=True)
    header = insert(header, 'publish_cheek(leaf, component);',
                    '            native_face_mix_probe::publish(leaf);', after=True)
    file = 'code_467.cpp'
    source = Path(mapping[file]) if file in mapping else generated / file
    flag = ',true' if live else ''
    hook = f'    native_face_mix_probe::observe(x21,x22,x0,uint32_t(x23){flag});'
    includes = '#include "native_face_mix_probe.h"\n'
    if normal:
        hook += '\n    native_face_normal_probe::observe(x21,x22,x0,uint32_t(x23));'
        includes += '#include "native_face_normal_probe.h"\n'
        shutil.copyfile(Path(__file__).with_name('native_face_normal_probe.h'), output / 'native_face_normal_probe.h')
    text = in_function(source.read_text(encoding='utf-8'), '01564990', lambda body: insert(
        body, '// str x8, [x12, x28]', hook, after=True))
    destination = output / file
    destination.write_text(includes + text, encoding='utf-8')
    capture.write_text(header, encoding='utf-8')
    shutil.copyfile(Path(__file__).with_name('native_face_mix_probe.h'), output / 'native_face_mix_probe.h')
    mapping[file] = str(destination)
    mapping_file.write_text(json.dumps(mapping, indent=2), encoding='utf-8')
