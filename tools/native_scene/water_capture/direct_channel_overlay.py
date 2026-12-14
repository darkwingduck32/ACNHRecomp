"""Combine the verified direct viewer channel with the verified water/AO markers."""
from argparse import ArgumentParser
from hashlib import sha256
import json
from pathlib import Path

from ..reference_capture.overlay import insert
from ..world_ao.overlay import splice_consumer
from .wave_ao_overlay import PRIVATE, headers, mapping, merge_headers, segment


EXTERNAL_MAP = PRIVATE / 'native-island-direct-channel/overlay/mapping.json'
AO_MAP = PRIVATE / 'native-water-ao-composite/overlay/mapping.json'
CAPTURE_HASH = 'e0bf10fd9bed86bec60d7ab2ab05ca25c3bb612d7a25411cdf9fef21c7eae894'
LIVE_SHARED = {'code_1220.cpp', 'code_1221.cpp', 'code_1245.cpp'}
EXTERNAL_PINS = {
    'code_446.cpp': 'fd3ff95b4df5f77b9064cc8411933d8887d875dc5fdbd3b36da4767485beafc8',
    'code_452.cpp': '7c85c396b0eeed39ac299168386ef27c9b1ed424eaa86c815fe02477082e08c4',
    'code_468.cpp': '9c58b0f31c40d19d43d616104a80a571ef09534d3f84c602d7b2c4e03eee6f91',
    'code_1221.cpp': '91ad78da17316653754d7255202a890419c0bbb9834fe4659f1fb6ed6af5e8f7',
    'nvn_vk.cpp': 'c0cd51df11fad58b735e3a10bd3821f6bbe9c793873c6ed81ff940eccf34e6a6',
}
CAMERA_SOURCE_PINS = (
    '97cfc6d21ac4ae191fef80bf439540ce144d0cd1321ae063fa8e9ccfb8fc8e92',
    'fefea38f64aa2cd07a1e4caa8668879f7c65bee459f6fc47fd4a2577232960e4',
)
PUBLISHER_SOURCE_PINS = (
    'f65ef7932d743e249e0421aeda9a5cbbcad2ce18e1d00b4f52754892e9182263',
    '92ac7f37fef63de06f1dd95da1f98f9ef9c4c85654e7cf481b673058f5710fd2',
)
AO_PINS = {
    'code_446.cpp': '6ee007fc12b4d0877c736d32236da7e945f8d0635ab706fe5e6c001f6111f53d',
    'code_452.cpp': 'ba775c978b171f696c395a3542c4f9ab7c25f72152b5a280f37629f241a475f2',
    'code_468.cpp': 'aa906063fbf5f543124a7660b284ea357ed994f75df48d8bbad7332bcaf6fb52',
}


def check_live_sources(external, shared):
    camera = sha256(external['code_1220.cpp'].read_bytes()).hexdigest()
    publisher = sha256(external['code_1245.cpp'].read_bytes()).hexdigest()
    if camera not in CAMERA_SOURCE_PINS:
        raise ValueError(f"Unrecognized verified input {external['code_1220.cpp']}")
    if publisher not in PUBLISHER_SOURCE_PINS:
        raise ValueError(f"Unrecognized verified input {external['code_1245.cpp']}")
    typed_camera = camera == CAMERA_SOURCE_PINS[1]
    look = (b'inline void look(U object, U dest, U caller)' if typed_camera else
            b'inline void look(U dest, U caller)')
    if look not in shared.get('live_capture.h', b''):
        raise ValueError('The live camera source requires its matching look handler')
    if publisher == PUBLISHER_SOURCE_PINS[1] and not (
            typed_camera and b'NX_COMPILED_NATIVE_LIVE_GRASS_EDGE' in shared['live_capture.h'] and
            b'uint32_t grass_edge_texture =' in shared.get('live_scene_extras.h', b'') and
            b'has_grass_edge = 16' in shared.get('frame_stream.h', b'')):
        raise ValueError('The grass-edge publisher requires typed camera, asset and frame-stream inputs')


def compose_consumer(source):
    original = '    native_capture::enqueue(x24,x8,x1,nx::ld<uint64_t>(x29-8),uint32_t(x5),x30-NXB);'
    source = insert(source, original, '    native_ao::remember_placement(x24,x8,x1,nx::ld<uint64_t>(x29-8),x30-NXB);',
                    after=True)
    return '#include "record_source.h"\n' + splice_consumer(source)


def compose_author(source):
    source = insert(source, '    native_capture::context(x24,x30-NXB);',
                    '    native_ao::observe_author(x21, x24, NXB);\n'
                    '    native_ao::remember_world(x21,x24,NXB,x30-NXB);', after=True)
    return '#include "splice_source.h"\n#include "ao_source.h"\n' + source


def compose_material(source, witnessed):
    site = '    { uint64_t t = x8; x30 = NXB + 0x14b60fcull;'
    log = segment(witnessed, '    if (const auto id = native_capture::frame(); native_capture::sink().range(id)) {', site)
    declaration = 'namespace nx::nvn { void native_river_material_note(uint64_t, uint64_t); }'
    if witnessed.count(declaration) != 1:
        raise ValueError('Expected the verified river material declaration')
    source = insert(source, '#include "native_water_capture.h"', declaration, after=True)
    return insert(source, site, log)


def build_mapping(external_path, ao_path, output):
    if not output.is_relative_to(PRIVATE) or output.exists():
        raise ValueError('Choose a new private direct-channel overlay directory')
    external, ao = mapping(external_path, EXTERNAL_PINS), mapping(ao_path, AO_PINS)
    rebuilt = {'code_446.cpp', 'code_452.cpp'}
    if set(external) & set(ao) != LIVE_SHARED | rebuilt | {'code_468.cpp'}:
        raise ValueError('Unexpected overlapping direct-channel and AO source units')
    shared_external, shared_ao = headers(external_path.parent), headers(ao_path.parent)
    check_live_sources(external, shared_external)
    if not (shared_external.get('native_capture.h') == shared_ao.get('native_capture.h') and
            sha256(shared_external['native_capture.h']).hexdigest() == CAPTURE_HASH):
        raise ValueError('Direct channel and AO must share the exact capture state header')
    combined_headers = merge_headers(shared_external, shared_ao)

    def read(file):
        return file.read_text(encoding='utf-8')

    if compose_author(read(external['code_468.cpp'])) != read(ao['code_468.cpp']):
        raise ValueError('The checked AO author unit changes other direct-channel code')
    consumer = compose_consumer(read(external['code_446.cpp']))
    river = compose_material(read(external['code_452.cpp']), read(ao['code_452.cpp']))
    sources = dict(external)
    roles = {name: 'external' for name in external}
    for name, file in ao.items():
        if name not in LIVE_SHARED | rebuilt:
            sources[name], roles[name] = file, 'ao'

    output.mkdir(parents=True)
    for name, data in combined_headers.items():
        (output / name).write_bytes(data)
    for name, source in (('code_446.cpp', consumer), ('code_452.cpp', river)):
        file = output / name
        file.write_text(source, encoding='utf-8', newline='\n')
        sources[name], roles[name] = file, 'rebuild'
    return external, sources, roles


def generate(external, ao, output):
    _, sources, roles = build_mapping(external, ao, output)
    (output / 'mapping.json').write_text(json.dumps({name: str(file) for name, file in sources.items()}, indent=2) + '\n',
                                         encoding='utf-8')
    build = {name: {'parent': roles[name], 'sha256': sha256(file.read_bytes()).hexdigest()} for name, file in sources.items()}
    (output / 'build-inputs.json').write_text(json.dumps(build, indent=2) + '\n', encoding='utf-8')


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('--external', type=Path, default=EXTERNAL_MAP)
    parser.add_argument('--ao', type=Path, default=AO_MAP)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    try:
        generate(args.external.resolve(), args.ao.resolve(), args.output.resolve())
    except (OSError, KeyError, ValueError) as error:
        parser.error(str(error))


if __name__ == '__main__':
    main()
