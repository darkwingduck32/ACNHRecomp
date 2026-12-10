"""Compose a bounded resident iris-preset witness on a private overlay."""
import json
from pathlib import Path
import shutil

from ..reference_capture.overlay import ROOT, insert, verify_inputs


SITES = {
    'code_747.cpp': ((0x223B324, 'invalidate(x22)'), (0x223D338, 'invalidate(x21)')),
    'code_748.cpp': ((0x22470C4, 'remember(x19,x3,NXB)'),),
    'code_749.cpp': ((0x224BA5C, 'invalidate(x22)'), (0x224BBEC, 'invalidate(x22)')),
}


def generate(exefs, analysis, generated, output, *, live=False):
    output = output.resolve()
    if not output.is_relative_to(ROOT / 'private'):
        raise ValueError('iris probe requires a private overlay')
    verify_inputs(exefs, analysis)
    with analysis.open('rb') as stream:
        for sites in SITES.values():
            for site, _ in sites:
                stream.seek(site)
                if int.from_bytes(stream.read(4), 'little') != 0xD63F0100:
                    raise ValueError(f'unexpected iris assignment call at {site:#x}')
    mapping_file = output / 'mapping.json'
    mapping = json.loads(mapping_file.read_text(encoding='utf-8'))
    shared_header = output / 'native_player_capture.h'
    header = shared_header.read_text(encoding='utf-8')
    if 'native_iris_probe.h' in header:
        raise ValueError('iris observation is already installed')
    header = insert(header, '#include "native_capture.h"', '#include "native_iris_probe.h"', after=True)
    header = insert(header, 'publish_cheek(leaf, component);',
                    '            native_iris_probe::publish(leaf, component);', after=True)
    patches = {}
    for file, sites in SITES.items():
        source = Path(mapping[file]) if file in mapping else generated / file
        text = source.read_text(encoding='utf-8')
        for site, call in sites:
            if live:
                call = call[:-1] + ',true)'
            text = insert(text, f'x30 = NXB + {site + 4:#x}ull;',
                          f'    native_iris_probe::{call};')
        patches[file] = '#include "native_iris_probe.h"\n' + text
    for file, text in patches.items():
        path = output / file
        path.write_text(text, encoding='utf-8')
        mapping[file] = str(path)
    shared_header.write_text(header, encoding='utf-8')
    shutil.copyfile(Path(__file__).with_name('native_iris_probe.h'), output / 'native_iris_probe.h')
    mapping_file.write_text(json.dumps(mapping, indent=2), encoding='utf-8')
