"""Expose the evaluated indoor probe roster before the original probe command setup."""

import argparse
from pathlib import Path
import re

from ..reference_capture.overlay import in_function, insert, verify_inputs


PINS = {
    0x1522590: 0xf940051a,  # Resolve evaluated manager at owner->manager_link->manager.
    0x15225b0: 0xb9468678,  # Original probe pyramid count, immediately before setup.
    0x628568: 0x91009000,   # Enabled and diffuse-only parameter getter.
    0x5ffa88: 0x91009000,   # Direction getter.
    0x60cba4: 0x91009000,   # Roughness getter.
    0x648840: 0x91009000,   # RGB getter.
}


def verify(game):
    analysis = game / 'analysis/main.bin'
    verify_inputs(game / 'exefs/main', analysis)
    with analysis.open('rb') as source:
        for address, opcode in PINS.items():
            source.seek(address)
            if int.from_bytes(source.read(4), 'little') != opcode:
                raise ValueError(f'Unexpected probe illuminance instruction at {address:#x}')
            if address < 0x1000000 and int.from_bytes(source.read(4), 'little') != 0xd65f03c0:
                raise ValueError(f'Unexpected probe illuminance getter at {address:#x}')


def generate(game, source, output):
    verify(game)
    source, output = source.resolve(), output.resolve()
    if output.exists():
        raise ValueError('Use a new room probe source overlay file')

    def rebase(match):
        original_header = (source.parent / match[1]).resolve()
        return f'#include "{original_header.as_posix()}"' if original_header.is_file() else match[0]

    text = re.sub(r'^#include "([^"\n]+)"', rebase, source.read_text(encoding='utf-8'), flags=re.MULTILINE)
    if 'native_scene::observe_room_probe_illuminance(' in text:
        raise ValueError('The source overlay already observes room illuminance')
    text = in_function(text, '015224B0', lambda body: insert(body, 'ldr w24, [x19, #0x684]',
        '    native_scene::observe_room_probe_illuminance(NXB, x19, x26);', after=True))
    header = Path(__file__).with_name('room_probe_illuminance_guest.h').as_posix()
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_text(f'#include "{header}"\n' + text, encoding='utf-8')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for path in ('game', 'source', 'output'):
        parser.add_argument(f'--{path}', required=True, type=Path)
    options = parser.parse_args()
    try:
        generate(options.game, options.source, options.output)
    except (OSError, ValueError) as error:
        parser.error(str(error))
