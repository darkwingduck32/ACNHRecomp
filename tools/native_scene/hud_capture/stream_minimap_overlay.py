"""Enable live minimap rendering on a composed exclusive player with the field grid."""
from argparse import ArgumentParser
import json
import re
import shutil
from pathlib import Path

from ..reference_capture.overlay import ROOT, in_function, insert, verify_inputs
from ..tree_capture.overlay import check_words
from ..terminal_cut.overlay import rebase_includes
from . import minimap_overlay


def install(source, game, generated):
    source = source.resolve()
    if not source.is_relative_to(ROOT / 'private'):
        raise ValueError('use a private exclusive player overlay')
    adapters = sorted(path.parent for path in source.glob('*/live_capture.h')
                      if (path.parent / 'field_grid.h').is_file() and (path.parent / 'streamed_minimap.h').is_file())
    if len(adapters) != 1:
        raise ValueError('the player must contain one composed live field grid')
    adapter, = adapters
    mapping_path = source / 'mapping.json'
    mapping = json.loads(mapping_path.read_text(encoding='utf-8'))
    analysis = game / 'analysis/main.bin'
    verify_inputs(game / 'exefs/main', analysis)
    check_words(analysis, ((address, word) for _, _, address, word, _, _ in minimap_overlay.SITES))
    for name in ('code_054.cpp', 'code_1008.cpp'):
        original = Path(mapping.get(name, generated / name))
        text = rebase_includes(original.read_text(encoding='utf-8-sig'), original.parent)
        for _, function, _, _, marker, call in (site for site in minimap_overlay.SITES if site[0] == name):
            text = in_function(text, function, lambda body: body if call in body else
                               insert(body, marker, '    ' + call, after=True))
        text = re.sub(r'^#include "[^"\n]*native_minimap_capture\.h"\n', '', text, flags=re.M)
        text = text.replace('#define NX_COMPILED_NATIVE_LIVE_MINIMAP\n', '', 1)
        target = source / name
        target.write_text('#define NX_COMPILED_NATIVE_LIVE_MINIMAP\n#include "native_minimap_capture.h"\n' + text,
                          encoding='utf-8')
        mapping[name] = str(target)
    mapping_path.write_text(json.dumps(mapping, indent=2)+'\n', encoding='utf-8')
    for header in ('native_minimap_capture.h', 'native_minimap_live.h', 'native_full_map.h'):
        shutil.copyfile(Path(__file__).with_name(header), source / header)
    structure_header = Path(__file__).resolve().parents[1] / 'minimap_infrastructure.h'
    shutil.copyfile(structure_header, source / structure_header.name)
    solved_source = Path(mapping['code_054.cpp']).read_text(encoding='utf-8')
    include_dirs = {Path(header).parent for header in re.findall(r'#include "([^"\n]+)"', solved_source)
                    if Path(header).is_absolute()}
    observed = [folder for folder in sorted(include_dirs)
                if (folder / 'native_capture.h').is_file() and (folder / 'live_window.h').is_file()]
    if len(observed) != 1:
        raise ValueError('expected one capture header scope in the solved-layout producer')
    hook_root, = observed
    replacements = {
        'native_capture.h': hook_root / 'native_capture.h',
        'live_window.h': hook_root / 'live_window.h',
        'native_minimap_live.h': source / 'native_minimap_live.h',
    }
    for name in ('native_minimap_capture.h', 'native_minimap_live.h', 'native_full_map.h'):
        header = source / name
        text = header.read_text(encoding='utf-8')
        for include, target in replacements.items():
            text = text.replace(f'#include "{include}"', f'#include "{target.as_posix()}"')
        header.write_text(text, encoding='utf-8')
    # Exclusive publishers and the guest evaluator may use different copies of
    # the capture headers. Match the include scope already present in each TU.
    shutil.copyfile(Path(__file__).with_name('native_minimap_live.h'), adapter / 'native_minimap_live.h')
    if adapter != source:
        shutil.copyfile(Path(__file__).with_name('native_full_map.h'), adapter / 'native_full_map.h')
        shutil.copyfile(structure_header, adapter / structure_header.name)
    publisher = adapter / 'live_capture.h'
    text = publisher.read_text(encoding='utf-8')
    if 'live_minimap_catalog.h' not in text:
        raise ValueError('the player scene publisher must support live minimap sprites')
    text = re.sub(r'#include "[^"\n]*native_minimap_live\.h"', '#include "native_minimap_live.h"', text)
    text = text.replace('#define NX_COMPILED_NATIVE_LIVE_MINIMAP 1\n', '', 1)
    publisher.write_text('#define NX_COMPILED_NATIVE_LIVE_MINIMAP 1\n' + text, encoding='utf-8')
    (adapter / 'live_minimap_catalog.h').write_text(
        '#pragma once\nnamespace native_minimap {\n'
        'inline bool append(std::string_view, bool, unsigned, std::vector<NativeSceneLiveSprite>&) { return false; }\n'
        '}\n', encoding='ascii')
    rebuild_path = source / 'rebuild.json'
    rebuild = set(json.loads(rebuild_path.read_text(encoding='utf-8')))
    rebuild.update(('code_054.cpp', 'code_1008.cpp', 'code_446.cpp', 'code_1245.cpp'))
    rebuild_path.write_text(json.dumps(sorted(rebuild), indent=2)+'\n', encoding='utf-8')


if __name__ == '__main__':
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('--game', type=Path, default=ROOT / 'private/game')
    parser.add_argument('--generated', type=Path, default=ROOT / 'private/handoff-camera/gen/main')
    args = parser.parse_args()
    install(args.source, args.game.resolve(), args.generated.resolve())
