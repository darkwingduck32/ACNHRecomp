"""Decode terrain and world model sections requested by the live viewer."""
import argparse
import json
from hashlib import file_digest, sha256
from pathlib import Path
import re

from .bfres_geometry import _Bfres, _resource_member
from .model_capture.stream_world_assets import decode as decode_world_asset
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


def decode_world(romfs, manifest, ids, cache, untiler):
    recipes = {}
    for line in manifest.read_text(encoding='ascii').splitlines():
        slot, data = line.split('\t', 1)
        index = int(slot)
        if not 0 <= index < 4096 or index in recipes:
            raise ValueError('invalid world model mesh index')
        recipes[index] = json.loads(data)
    if not ids or any(index not in recipes for index in ids):
        raise ValueError('unexpected world model request')
    directory = (romfs / 'Model').resolve()
    cache.mkdir(parents=True, exist_ok=True)
    archives, assets, texture_maps, materials = {}, {}, {}, {}

    def cache_key(recipe):
        sources = (recipe.get('color'), recipe.get('opacity'), recipe.get('gradient'))
        names = {recipe['archive'], *(source[0] for source in sources if source)}
        digest = sha256(b'ACNH streamed model mesh v1\0' + json.dumps(recipe, sort_keys=True).encode('ascii'))
        for name in sorted(names):
            if not NAME.fullmatch(name):
                raise ValueError('invalid authored model archive identifier')
            path = (romfs / archive_path(name)).resolve()
            if path.parent != directory:
                raise ValueError('model source is outside the model directory')
            if path not in archives:
                with path.open('rb') as source:
                    archives[path] = file_digest(source, 'sha256').digest()
            digest.update(archives[path])
        return digest.hexdigest()

    hits = writes = 0
    foreground = set()
    for index in ids:
        recipe = recipes[index]
        try:
            key = cache_key(recipe)
            result = cache / ('world-' + key + '.nxs')
            if result.is_file():
                hits += 1
            else:
                write_snapshot(result, decode_world_asset(recipe, directory, untiler, assets, texture_maps, materials))
                writes += 1
            if recipe.get('foreground'):
                foreground.add(recipe['model'])
        except (OSError, ValueError) as error:
            print(f'live world model unavailable {index} {recipe["model"]}: {error}', flush=True)
            key = '-'
        yield index, key
    print(f'live world models cache hits={hits} decoded={writes}', flush=True)
    if foreground:
        print('live foreground models ' + ' '.join(sorted(foreground)), flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for option in ('romfs', 'manifest', 'request', 'cache', 'result'):
        parser.add_argument('--' + option, type=Path, required=True)
    parser.add_argument('--world-untiler', type=Path)
    args = parser.parse_args()
    try:
        ids = sorted(set(map(int, args.request.read_text(encoding='ascii').split())))
        if args.world_untiler:
            entries = tuple(decode_world(args.romfs, args.manifest, ids, args.cache, args.world_untiler))
        else:
            entries = tuple(decode(args.romfs, args.manifest, ids, args.cache))
        args.result.write_text(''.join(f'{index} {key}\n' for index, key in entries), encoding='ascii')
        label = 'world models' if args.world_untiler else 'terrain'
        print(f'live {label} decoded {len(entries)} requested sections', flush=True)
    except (OSError, ValueError) as error:
        parser.exit(1, f'live mesh decoder rejected: {error}\n')


if __name__ == '__main__':
    main()
