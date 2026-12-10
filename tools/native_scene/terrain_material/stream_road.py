"""Decode a standard road model selected by the live island field grid."""
from dataclasses import replace
from hashlib import file_digest, sha256

from ..hud_capture.minimap import read_unit_models
from ..snapshot import Instance, Scene, write_snapshot
from .road_assets import FAMILIES, append_roads

IDENTITY = (1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0)
PROJECTION = (*IDENTITY, 0, 0, 0, 1)


def decode(romfs, untiler, cache, key):
    if not 0 < key <= 0xffffffff:
        raise ValueError('invalid live road key')
    parameter = romfs / 'Bcsv/FieldLandMakingUnitModelParam.bcsv'
    name = read_unit_models(parameter.read_bytes()).get(key >> 16, '')
    family = next((family for family in FAMILIES if name.startswith('Road'+family)), None)
    if family is None:
        raise ValueError('the selected road is outside the standard path families')
    digest = sha256(b'ACNH authored road v1\0' + key.to_bytes(4, 'little'))
    for path in (parameter, romfs / 'Model/FldUnit.Nin_NX_NVN.zs',
                 romfs / 'Model' / f'FldUnitRoad{family}.Nin_NX_NVN.zs'):
        with path.open('rb') as stream:
            digest.update(file_digest(stream, 'sha256').digest())
    cache.mkdir(parents=True, exist_ok=True)
    path = cache / (digest.hexdigest()+'.nxs')
    if path.is_file():
        print(f'live road disk hit {name} key={key:#x}', flush=True)
        return path
    scene = Scene(1, 1, PROJECTION, (), ())
    scene, report = append_roads(scene, romfs, untiler, selected={key})
    if len(scene.meshes) != 1 or key not in report['entries']:
        raise ValueError('no unique authored mesh for the live road')
    write_snapshot(path, replace(scene, instances=(Instance(0, (1, 1, 1, 1), IDENTITY),)))
    print(f'live road decoded {name} key={key:#x}', flush=True)
    return path
