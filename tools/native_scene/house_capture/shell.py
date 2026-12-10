"""Normalize rigid house wall and roof sections with a live house body matrix."""
from math import isclose
from pathlib import Path
from struct import unpack_from

from ..bfres_geometry import GeometryError, _Bfres, _resource_member
from ..snapshot import Instance, Mesh
from .door import DOOR_MATERIALS, IDENTITY, pose_vertices, read_door_sections, select_closed_palette
from .placement import read_player_house, select_matrices


_MATERIALS = (
    ('mWallA', (0.78, 0.61, 0.38, 1.0)),
    ('mRoofA', (0.88, 0.53, 0.16, 1.0)),
)
_IDENTITY_BONE = (1.0, 1.0, 1.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0)


def _rigid_geometry(archive: Path, model_name: str, material: str):
    resource = _Bfres(_resource_member(archive, 'output.bfres'))
    model = resource.model(model_name)
    skeleton = resource.u64(model + 24)
    resource.extent(skeleton, 64, 'house skeleton')
    if resource.data[skeleton:skeleton + 4] != b'FSKL' or not resource.u16(skeleton + 56):
        raise GeometryError('expected house root skeleton')
    root = resource.u64(skeleton + 16)
    resource.extent(root, 96, 'house root bone')
    if (resource.name(resource.u64(root)) != 'Root' or resource.u16(root + 48) != 0xFFFF
            or unpack_from('<10f', resource.data, root + 56) != _IDENTITY_BONE):
        raise GeometryError('house shell requires an identity root bone')
    sections = [s for s in resource.sections(model_name) if s.material == material]
    if len(sections) != 1 or sections[0].mesh_count != 1:
        raise GeometryError(f'expected one rigid house {material} section')
    name = sections[0].name
    shape = resource.named_record(resource.u64(model + 40), resource.u16(model + 106), 96, b'FSHP', name)
    if resource.u16(shape + 84) != 0 or resource.data[shape + 90] != 0:
        raise GeometryError(f'house {material} section is skinned or uses an attachment bone')
    return name, resource.decode(model_name, name, 0, with_texcoords=True)


def _primary_matrix(house, matrices):
    if house.angle != 0:
        raise ValueError('primary house preview requires a verified zero-angle placement')
    x, z = house.grid
    matched = [m for m in matrices if (m[3], m[11]) == (x * 5, z * 5 + 10)]
    if len(matched) != 1:
        raise ValueError('expected one typed primary house matrix at the saved placement')
    matrix = matched[0]
    a, b, c = (matrix[row:row + 3] for row in (0, 4, 8))
    dot = lambda left, right: sum(x * y for x, y in zip(left, right))
    cross = (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])
    if (not isclose(dot(cross, c), 1, abs_tol=1e-5)
            or any(not isclose(dot(row, row), 1, abs_tol=1e-5) for row in (a, b, c))):
        raise ValueError('primary house preview requires a rigid body basis')
    return matrix


def shell_assets(house, game_root: Path, albedo):
    meshes = []
    resources = []
    for model, (material, _) in zip((house.wall, house.roof), _MATERIALS, strict=True):
        archive = f'Model/{model}.Nin_NX_NVN.zs'
        shape, geometry = _rigid_geometry(game_root / archive, model, material)
        section = dict(archive=archive, model=model, shape=shape, material=material,
                       vertices=len(geometry.positions), triangles=len(geometry.indices) // 3,
                       texture_refs=list(geometry.texture_names))
        slot = None
        if albedo is not None:
            name = material + '_Alb'
            if name not in geometry.texture_names:
                raise GeometryError(f'{shape} does not reference expected albedo {name}')
            slot = albedo.add(game_root / archive, name)
            section['albedo'] = name
        meshes.append(Mesh(geometry.positions, geometry.indices, geometry.texcoords if slot is not None else (), slot))
        resources.append(section)
    return meshes, resources


def door_asset(archive, game_root, model, albedo):
    sections = read_door_sections(game_root / archive, model)
    opaque = [section for section in sections if section.material in DOOR_MATERIALS]
    if len(opaque) != 1:
        raise GeometryError('expected one opaque door section with authored albedo')
    section = opaque[0]
    geometry = section.geometry
    diffuse = section.material + '_Alb'
    if diffuse not in geometry.texture_names:
        raise GeometryError('expected an authored door albedo map')
    slot = albedo.add(game_root / archive, diffuse) if albedo is not None else None
    report = dict(archive=archive, model=model, shape=section.shape, material=section.material,
                  vertices=len(geometry.positions), triangles=len(geometry.indices) // 3,
                  texture_refs=list(geometry.texture_names))
    if slot is not None:
        report['albedo'] = diffuse
    return section, slot, report, [part.shape for part in sections if part != section]


def load_house_shell(capture, device_save: Path, game_root: Path, *, albedo=None, include_door=True) -> tuple[list[Mesh], list[Instance], dict]:
    """Return the primary house shell and any verified same-frame closed door."""
    house = read_player_house(device_save, game_root)
    matrix = _primary_matrix(house, select_matrices(capture))
    meshes, resources = shell_assets(house, game_root, albedo)
    instances = [Instance(i, color if mesh.texture is None else (1, 1, 1, 1), matrix)
                 for i, (mesh, (_, color)) in enumerate(zip(meshes, _MATERIALS, strict=True))]
    report = dict(frame=capture.frame, grid=list(house.grid), translation=list(matrix[3:12:4]),
                  sections=resources)
    archive = f'Model/{house.door}.Nin_NX_NVN.zs'
    palette, reason = select_closed_palette(
        capture, game_root / resources[0]['archive'], house.wall, matrix, game_root / archive, house.door
    ) if include_door else (None, 'door preview disabled')
    if palette is None:
        report.update(omitted_attachment=house.door, attachment_reason=reason)
        return meshes, instances, report
    section, slot, door_report, omitted = door_asset(archive, game_root, house.door, albedo)
    geometry = section.geometry
    positions = pose_vertices(section, palette)
    instances.append(Instance(len(meshes), (0.47, 0.24, 0.11, 1) if slot is None else (1, 1, 1, 1), IDENTITY))
    meshes.append(Mesh(positions, geometry.indices, geometry.texcoords if slot is not None else (), slot))
    resources.append(door_report)
    report['attachment'] = dict(pose='closed', root=list(palette[0][3:12:4]),
                                omitted_sections=omitted)
    return meshes, instances, report
