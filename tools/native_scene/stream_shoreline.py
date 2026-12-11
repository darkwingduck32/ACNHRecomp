"""Decode the island's authored shore and ocean from its exterior acreage."""
import argparse
from hashlib import file_digest, sha256
from pathlib import Path

from .albedo import AlbedoCatalog
from .shoreline.selection import (
    SAVE_ACRE_ARRAY, decode_acre_parts, load_layout_shoreline, pick_shoreline_acres, shore_layout_fingerprint,
)
from .snapshot import Scene, write_snapshot

PROJECTION = (1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1)


def render(source, romfs, untiler, cache):
    data = source.read_bytes()
    if len(data) != SAVE_ACRE_ARRAY.size:
        raise ValueError('invalid live exterior acreage size')
    outside = SAVE_ACRE_ARRAY.unpack(data)
    fingerprint = shore_layout_fingerprint(outside)
    digest = sha256(b'ACNH live shoreline v1\0' + fingerprint.encode('ascii'))
    selectors = 'Bcsv/FieldOutsideParts.bcsv'
    acres = pick_shoreline_acres(outside, decode_acre_parts((romfs / selectors).read_bytes()))
    archives = sorted({f'Model/{acre.archive}.Nin_NX_NVN.zs' for acre in acres})
    for name in (selectors, 'Model/FldUnit.Nin_NX_NVN.zs', *archives):
        with (romfs / name).open('rb') as stream:
            digest.update(file_digest(stream, 'sha256').digest())
    cache.mkdir(parents=True, exist_ok=True)
    path = cache / ('shore-' + digest.hexdigest() + '.nxs')
    if path.is_file():
        print('live shoreline disk hit', fingerprint, flush=True)
        return path
    textures = AlbedoCatalog(untiler)
    meshes, placements, _ = load_layout_shoreline(outside, romfs, include_ocean=True, albedo=textures)
    write_snapshot(path, Scene(1, 1, PROJECTION, meshes, placements, tuple(textures.textures)))
    print('live shoreline decoded', fingerprint, flush=True)
    return path


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for option in ('input', 'romfs', 'untiler', 'cache', 'result'):
        parser.add_argument('--' + option, type=Path, required=True)
    args = parser.parse_args()
    try:
        path = render(args.input, args.romfs, args.untiler, args.cache)
        args.result.write_text(path.stem.removeprefix('shore-') + '\n', encoding='ascii')
    except (OSError, ValueError) as error:
        parser.exit(1, f'live shoreline rejected: {error}\n')


if __name__ == '__main__':
    main()
