"""Load a verified worn cap using its own measured equipment-actor pose."""
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory

from tools.maxwell.bntx import find_textures

from ..house_capture.shell import _rigid_geometry
from ..snapshot import Instance, Mesh, Texture
from .item_asset import item_asset_name
from .selection import select_equipment


def load_player_cap(capture, game_root: Path, untiler: Path):
    caps = [item for item in select_equipment(capture) if item.kind == 'cap']
    if len(caps) != 1 or caps[0].item_words is None:
        raise ValueError('expected one observed cap with an exact equipment item')
    cap = caps[0]
    words = cap.item_words
    name = item_asset_name(game_root, words[0] & 0xffff)
    if name != 'CapHatBaseball0' or words != (9763, 0):
        raise ValueError('cap preview requires the verified item and base variant')
    parts = [part for part in cap.assembly.parts if part.name == name]
    if len(parts) != 1 or len(parts[0].bones) != 1 or parts[0].bones[0] != cap.assembly.world:
        raise ValueError('cap resource or single-bone world transform differs from the assembly')
    archive = game_root / f'Model/{name}.Nin_NX_NVN.zs'
    shape, geometry = _rigid_geometry(archive, name, 'mCap')
    if 'mCap_Alb' not in geometry.texture_names:
        raise ValueError('cap does not reference the authored albedo')
    texture = _cap_albedo(archive, untiler)
    mesh = Mesh(geometry.positions, geometry.indices, geometry.texcoords, 0)
    instance = Instance(0, (1, 1, 1, 1), parts[0].bones[0])
    return mesh, instance, texture, dict(
        frame=capture.frame, model=name, shape=shape, material=geometry.material, texture='mCap_Alb',
        vertices=len(geometry.positions), triangles=len(geometry.indices) // 3, root=list(instance.model[3::4]),
    )


def _cap_albedo(archive, untiler):
    image = load_bc7_albedo(archive, untiler, 'mCap_Alb', (256, 256))
    image.putalpha(255)
    return Texture(256, 256, image.tobytes())


def load_bc7_albedo(archive, untiler, name, extent, *, format_code=0x2006, levels=9):
    matches = [texture for texture in find_textures(str(archive)) if texture.name == name]
    if len(matches) != 1:
        raise ValueError(f'expected one authored {name} texture')
    return decode_bc7_albedo(matches[0], untiler, extent, format_code=format_code, levels=levels)


def decode_bc7_albedo(tex, untiler, extent, *, format_code, levels):
    from PIL import Image

    name = tex.name
    width, height = extent
    if (tex.format, tex.width, tex.height, tex.levels, tex.tile_mode, tex.layers, tex.depth, tex.samples) != (
        format_code, width, height, levels, 0, 1, 1, 1
    ) or format_code not in (0x2006, 0x2001) or tex.block_height_log2 > 5:
        raise ValueError('unsupported cap albedo layout')
    offsets = [offset - tex.mip_offsets[0] for offset in tex.mip_offsets]
    tiled = tex.tiled()
    if offsets != sorted(set(offsets)) or offsets[-1] >= len(tiled) or len(tiled) != tex.image_size:
        raise ValueError('invalid cap texture offsets')
    private = Path(__file__).resolve().parents[3] / 'private'
    with TemporaryDirectory(dir=private) as temporary:
        folder = Path(temporary)
        source = folder / 'cap.tiled.bin'
        params = folder / 'cap.txt'
        source.write_bytes(tiled)
        params.write_text(f'{width} {height} 1 {levels} 4 4 16 {1 << tex.block_height_log2} {tex.format_name}\n'
                          + ' '.join(map(str, offsets)) + '\n', encoding='ascii')
        result = subprocess.run([str(untiler.resolve(strict=True)), str(source), str(params), str(folder)],
                                capture_output=True, text=True)
        if result.returncode:
            raise ValueError(f'could not untile cap albedo: {result.stderr.strip() or result.stdout.strip()}')
        size = ((width + 3) // 4) * ((height + 3) // 4) * 16
        with (folder / 'cap.linear.bin').open('rb') as stream:
            compressed = stream.read(size)
    if len(compressed) != size:
        raise ValueError(f'truncated {name} base mip')
    return Image.frombytes('RGBA', extent, compressed, 'bcn', (7, 'BC7'))
