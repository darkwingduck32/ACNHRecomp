"""Decode only the terrain sections requested by the live viewer."""
import argparse
from hashlib import file_digest, sha256
from pathlib import Path
import re

from .bfres_geometry import _Bfres, _resource_member
from .reference_capture.live_assets import IDENTITY, MEMBER, archive_path
from .snapshot import Instance, Mesh, Scene, Texture, write_snapshot

NAME = re.compile(r'[A-Za-z0-9_]{1,95}')


def decode(romfs, manifest, ids, cache):
    entries = {}
    for line in manifest.read_text(encoding='ascii').splitlines():
        slot, archive, model, shape, uv = line.split('\t')
        index = int(slot)
        if index != len(entries) or not all(map(NAME.fullmatch, (archive, model, shape))) or uv not in ('0', '1'):
            raise ValueError('invalid terrain source manifest')
        entries[index] = archive, model, shape, uv == '1'
    if not 0 < len(entries) <= 4096 or not ids or any(index not in entries for index in ids):
        raise ValueError('unexpected terrain mesh request')
    cache.mkdir(parents=True, exist_ok=True)
    directory = (romfs / 'Model').resolve()
    archives, assets = {}, {}
    for index in ids:
        archive, model, shape, uv = entries[index]
        path = (romfs / archive_path(archive)).resolve()
        if path.parent != directory:
            raise ValueError('terrain source is outside the model directory')
        if path not in archives:
            with path.open('rb') as source:
                archives[path] = file_digest(source, 'sha256').digest()
        digest = sha256(b'ACNH streamed terrain geometry v1\0' + archives[path] +
                        repr((model, shape, uv)).encode('ascii')).hexdigest()
        result = cache / ('terrain-' + digest + '.nxs')
        if not result.is_file():
            if path not in assets:
                assets[path] = _Bfres(_resource_member(path, MEMBER))
            geometry = assets[path].decode(model, shape, 0, with_texcoords=uv)
            mesh = Mesh(geometry.positions, geometry.indices, geometry.texcoords, 0 if uv else None)
            # The tiny texture marks UV storage in the snapshot. Vulkan uses the
            # original shared material slot from the bootstrap, not this pixel.
            textures = (Texture(1, 1, b'\xff\xff\xff\xff'),) if uv else ()
            scene = Scene(1, 1, IDENTITY, (mesh,), (Instance(0, (1, 1, 1, 1), IDENTITY[:12]),), textures)
            write_snapshot(result, scene)
        yield index, digest


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for option in ('romfs', 'manifest', 'request', 'cache', 'result'):
        parser.add_argument('--' + option, type=Path, required=True)
    args = parser.parse_args()
    try:
        ids = sorted(set(map(int, args.request.read_text(encoding='ascii').split())))
        entries = tuple(decode(args.romfs, args.manifest, ids, args.cache))
        args.result.write_text(''.join(f'{index} {key}\n' for index, key in entries), encoding='ascii')
        print(f'live terrain decoded {len(entries)} requested sections', flush=True)
    except (OSError, ValueError) as error:
        parser.exit(1, f'live terrain rejected: {error}\n')


if __name__ == '__main__':
    main()
