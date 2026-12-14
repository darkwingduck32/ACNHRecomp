"""Add the pre-encoding outdoor Drum manager read to a private reference overlay."""
from argparse import ArgumentParser
import json
from pathlib import Path
import shutil

from .overlay import HERE, ROOT, insert, verify_inputs


SOURCE = 'code_1245.cpp'
PINS = {
    0x7A882C: 0xD63F0100,  # Outdoor bent-camera caller.
    0x146A724: 0xF9403D09,  # Reads the Drum manager from the same service slot.
    0x386D42C: 0xD63F0100,  # Outdoor terrain pass caller.
}


def add_observation(text):
    return '#include "native_drum_capture.h"\n' + insert(
        text, 'native_capture::Pass native_pass(c,NXB);',
        '    native_capture::observe_drum(c,NXB);', after=True)


def generate(exefs, analysis, overlay):
    if not overlay.resolve().is_relative_to(ROOT / 'private'):
        raise ValueError('Drum capture requires a private reference overlay')
    verify_inputs(exefs, analysis)
    with analysis.open('rb') as stream:
        for address, expected in PINS.items():
            stream.seek(address)
            if int.from_bytes(stream.read(4), 'little') != expected:
                raise ValueError(f'Unexpected Drum capture instruction at {address:#x}')
    mapping_file = overlay / 'mapping.json'
    mapping = json.loads(mapping_file.read_text(encoding='utf-8'))
    source = Path(mapping[SOURCE])
    text = source.read_text(encoding='utf-8')
    if 'native_drum_capture.h' in text:
        raise ValueError('Drum capture already installed')
    result = add_observation(text)
    shutil.copyfile(HERE / 'native_drum_capture.h', overlay / 'native_drum_capture.h')
    output = overlay / SOURCE
    output.write_text(result, encoding='utf-8')
    mapping[SOURCE] = str(output.resolve())
    mapping_file.write_text(json.dumps(mapping, indent=2) + '\n', encoding='utf-8')


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('--exefs-main', required=True, type=Path)
    parser.add_argument('--analysis-main', required=True, type=Path)
    parser.add_argument('--terrain-overlay', required=True, type=Path)
    args = parser.parse_args()
    try:
        generate(args.exefs_main, args.analysis_main, args.terrain_overlay)
    except (OSError, ValueError) as error:
        parser.error(str(error))


if __name__ == '__main__':
    main()
