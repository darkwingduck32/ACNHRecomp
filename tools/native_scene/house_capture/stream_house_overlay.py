"""Install the primary-house observers without compiling its meshes into the bootstrap."""
from argparse import ArgumentParser
from pathlib import Path
from shutil import copyfile

from ..reference_capture.overlay import ROOT
from .overlay import generate_live


def install(scene, game, generated):
    scene = scene.resolve()
    if not scene.is_relative_to(ROOT / 'private'):
        raise ValueError('use a private composed scene overlay')
    header = scene / 'native_house_live.h'
    if header.exists():
        raise ValueError('compose the scene without a baked house')
    catalog = scene / 'live_house_catalog.h'
    catalog.write_text(
        'inline constexpr uint32_t house_mesh_start = 0, house_mesh_count = 0;\n'
        'inline constexpr std::string_view wall_name, roof_name, door_name;\n'
        'inline constexpr float wall_x = 0, wall_z = 0;\n'
        'inline constexpr Affine closed_socket{}, closed_door{}, closed_knob{};\n', encoding='ascii')
    generate_live(game/'exefs/main', game/'analysis/main.bin', generated, scene, catalog)
    model_capture = ROOT/'tools/native_scene/model_capture'
    copyfile(model_capture/'native_models.h', scene/'native_models.h')
    registry = (model_capture/'furniture_source.h').as_posix()
    text = header.read_text(encoding='utf-8')
    header.write_text(f'#define NX_LIVE_HOUSE_ASSETS 1\n#include "{registry}"\n' + text, encoding='utf-8')
    publisher = scene / 'live_capture.h'
    text = publisher.read_text(encoding='utf-8')
    publisher.write_text('#define NX_COMPILED_NATIVE_LIVE_HOUSE 1\n' + text, encoding='utf-8')


if __name__ == '__main__':
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('scene', type=Path)
    parser.add_argument('--game', type=Path, default=ROOT/'private/game')
    parser.add_argument('--generated', type=Path, default=ROOT/'private/handoff-camera/gen/main')
    args = parser.parse_args()
    install(args.scene, args.game.resolve(), args.generated.resolve())
