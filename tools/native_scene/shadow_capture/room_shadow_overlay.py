"""Add the original evaluated room shadow camera to a composed ACNH 3.0.3 producer."""

import argparse
import json
from pathlib import Path
import re

from ..reference_capture.overlay import in_function, insert, verify_inputs


HERE = Path(__file__).resolve().parent
INSTRUCTIONS = {
    0x39AF564: 0x394022C8,  # Select the environment light.
    0x39AF5E0: 0x94007027,  # Set the normalized light direction.
    0x39CC68C: 0x6DB63BEF,  # Enter the camera author.
    0x39CD0EC: 0xAD14C264,  # Write final view and projection words.
    0x39CD0F8: 0x3D80B660,  # Write the final projection row.
    0x39CD0FC: 0x910C43FF,  # Both matrices are ready.
    0x39CE500: 0x97FFF863,  # Active worker calls the camera author.
    0x386D42C: 0xD63F0100,  # Primary scene pass call.
}


def verify(game):
    analysis = game / 'analysis/main.bin'
    verify_inputs(game / 'exefs/main', analysis)
    with analysis.open('rb') as source:
        for address, opcode in INSTRUCTIONS.items():
            source.seek(address)
            if int.from_bytes(source.read(4), 'little') != opcode:
                raise ValueError(f'Unexpected room shadow instruction at {address:#x}')


def original_text(path):
    def rebase(match):
        header = (path.parent / match[1]).resolve()
        return f'#include "{header.as_posix()}"' if header.is_file() else match[0]
    return re.sub(r'^#include "([^"\n]+)"', rebase, path.read_text(encoding='utf-8'), flags=re.MULTILINE)


def light(text):
    return insert(text, 'x30 = NXB + 0x39af5e4ull;', '    native_scene::room_shadow_guest::light(x1, x22);')


def camera(text):
    def author(body):
        return insert(body, 'L_39CD0FC:;', '    native_scene::room_shadow_guest::camera('
                      'x19, nx::ld<uint64_t>(x29 + 8) - NXB);', after=True)
    return in_function(text, '039CC68C', author)


def primary(text):
    # The composed room capture sees the opt-in macro and type before FramePublication is declared.
    if text.count('    native_capture::live::FramePublication native_frame(c,NXB);') != 1:
        raise ValueError('Missing composed primary scene publication')
    return text


def generate(base, output, game, generated):
    output = output.resolve()
    if output.exists():
        raise ValueError('Use a new room shadow overlay directory')
    verify(game)
    mapping = json.loads((base / 'mapping.json').read_text(encoding='utf-8'))
    if 'code_1245.cpp' not in mapping:
        raise ValueError('The composed input must already publish the typed scene')
    transforms = {'code_1260.cpp': light, 'code_1262.cpp': camera, 'code_1245.cpp': primary}
    sources = {}
    for name, transform in transforms.items():
        source = original_text(Path(mapping.get(name, generated / name)).resolve())
        if 'NX_COMPILED_NATIVE_ROOM_SHADOW_CAMERA' in source or 'room_shadow_guest::' in source:
            raise ValueError(f'The room shadow camera overlay is already present in {name}')
        sources[name] = transform(source)

    output.mkdir(parents=True)
    header = (HERE / 'room_shadow_guest.h').as_posix()
    for name, source in sources.items():
        destination = output / name
        destination.write_text('#define NX_COMPILED_NATIVE_ROOM_SHADOW_CAMERA\n'
                               f'#include "{header}"\n' + source, encoding='utf-8')
        mapping[name] = str(destination)
    (output / 'mapping.json').write_text(json.dumps(mapping, indent=2) + '\n', encoding='utf-8')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for path in ('base', 'output', 'game', 'generated'):
        parser.add_argument(f'--{path}', type=Path, required=True)
    args = parser.parse_args()
    try:
        generate(args.base, args.output, args.game, args.generated)
    except (OSError, ValueError) as error:
        parser.error(str(error))


if __name__ == '__main__':
    main()
