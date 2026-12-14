"""Stage a read-only 3.0.3 directional-shadow observer on a composed private overlay."""
import argparse
from hashlib import sha256
import json
from pathlib import Path
import shutil

from ..reference_capture import overlay as reference
from ..terrain_material.overlay import copied_source


HERE = Path(__file__).resolve().parent
PRIVATE = HERE.parents[2] / 'private'
LIGHT_SITE = 0x39AF5E0
CAMERA_SITE = 0x39CD0FC
OPCODES = {
    0x39AF564: 0x394022C8,  # Select the environment light index.
    0x39AF580: 0xBD400100,  # Read the direction table element.
    LIGHT_SITE: 0x94007027,
    0x39CB7F4: 0x97F86390,  # First directional LookAt.
    0x39CB9C4: 0x97F8631C,  # Refine the light-facing basis.
    0x39CC68C: 0x6DB63BEF,  # Camera bank author entry.
    0x39CD0EC: 0xAD14C264,  # Store final view row and projection row.
    0x39CD0F8: 0x3D80B660,  # Store final projection row.
    CAMERA_SITE: 0x910C43FF,  # Both camera banks are complete.
    0x39CE500: 0x97FFF863,  # Active worker calls the camera bank author.
    0x39CE504: 0xAD551263,  # Active worker consumes the generated projection.
}
SOURCE_DIGESTS = {
    'code_1260.cpp': '26a2934bbc9a76ec743cab77a45a011a4485afdd6d63bbf75b6879e98ddaa223',
    'code_1262.cpp': 'f304d1ae99c9893f65cf4ce2f6203665f3de1f3be1946fa5047f022de4914c79',
    'nvn_draw.cpp': 'e5a8c724d82fd589e863e1e5168cf029ce6e7542409fbddce3fd3bb36ffffa1f',
}
TYPED_OPCODES = {
    0x146AC2C: 0xF90007E8,  # Save the reserved dense node.
    0x146AF20: 0x3940056A,  # Load the original game-owned selector-9 admission byte.
    0x146AF28: 0xB9001909,  # Publish its bit into node + 0x18.
    0x146AF78: 0x3900B128,  # Publish the optional secondary gate byte.
    0x146B030: 0xF85F03AA,  # Node complete and not yet linked into the consumer list.
    0x146B1C0: 0xB9401A69,  # Consumer mask source.
    0x146B1C4: 0x6A08013F,
    0x146B1D8: 0x3940B268,  # Consumer secondary gate source.
}
TYPED_DIGESTS = {
    'code_446.cpp': 'fd3ff95b4df5f77b9064cc8411933d8887d875dc5fdbd3b36da4767485beafc8',
    'code_1245.cpp': '196cd49dc905ae536139f89a652dfc0f7ced204207e17aba4ffcb38b00e5ae25',
}


def verify_game(game, *, typed=False):
    nso, analysis = game / 'exefs/main', game / 'analysis/main.bin'
    reference.verify_inputs(nso, analysis)
    with analysis.open('rb') as source:
        for offset, opcode in (OPCODES | (TYPED_OPCODES if typed else {})).items():
            source.seek(offset)
            if int.from_bytes(source.read(4), 'little') != opcode:
                raise ValueError(f'unexpected 3.0.3 directional-shadow instruction at {offset:#x}')


def guest_light(text):
    return reference.insert(text, 'x30 = NXB + 0x39af5e4ull;',
                            '    native_shadow::light(x0, x1, x23, x22, 0x39af5e0);')


def guest_camera(text):
    def function(body):
        return reference.insert(body, 'L_39CD0FC:;',
                                '    native_shadow::camera(x19, nx::ld<uint64_t>(x29 + 8) - NXB, NXB);', after=True)

    return reference.in_function(text, '039CC68C', function)


def stock_draw(text):
    text = reference.insert(text, 'void begin_rendering(VkCommandBuffer cb, const Targets& t) {',
                            '#include "shadow_stock.inc"\n')
    text = reference.insert(text, 'if ((*t_bail)) return;  // a worker gave up on a target: no pass',
                            '    observe_shadow_begin(t, dimg, depth, extent, cleared, fresh);', after=True)
    text = reference.insert(text, '    (*g_pass_ends)[reason & 7]++, trace_pass("end: reason", (*g_pass), uint32_t(reason), 0);',
                            '    observe_shadow_end(*g_pass);', after=True)
    return reference.insert(text, '    trace_skin(indexed, c, vs, fs);',
                            '    if (emit) observe_shadow_draw(t, indexed, c, vs, fs, vp, sc);')


def typed_enqueue(text):
    start = 'void main_0146AB80(nx::CPU& NX_RESTRICT c) {'
    text = reference.insert(text, start, '    uint64_t native_shadow_source = 0;', after=True)

    def function(body):
        body = reference.insert(body, 'nx_hook(c, NXB + 0x146ac2cull)',
                                '    native_shadow_source = native_shadow::typed::source_frame();')
        return reference.insert(body, 'L_146B030:;', '''
    if (native_shadow_source) {
        const auto model = nx::ld<uint64_t>(x29 - 0x18);
        const auto resource = native_capture::live::pointer_at(model, 0x18);
        if (native_capture::live::is_base_ground(model, resource))
            native_shadow::typed::enrolled(native_shadow_source, x22, nx::ld<uint64_t>(x31 + 0x20),
                nx::ld<uint64_t>(x31 + 0x18), nx::ld<uint64_t>(x29 - 8), nx::ld<uint64_t>(x31 + 0x10));
    }''', after=True)

    return reference.in_function(text, '0146AB80', function)


def typed_publication(text):
    return reference.insert(text, '    native_capture::Pass native_pass(c,NXB);', '''
    if (native_shadow::typed::source_frame() && c.x[30] == NXB + 0x386d430 && c.x[2] == 0) {
        const auto shadow_deformation = native_capture::live::read_deformation(NXB);
        native_shadow::typed::seal(c, NXB, shadow_deformation ? shadow_deformation->wave : nullptr,
                                  shadow_deformation ? shadow_deformation->drum : nullptr);
    }''')


def generate(base, output, *, game, generated, runtime, typed=False):
    output = output.resolve()
    if not output.is_relative_to(PRIVATE) or output == PRIVATE or output.exists():
        raise ValueError('use a new output directory below private/')
    verify_game(game, typed=typed)
    mapping = json.loads((base / 'mapping.json').read_text(encoding='utf-8'))
    if not all(Path(path).resolve().is_relative_to(PRIVATE) and Path(path).is_file() for path in mapping.values()):
        raise ValueError('composed mapping entries must name existing private files')
    if 'code_1245.cpp' not in mapping:
        raise ValueError('the composed input must include the raw capture sink')
    capture_header = Path(mapping['code_1245.cpp']).with_name('native_capture.h')
    drum_header = capture_header.with_name('native_drum_capture.h')
    if not capture_header.is_file() or not drum_header.is_file():
        raise ValueError('the composed input has no existing capture or Drum author header')
    transforms = {
        'code_1260.cpp': (generated / 'code_1260.cpp', guest_light),
        'code_1262.cpp': (generated / 'code_1262.cpp', guest_camera),
        'nvn_draw.cpp': (runtime / 'nvn/nvn_draw.cpp', stock_draw),
    }
    if typed:
        if not TYPED_DIGESTS.keys() <= mapping.keys():
            raise ValueError('the composed input lacks the live terrain enqueue or publication')
        transforms.update({'code_446.cpp': (None, typed_enqueue), 'code_1245.cpp': (None, typed_publication)})
    edited = {}
    for name, (default, change) in transforms.items():
        path = Path(mapping.get(name, default)).resolve()
        if sha256(path.read_bytes()).hexdigest() != (SOURCE_DIGESTS | TYPED_DIGESTS)[name]:
            raise ValueError(f'unrecognized shadow observer source {path}')
        includes = f'#include "{drum_header.resolve().as_posix()}"\n'
        if typed:
            includes += '#define NX_SHADOW_TYPED_FEED\n#include "shadow_feed.h"\n'
        if name in SOURCE_DIGESTS:
            includes += '#include "shadow_author.h"\n'
        edited[name] = includes + change(copied_source(path, output))

    output.mkdir(parents=True)
    for name in ('shadow_author.h', 'shadow_stock.inc', 'shadow_feed.h'):
        shutil.copyfile(HERE / name, output / name)
    for name, text in edited.items():
        target = output / name
        target.write_text(text, encoding='utf-8')
        mapping[name] = str(target)
    (output / 'mapping.json').write_text(json.dumps(mapping, indent=2) + '\n', encoding='utf-8')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--base', required=True, type=Path)
    parser.add_argument('--output', required=True, type=Path)
    parser.add_argument('--game', type=Path, default=PRIVATE / 'game')
    parser.add_argument('--generated', type=Path, default=PRIVATE / 'handoff-camera/gen/main')
    parser.add_argument('--runtime', type=Path, default=PRIVATE / 'handoff-camera/staged/runtime/src')
    parser.add_argument('--typed', action='store_true', help='Include the independent bounded Base_0 source feed')
    args = parser.parse_args()
    try:
        generate(args.base, args.output, game=args.game, generated=args.generated, runtime=args.runtime, typed=args.typed)
    except (OSError, ValueError) as error:
        parser.error(str(error))


if __name__ == '__main__':
    main()
