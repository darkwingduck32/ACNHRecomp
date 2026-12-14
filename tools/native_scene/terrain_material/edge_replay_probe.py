"""Stage a single private stock Base_0 edge-input replay witness."""
from argparse import ArgumentParser
import json
from pathlib import Path
import shutil

from ..reference_capture import overlay as reference
from . import overlay as grass

HERE = Path(__file__).resolve().parent


def generate(stock_comparison, output):
    stock_comparison, output = stock_comparison.resolve(), output.resolve()
    private = reference.ROOT / 'private'
    if output.exists() or not all(path.is_relative_to(private) for path in (stock_comparison, output)):
        raise ValueError('select a new private stock edge overlay')
    mapping = json.loads((stock_comparison/'mapping.json').read_text(encoding='utf-8'))
    source = Path(mapping['nvn_replay.cpp']).resolve(strict=True)
    text = grass.copied_source(source, output)
    text = reference.insert(text, '#include "platform.h"', '#include "grass_edge_replay.h"', after=True)
    text = reference.insert(text, 'grass_observe::stock_reference(c, list);',
                            '                    native_grass_edge_replay::stock(c, list, *l);', after=True)
    output.mkdir(parents=True)
    destination = output/'nvn_replay.cpp'
    destination.write_text(text, encoding='utf-8')
    shutil.copyfile(HERE/'grass_edge_replay.h', output/'grass_edge_replay.h')
    mapping['nvn_replay.cpp'] = str(destination)
    (output/'mapping.json').write_text(json.dumps(mapping, indent=2)+'\n', encoding='utf-8')


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('--stock-comparison', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    generate(args.stock_comparison, args.output)


if __name__ == '__main__':
    main()
