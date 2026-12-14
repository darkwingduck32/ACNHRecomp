"""Build a private CPU grass author observation overlay for ACNH 3.0.3."""

from argparse import ArgumentParser
import json
from pathlib import Path
import re
import shutil

from ..reference_capture import overlay as reference


HERE = Path(__file__).resolve().parent
PRIVATE = reference.ROOT / 'private'
PINS = {
    0x1468A74: 0xF9402908,
    0x1468A98: 0xF9402918,
    0x1468C9C: 0xBD067301,
    0x1468CA0: 0xBD066F00,
    0x1468CE4: 0xBD067B01,
    0x1468CE8: 0xBD067700,
    0x1468D24: 0xBD067F00,
    0x1468D2C: 0xBD068300,
    0x1469318: 0xF9402915,
    0x146937C: 0x3D8132A4,
    0x1469388: 0x3D8136A0,
    0x146938C: 0x3D813AA1,
    0x153E0A0: 0xF9402955,
    0x153E274: 0x97D1382A,
    0x153E294: 0x97D1132B,
    0x153E2B4: 0x1E211800,
    0x153E2E0: 0xBD059AA0,
    0x386D42C: 0xD63F0100,
    0x39052E0: 0xD103C3FF,
}


def verify(exefs, analysis):
    reference.verify_inputs(exefs, analysis)
    with analysis.open('rb') as stream:
        for address, expected in PINS.items():
            stream.seek(address)
            if int.from_bytes(stream.read(4), 'little') != expected:
                raise ValueError(f'Unexpected grass author instruction at {address:#x}')


def post_store(text, function, store, statement):
    return reference.in_function(text, function,
                                 lambda body: reference.insert(body, store, statement, after=True))


def author_scroll_and_projection(text):
    text = reference.insert(text, '// str s0, [x24, #0x680]',
                            '    grass_observe::authored<2, 0x1468d2c>(x24, NXB);', after=True)
    return post_store(text, '014692C0', '// str q1, [x21, #0x4e0]',
                      '    grass_observe::authored<3, 0x146938c>(x21, NXB);')


def author_calendar(text):
    return post_store(text, '0153B670', '// str s0, [x21, #0x598]',
                      '    grass_observe::authored<1, 0x153e2e0>(x21, NXB);')


def authored_before_pass(text):
    return reference.insert(text, 'void main_039052E0(nx::CPU& NX_RESTRICT c) {',
                            '    grass_observe::before_pass(c, NXB);', after=True)


def with_header(text, header):
    headers = []
    for line in text.splitlines():
        if line.startswith('#include '):
            headers.append(line)
        elif line.strip() and not line.lstrip().startswith(('#', '//')):
            break
    if not headers:
        raise ValueError('Grass observation unit must include its existing probe headers')
    if any(line == f'#include "{header}"' or line.endswith(f'/{header}"') for line in headers):
        raise ValueError('Grass observation is already installed')
    return reference.insert(text, headers[-1], f'#include "{header}"', after=True)


def copied_source(path, output):
    text = path.read_text(encoding='utf-8')
    if path.parent == output:
        return text
    def rebase(match):
        header = (path.parent / match[1]).resolve()
        return f'#include "{header.as_posix()}"' if header.is_file() else match[0]

    return re.sub(r'^#include "([^"\n]+)"', rebase, text, flags=re.MULTILINE)


def stock_comparison(text):
    text = with_header(text, 'grass_observe.h')
    text = reference.insert(text, '#include "grass_observe.h"', '#include "grass_stock.h"', after=True)
    return reference.insert(text, '                    replay_list(cb, st, *l, depth + 1);',
                            '                    grass_observe::stock_reference(c, list);')


def generate(exefs, analysis, generated, output=None, *, comparison=None, grass_inputs=None):
    if output is None:
        if grass_inputs is None:
            raise ValueError('Supply --output or extend an existing --grass-inputs overlay')
        output = grass_inputs
    output = output.resolve()
    if not output.is_relative_to(PRIVATE) or output in (generated.resolve(), PRIVATE):
        raise ValueError('Use a separate output folder under private/')
    if comparison and (not comparison.resolve().is_relative_to(PRIVATE) or comparison.resolve() == output):
        raise ValueError('Stock comparison must use a separate private terrain bypass overlay')
    if grass_inputs and (comparison or not grass_inputs.resolve().is_relative_to(PRIVATE)):
        raise ValueError('Grass observation input must be an existing private terrain overlay')
    verify(exefs, analysis)
    if comparison is None and grass_inputs is None:
        reference.generate(exefs, analysis, generated, output)
    base = (comparison or grass_inputs or output).resolve()
    input_map = base / 'mapping.json'
    mapping = json.loads(input_map.read_text(encoding='utf-8'))
    if any(not Path(path).resolve().is_relative_to(PRIVATE) or not Path(path).is_file() for path in mapping.values()):
        raise ValueError('The input mapping must refer to existing private sources')
    if 'code_1245.cpp' not in mapping:
        raise ValueError('The input overlay must instrument the outdoor terrain pass')
    transforms = {
        'code_445.cpp': author_scroll_and_projection,
        'code_463.cpp': author_calendar,
        'code_1245.cpp': authored_before_pass,
    }
    if comparison:
        transforms['nvn_replay.cpp'] = stock_comparison

    output.mkdir(parents=True, exist_ok=True)
    header = Path(mapping['code_1245.cpp']).resolve().with_name('native_capture.h')
    if not header.is_file():
        raise ValueError('The outdoor terrain source must have its private capture header')
    edited = {}
    for name, transform in transforms.items():
        source = Path(mapping.get(name, generated / name)).resolve()
        body = copied_source(source, output)
        if name not in mapping:
            body = f'#include "{header.as_posix()}"\n' + body
        edited[name] = transform(body)
        if name != 'nvn_replay.cpp':
            edited[name] = with_header(edited[name], 'grass_observe.h')

    shutil.copyfile(HERE / 'grass_observe.h', output / 'grass_observe.h')
    shutil.copyfile(HERE / 'grass_scene.h', output / 'grass_scene.h')
    if comparison:
        shutil.copyfile(HERE / 'grass_stock.h', output / 'grass_stock.h')
    for name, text in edited.items():
        target = output / name
        target.write_text(text, encoding='utf-8')
        mapping[name] = str(target)
    (output / 'mapping.json').write_text(json.dumps(mapping, indent=2) + '\n', encoding='utf-8')


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('--exefs-main', required=True, type=Path)
    parser.add_argument('--analysis-main', required=True, type=Path)
    parser.add_argument('--generated-main', required=True, type=Path)
    parser.add_argument('--output', type=Path, help='Separate private output folder when supplied')
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument('--stock-comparison', type=Path, help='Optional existing private terrain bypass overlay')
    mode.add_argument('--grass-inputs', type=Path, help='Extend this private terrain overlay, in place by default')
    args = parser.parse_args()
    try:
        generate(args.exefs_main, args.analysis_main, args.generated_main, args.output,
                 comparison=args.stock_comparison, grass_inputs=args.grass_inputs)
    except (OSError, ValueError) as error:
        parser.error(str(error))


if __name__ == '__main__':
    main()
