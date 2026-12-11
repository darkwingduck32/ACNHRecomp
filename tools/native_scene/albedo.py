"""Load block-compressed color and mask texels using the existing block-linear untiler."""
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory

from tools.maxwell.bntx import find_textures

from .snapshot import Texture


class AlbedoCatalog:
    def __init__(self, untiler: Path):
        self.untiler = untiler
        self.textures = []
        self._slots = {}

    def add(self, archive: Path, name: str) -> int:
        key = (archive, name)
        if key not in self._slots:
            texture = load_albedo(archive, name, self.untiler)
            self._slots[key] = len(self.textures)
            self.textures.append(texture)
        return self._slots[key]


def load_albedo(archive: Path, name: str, untiler: Path) -> Texture:
    matches = [texture for texture in find_textures(str(archive)) if texture.name == name]
    if len(matches) != 1:
        raise ValueError(f'expected one BNTX texture named {name!r} in {archive.name}')
    return decode_albedo(matches[0], untiler)


def decode_albedo(texture, untiler: Path) -> Texture:
    from PIL import Image

    name = texture.name
    width, height = texture.width, texture.height
    formats = {0x1A01: (8, 1, 'DXT1'), 0x1A06: (8, 1, 'DXT1'), 0x1C01: (16, 3, 'DXT5'),
               0x1C06: (16, 3, 'DXT5'), 0x1D01: (8, 4, 'BC4'), 0x1E01: (16, 5, 'BC5'),
               0x2006: (16, 7, 'BC7')}
    if (texture.format not in formats or texture.tile_mode != 0 or texture.depth != 1 or texture.layers != 1
            or not 0 < width <= 8192 or not 0 < height <= 8192 or width * height > 16 << 20
            or not 0 < texture.levels <= 15 or texture.block_height_log2 > 5):
        raise ValueError(f'unsupported albedo layout for {name!r}')
    block_bytes, decoder, codec = formats[texture.format]
    offsets = [offset - texture.mip_offsets[0] for offset in texture.mip_offsets]
    if offsets != sorted(set(offsets)) or offsets[-1] >= texture.image_size:
        raise ValueError(f'invalid BNTX mip offsets for {name!r}')
    tiled = texture.tiled()
    if len(tiled) != texture.image_size:
        raise ValueError(f'truncated BNTX albedo {name!r}')

    private = Path(__file__).resolve().parents[2] / 'private'
    with TemporaryDirectory(dir=private) as directory:
        folder = Path(directory)
        blocks = folder / 'albedo.tiled.bin'
        params = folder / 'albedo.txt'
        blocks.write_bytes(tiled)
        params.write_text(f'{width} {height} 1 {texture.levels} 4 4 {block_bytes} '
                          f'{1 << texture.block_height_log2} {texture.format_name}\n'
                          + ' '.join(map(str, offsets)) + '\n', encoding='ascii')
        result = subprocess.run([str(untiler.resolve(strict=True)), str(blocks), str(params), str(folder)],
                                capture_output=True, text=True)
        if result.returncode:
            raise ValueError(f'could not untile {name!r}: {result.stderr.strip() or result.stdout.strip()}')
        base_bytes = ((width + 3) // 4) * ((height + 3) // 4) * block_bytes
        with (folder / 'albedo.linear.bin').open('rb') as stream:
            base = stream.read(base_bytes)
    if len(base) != base_bytes:
        raise ValueError(f'truncated linear albedo {name!r}')
    mode = {'BC4': 'L', 'BC5': 'RGB'}.get(codec, 'RGBA')
    image = Image.frombytes(mode, (width, height), base, 'bcn', (decoder, codec)).convert('RGBA')
    return Texture(width, height, image.tobytes())
