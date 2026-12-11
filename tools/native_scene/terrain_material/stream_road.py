"""Decode road surfaces selected by the live island field grid."""
from dataclasses import replace
from hashlib import file_digest, sha256

from ..bfres_geometry import _Bfres, _resource_member
from ..hud_capture.minimap import read_unit_models
from ..snapshot import Instance, Mesh, Scene, Texture, write_snapshot
from .road_assets import append_roads, road_family

IDENTITY = (1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0)
PROJECTION = (*IDENTITY, 0, 0, 0, 1)
DESIGN_ARCHIVE = 'FldUnitRoadMyDesign'
DESIGN_MODEL = 'RoadMyDesign0A_0'


def decode(romfs, untiler, cache, key):
    if not 0 < key <= 0xffffffff:
        raise ValueError('invalid live road key')
    parameter = romfs / 'Bcsv/FieldLandMakingUnitModelParam.bcsv'
    name = read_unit_models(parameter.read_bytes()).get(key >> 16, '')
    family = road_family(name)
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


def decode_design(romfs, cache, archive, model, bones, pixels):
    if (archive, model, bones) != (DESIGN_ARCHIVE, DESIGN_MODEL, 1) or len(pixels) != 32 * 32 * 4:
        raise ValueError('invalid custom ground design request')
    resource = romfs / 'Model' / (archive + '.Nin_NX_NVN.zs')
    digest = sha256(b'ACNH custom ground design v1\0' + pixels)
    with resource.open('rb') as source:
        digest.update(file_digest(source, 'sha256').digest())
    cache.mkdir(parents=True, exist_ok=True)
    path = cache / (digest.hexdigest() + '.nxs')
    if path.is_file():
        print('live ground design disk hit', flush=True)
        return path

    asset = _Bfres(_resource_member(resource, 'output.bfres'))
    sections = asset.sections(model)
    if len(sections) != 1 or sections[0].material != 'mRoadMyDesign' or sections[0].mesh_count != 1:
        raise ValueError('expected one authored custom ground design surface')
    geometry = asset.decode(model, sections[0].name, 0, with_texcoords=True)
    if geometry.texture_names != ('Dummy_MyDesign',):
        raise ValueError('expected the custom ground design texture slot')
    mesh = Mesh(geometry.positions, geometry.indices, geometry.texcoords, 0, alpha_cutoff=0.5)
    texture = Texture(32, 32, pixels, clamp=True)
    instance = Instance(0, (1, 1, 1, 1), IDENTITY)
    write_snapshot(path, Scene(1, 1, PROJECTION, (mesh,), (instance,), (texture,)))
    print('live ground design decoded', flush=True)
    return path
