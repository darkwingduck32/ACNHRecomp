"""Load one evaluated primary-house section from its authored game archive."""
from hashlib import file_digest, sha256
import re

from ..albedo import AlbedoCatalog
from ..snapshot import Instance, Mesh, Scene, write_snapshot
from .live_assets import _split_rigid_door
from .shell import _rigid_geometry, door_asset

IDENTITY = (1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0)
PROJECTION = (*IDENTITY, 0, 0, 0, 1)


def decode(romfs, untiler, cache, model, attachment, bones):
    match = re.fullmatch(r'House(Wall|Roof|Door)[A-Za-z0-9_]+', model)
    if not match:
        raise ValueError('invalid live house model')
    kind = match[1]
    if (kind == 'Door' and (bones not in (2, 3) or not 1 <= attachment < bones)) or (kind != 'Door' and attachment):
        raise ValueError('invalid live house attachment')
    archive = romfs / 'Model' / (model + '.Nin_NX_NVN.zs')
    if archive.resolve().parent != (romfs / 'Model').resolve():
        raise ValueError('house source is outside the model directory')
    key = sha256(b'ACNH live house section v1\0' + repr((model, attachment, bones)).encode('ascii'))
    with archive.open('rb') as source:
        key.update(file_digest(source, 'sha256').digest())
    cache.mkdir(parents=True, exist_ok=True)
    path = cache / (key.hexdigest() + '.nxs')
    if path.is_file():
        print(f'live house disk hit {model} attachment={attachment}', flush=True)
        return path
    textures = AlbedoCatalog(untiler)
    if kind == 'Door':
        opaque, texture, _, _ = door_asset(archive.relative_to(romfs), romfs, model, textures)
        if opaque.bone_count != bones:
            raise ValueError('house door differs from its evaluated skeleton')
        mesh = _split_rigid_door(opaque, texture)[attachment - 1]
    else:
        material = 'm' + kind + 'A'
        _, geometry = _rigid_geometry(archive, model, material)
        name = material + '_Alb'
        if name not in geometry.texture_names:
            raise ValueError('house surface does not reference the expected authored color')
        mesh = Mesh(geometry.positions, geometry.indices, geometry.texcoords, textures.add(archive, name))
    instance = Instance(0, (1, 1, 1, 1), IDENTITY)
    write_snapshot(path, Scene(1, 1, PROJECTION, (mesh,), (instance,), tuple(textures.textures)))
    print(f'live house decoded {model} attachment={attachment}', flush=True)
    return path
