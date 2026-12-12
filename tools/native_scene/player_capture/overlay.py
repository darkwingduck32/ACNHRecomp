"""Observe the selected copied-save resident's pre-encoding model assembly."""
from argparse import ArgumentParser
import json
from pathlib import Path
import shutil

from ..reference_capture.overlay import ROOT, insert, verify_inputs


HERE = Path(__file__).resolve().parent
SOURCE = 'code_136.cpp'
SITE = 0x63C208
MARKER = 'x30 = NXB + 0x63c20cull;'
PALETTE_SITE = 0x38D6DAC
CHEEK_SITE = 0x224B284


def _verify_sites(exefs, analysis, *, cheek):
    verify_inputs(exefs, analysis)
    with analysis.open('rb') as stream:
        sites = [(SITE, 0x94C9B69E), (PALETTE_SITE, 0x97275961)]
        if cheek:
            sites.append((CHEEK_SITE, 0x9456cca3))
        for site, expected in sites:
            stream.seek(site)
            if int.from_bytes(stream.read(4), 'little') != expected:
                raise ValueError(f'unexpected player observation instruction at {site:#x}')


def generate(exefs, analysis, generated, overlay):
    _verify_sites(exefs, analysis, cheek=True)
    mapping_file = overlay / 'mapping.json'
    mapping = json.loads(mapping_file.read_text(encoding='utf-8'))
    for name, marker, call in (
        (SOURCE, MARKER, 'native_player_capture::publish(x19,x20,x21,NXB);'),
        ('code_749.cpp', 'x30 = NXB + 0x224b288ull;', 'native_player_capture::cheek_resolved(x19,x0,NXB);'),
        ('code_1241.cpp', 'x30 = NXB + 0x38d6db0ull;', 'native_player_capture::equipment_palette(x19,NXB);'),
    ):
        source = Path(mapping[name]) if name in mapping else generated / name
        text = source.read_text(encoding='utf-8')
        if 'native_player_capture.h' in text:
            raise ValueError('player capture overlay is already installed')
        text = insert(text, marker, '    ' + call, after=True)
        output = overlay / name
        output.write_text('#include "native_player_capture.h"\n' + text, encoding='utf-8')
        mapping[name] = str(output)
    shutil.copyfile(HERE / 'native_player_capture.h', overlay / 'native_player_capture.h')
    mapping_file.write_text(json.dumps(mapping, indent=2), encoding='utf-8')


def generate_live(exefs, analysis, generated, overlay, catalog):
    _verify_sites(exefs, analysis, cheek=False)
    if not catalog.is_file() or not (overlay / 'live_render.h').is_file():
        raise ValueError('live player overlay requires the generated player catalog and live terrain headers')
    mapping_file = overlay / 'mapping.json'
    mapping = json.loads(mapping_file.read_text(encoding='utf-8'))
    for name, marker, call in (
        (SOURCE, MARKER, 'native_player_live::observe_root(x19,x20,x21,NXB);'),
        ('code_1241.cpp', 'x30 = NXB + 0x38d6db0ull;', 'native_player_live::observe_equipment(x19,NXB);'),
    ):
        original = Path(mapping[name]) if name in mapping else generated / name
        source = original.read_text(encoding='utf-8')
        if 'native_player_live.h' in source:
            raise ValueError('live player overlay is already installed')
        source = insert(source, marker, '    ' + call, after=True)
        output = overlay / name
        output.write_text('#include "native_player_live.h"\n' + source, encoding='utf-8')
        mapping[name] = str(output)
    shutil.copyfile(HERE / 'native_player_capture.h', overlay / 'native_player_capture.h')
    shutil.copyfile(HERE / 'native_face_binding_probe.h', overlay / 'native_face_binding_probe.h')
    definitions = catalog.read_text(encoding='ascii')
    stream_faces = 'NX_PLAYER_CATALOG_STREAM_FACES' in definitions
    adapter = (HERE / 'native_player_live.h').read_text(encoding='utf-8')
    if not stream_faces:
        shutil.copyfile(HERE / 'native_face_normal_probe.h', overlay / 'native_face_normal_probe.h')
    normal = (overlay / 'native_face_normal_probe.h').resolve().as_posix()
    adapter = adapter.replace('#include "native_face_normal_probe.h"', f'#include "{normal}"', 1)
    (overlay / 'native_player_live.h').write_text(adapter, encoding='utf-8')
    eye = 'NX_PLAYER_CATALOG_EYE_MESH' in definitions or stream_faces
    if eye or 'NX_PLAYER_CATALOG_MOUTH_MESH' in definitions:
        from .face_binding_probe import enable_capture, patch_site

        patch_site(exefs, analysis, generated, overlay, mapping, live=True)
        enable_capture(overlay)
    if catalog.resolve() != (overlay / 'live_player_catalog.h').resolve():
        shutil.copyfile(catalog, overlay / 'live_player_catalog.h')
    mapping_file.write_text(json.dumps(mapping, indent=2), encoding='utf-8')
    if eye or 'NX_PLAYER_CATALOG_EXPRESSION_FAMILIES' in definitions:
        from . import face_mix_probe

        face_mix_probe.generate(exefs, analysis, generated, overlay, live=True, normal=stream_faces)
    if eye:
        from . import iris_probe

        iris_probe.generate(exefs, analysis, generated, overlay, live=True)


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('--exefs-main', required=True, type=Path)
    parser.add_argument('--analysis-main', required=True, type=Path)
    parser.add_argument('--generated-main', required=True, type=Path)
    parser.add_argument('--terrain-overlay', required=True, type=Path)
    parser.add_argument('--live-catalog', type=Path, help='Install the live actor collector using this generated header')
    args = parser.parse_args()
    output = args.terrain_overlay.resolve()
    if not output.is_relative_to(ROOT / 'private'):
        parser.error('player capture requires a private terrain overlay')
    try:
        if args.live_catalog is None:
            generate(args.exefs_main, args.analysis_main, args.generated_main, output)
        else:
            generate_live(args.exefs_main, args.analysis_main, args.generated_main, output, args.live_catalog)
    except (OSError, ValueError) as error:
        parser.error(str(error))


if __name__ == '__main__':
    main()
