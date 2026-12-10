"""Build immutable live primary house meshes from the verified copied-save assets."""
from dataclasses import replace
from pathlib import Path
import json

from ..albedo import AlbedoCatalog
from ..snapshot import Instance, Mesh
from .door import _authored_bone, select_closed_palette
from .placement import read_player_house, select_matrices
from .shell import _primary_matrix, door_asset, shell_assets


def _split_rigid_door(section, texture):
    geometry = section.geometry
    groups = {bone: [] for bone in range(1, section.bone_count)}
    for offset in range(0, len(geometry.indices), 3):
        triangle = tuple(geometry.indices[offset:offset + 3])
        bones = {section.vertex_bones[i] for i in triangle}
        if len(bones) != 1 or not bones <= groups.keys():
            raise ValueError('door triangle crosses rigid bone groups')
        groups[bones.pop()].extend(triangle)
    meshes = []
    for indices in groups.values():
        if not indices:
            raise ValueError('closed door is missing a verified rigid section')
        unique = tuple(dict.fromkeys(indices))
        remap = {source: i for i, source in enumerate(unique)}
        meshes.append(Mesh(tuple(geometry.positions[i] for i in unique), tuple(remap[i] for i in indices),
                           tuple(geometry.texcoords[i] for i in unique), texture))
    return meshes


def append_house_catalog(scene, device_save: Path, game_root: Path, untiler: Path, *, include_door=True):
    """Compile the saved exterior's authored assets for the live house observer."""
    albedo = AlbedoCatalog(untiler)
    house = read_player_house(device_save, game_root)
    if house.angle != 0:
        raise ValueError('live house catalog requires a verified zero-angle placement')
    meshes, resources = shell_assets(house, game_root, albedo)
    door = None
    if include_door:
        wall = game_root / resources[0]['archive']
        archive = f'Model/{house.door}.Nin_NX_NVN.zs'
        opaque, texture, section, omitted = door_asset(archive, game_root, house.door, albedo)
        door_archive = game_root / archive
        attachments = _split_rigid_door(opaque, texture)
        meshes.extend(attachments)
        resources.append(section)
        door = dict(model=house.door, socket=_authored_bone(wall, house.wall, 'DoorModel0', 0),
                    door=_authored_bone(door_archive, house.door, 'Door', 0),
                    knob=_authored_bone(door_archive, house.door, 'Knob', 1) if opaque.bone_count == 3 else None,
                    rigid_triangles=tuple(len(mesh.indices) // 3 for mesh in attachments), omitted_sections=omitted)
    texture_start = len(scene.textures)
    meshes = tuple(replace(mesh, texture=texture_start + mesh.texture) for mesh in meshes)
    augmented = replace(scene, meshes=(*scene.meshes, *meshes), textures=(*scene.textures, *albedo.textures))
    return augmented, dict(first_mesh=len(scene.meshes), mesh_count=len(meshes), grid=list(house.grid),
                           sections=resources, wall=house.wall, roof=house.roof, closed_door=door)


def matches_house_catalog(house, report):
    door = report['closed_door']
    return (house.angle == 0 and list(house.grid) == report['grid'] and house.wall == report['wall'] and
            house.roof == report['roof'] and (door is None or house.door == door['model']))



def pose_house_instances(capture, device_save: Path, game_root: Path, report):
    """Return absolute catalog-slot instances for the same-frame raw house observations."""
    house = read_player_house(device_save, game_root)
    if not matches_house_catalog(house, report):
        raise ValueError('copied-save house changed from the immutable house catalog')
    wall = _primary_matrix(house, select_matrices(capture))
    first = report['first_mesh']
    white = (1, 1, 1, 1)
    result = [Instance(first, white, wall), Instance(first + 1, white, wall)]
    door = report['closed_door']
    if door is not None:
        wall_archive = game_root / report['sections'][0]['archive']
        door_archive = game_root / report['sections'][2]['archive']
        matrices, _ = select_closed_palette(capture, wall_archive, house.wall, wall, door_archive, house.door)
        if matrices is not None and len(matrices) == report['mesh_count'] - 1:
            result.extend(Instance(first + 2 + i, white, matrix) for i, matrix in enumerate(matrices[1:]))
    return tuple(result)


def cpp_house_catalog(report):
    """Serialize the verified asset IDs and attachment geometry contract for the live collector."""
    def matrix(values):
        return '{' + ', '.join(f'{float(value).hex()}f' for value in values) + '}'

    grid_x, grid_z = report['grid']
    x, z = grid_x * 5, grid_z * 5 + 10
    door = report['closed_door']
    rows = [
        f'inline constexpr uint32_t house_mesh_start = {report["first_mesh"]};',
        f'inline constexpr uint32_t house_mesh_count = {report["mesh_count"]};',
        f'inline constexpr std::string_view wall_name = {json.dumps(report["wall"])};',
        f'inline constexpr std::string_view roof_name = {json.dumps(report["roof"])};',
        f'inline constexpr float wall_x = {float(x).hex()}f, wall_z = {float(z).hex()}f;',
        f'inline constexpr std::string_view door_name = {json.dumps(door["model"] if door else "")};',
    ]
    for name in ('socket', 'door', 'knob'):
        rows.append(f'inline constexpr Affine closed_{name} = {matrix(door[name]) if door and door[name] else "{}"};')
    return '\n'.join(rows) + '\n'
