"""Build a read-only stock draw witness for the mature oak color lookup."""
from argparse import ArgumentParser
from hashlib import sha256
import json
from pathlib import Path
import shutil

from ..reference_capture.overlay import ROOT, insert, verify_inputs


PRIVATE = ROOT / 'private'
HERE = Path(__file__).resolve().parent
DRAW_SHA256 = 'e5a8c724d82fd589e863e1e5168cf029ce6e7542409fbddce3fd3bb36ffffa1f'
SOURCE = 'nvn_draw.cpp'


def generate(game, runtime, parent, output):
    if not output.is_relative_to(PRIVATE) or output == PRIVATE or output == parent:
        raise ValueError('Use a separate output folder under private/')
    verify_inputs(game / 'exefs/main', game / 'analysis/main.bin')
    mapping = json.loads((parent / 'mapping.json').read_text(encoding='utf-8'))
    if SOURCE in mapping:
        raise ValueError('The parent must use the original stock draw unit')
    if not mapping or any(not Path(path).resolve().is_relative_to(PRIVATE) or not Path(path).is_file()
                          for path in mapping.values()):
        raise ValueError('Expected an existing private reference overlay')
    source = runtime / 'nvn' / SOURCE
    raw = source.read_bytes()
    if sha256(raw).hexdigest() != DRAW_SHA256:
        raise ValueError(f'Pinned stock draw unit differs at {source}')
    text = raw.decode('utf-8').replace('\r\n', '\n')
    text = insert(text, 'void draw_issue(VkCommandBuffer cb,', '#include "oak_color_stock.inc"\n')
    text = insert(text, '    trace_skin(indexed, c, vs, fs);',
                  '    if (indexed && emit) oak_color_reference(t, c, vs, fs);')
    output.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(HERE / 'oak_color_stock.inc', output / 'oak_color_stock.inc')
    (output / SOURCE).write_text(text, encoding='utf-8', newline='\n')
    mapping[SOURCE] = str(output / SOURCE)
    (output / 'mapping.json').write_text(json.dumps(mapping, indent=2) + '\n', encoding='utf-8')


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('--game', default=PRIVATE / 'game', type=Path)
    parser.add_argument('--runtime', default=PRIVATE / 'handoff-camera/staged/runtime/src', type=Path)
    parser.add_argument('--parent', required=True, type=Path)
    parser.add_argument('--output', required=True, type=Path)
    args = parser.parse_args()
    try:
        generate(args.game.resolve(), args.runtime.resolve(), args.parent.resolve(), args.output.resolve())
    except (OSError, ValueError) as error:
        parser.error(str(error))


if __name__ == '__main__':
    main()
