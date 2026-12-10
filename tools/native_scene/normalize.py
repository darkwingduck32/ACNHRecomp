"""Convert verified reference terrain records into an owned native scene."""
from argparse import ArgumentParser
from dataclasses import replace
import json
from math import degrees
from pathlib import Path
from time import perf_counter

from .albedo import AlbedoCatalog
from .bfres_geometry import decode_geometry
from .camera import OUTDOOR_BENT_VIEW_CALLER, vulkan_view_projection
from .capture import Capture, read_capture
from .house_capture.shell import load_house_shell
from .player_capture.body import load_player_body
from .player_capture.bottoms import load_player_bottoms
from .player_capture.cap import load_player_cap
from .player_capture.selection import select_equipment
from .player_capture.tops import load_player_tops
from .shoreline.selection import load_shoreline
from .snapshot import DrumParameters, Instance, Mesh, Scene, write_snapshot
from .tree_capture.canopy import load_canopy_preview
from .tree_capture.selection import load_tree_trunks
from .water_capture.surface import RIVER_COLOR, RIVER_MESH, select_surface


def record_at(capture, index, kind):
    if not isinstance(index, int) or not 0 <= index < len(capture.rows):
        raise ValueError(f'invalid capture record index {index!r}')
    record = capture.rows[index]
    if record.kind != kind:
        raise ValueError(f'capture record {index} has unexpected kind {record.kind}')
    return record


def asset_key(asset):
    return (asset['archive'], asset['member'], asset['model'], asset['shape'], asset['mesh'])


def normalize(capture: Capture, selection: dict, game_root: Path, *, shared_assets=(),
              include_river=False, shoreline_save=None, include_ocean=False, house_save=None,
              albedo_untiler=None, tree_cells=(), tree_canopy_archive=None, include_player=False,
              gpu_skinning=False) -> tuple[Scene, dict]:
    """Use a private manifest of verified record pairs and BFRES resource identities."""
    if selection['frame'] != capture.frame:
        raise ValueError('manifest frame differs from capture')
    if tree_canopy_archive is not None and (not tree_cells or albedo_untiler is None):
        raise ValueError('the oak canopy requires a selected tree cell and a texture untiler')
    if gpu_skinning and not include_player:
        raise ValueError('GPU skinning requires the measured player assembly')
    if include_player and albedo_untiler is None:
        raise ValueError('the measured player assembly requires a texture untiler')
    width, height = selection['extent']
    view = record_at(capture, selection['view'], 3)
    projection = record_at(capture, selection['projection'], 4)
    if view.frame != capture.frame or projection.frame != capture.frame:
        raise ValueError('camera matrices belong to a different frame')
    vp = vulkan_view_projection(view.floats(0, 12), projection.floats(0, 16))
    drum = None
    if 'drum' in selection:
        if view.fields[2] != OUTDOOR_BENT_VIEW_CALLER:
            raise ValueError('Drum parameters require the bent outdoor view')
        row = record_at(capture, selection['drum'], 50)
        if row.frame != capture.frame or row.subtype not in (0, 1):
            raise ValueError('Drum parameters lack same-frame source evidence')
        drum = DrumParameters(row.floats(0, 4), row.floats(4, 4))

    # Assign slots from the same sorted asset set even when the visible subset or
    # the worker completion order changes. Instance order still determines draw order.
    catalog = {asset_key(asset): asset for asset in shared_assets}
    catalog.update((asset_key(item['asset']), item['asset']) for item in selection['items'])
    resources = sorted(catalog)
    mesh_slots = {resource: index for index, resource in enumerate(resources)}
    counts = [0] * len(resources)
    instances = []
    matched = set()
    nodes = set()
    for item in selection['items']:
        queued = record_at(capture, item['enqueue'], 1)
        accepted = record_at(capture, item['accepted'], 2)
        if (accepted.frame != capture.frame or queued.frame > accepted.frame
                or queued.fields[:2] != accepted.fields[:2] or item['enqueue'] >= item['accepted']):
            raise ValueError('expected a matching terrain node from the captured frame')
        slot = mesh_slots[asset_key(item['asset'])]
        key = (accepted.fields[:2], slot)
        if key in matched:
            raise ValueError('terrain node and mesh were selected twice')
        if not item['evidence']:
            raise ValueError('terrain resource identity needs capture evidence')
        matched.add(key)
        nodes.add(accepted.fields[:2])
        instances.append(Instance(slot, item['color'], queued.floats(0, 12)))
        counts[slot] += 1

    if not instances:
        raise ValueError('no verified terrain instances in the manifest')
    game_root = game_root.resolve()
    meshes = []
    albedo = AlbedoCatalog(albedo_untiler) if albedo_untiler is not None else None
    sections = []
    triangles = 0
    for resource, instance_count in zip(resources, counts):
        archive = (game_root / resource[0]).resolve()
        if not archive.is_relative_to(game_root):
            raise ValueError('asset archive is outside the local game folder')
        section = {**catalog[resource], 'instances': instance_count}
        use_albedo = albedo is not None and archive.name == 'FldUnitCliff.Nin_NX_NVN.zs'
        geometry = decode_geometry(archive, *resource[1:], with_texcoords=use_albedo)
        mesh = Mesh(geometry.positions, geometry.indices)
        section['material'] = geometry.material
        if use_albedo and geometry.material == 'mCliff':
            name = 'mCliff_Alb'
            if name not in geometry.texture_names:
                raise ValueError(f'{resource[3]} does not reference expected albedo {name}')
            slot = albedo.add(game_root / 'Model/FldUnit.Nin_NX_NVN.zs', name)
            mesh = replace(mesh, texcoords=geometry.texcoords, texture=slot)
            section['albedo'] = name
        meshes.append(mesh)
        sections.append(section)
        triangles += instance_count * (len(geometry.indices) // 3)
    if albedo is not None:
        instances = [replace(instance, rgba=(1, 1, 1, 1)) if meshes[instance.mesh].texture is not None else instance
                     for instance in instances]
    report = dict(frame=capture.frame, extent=[width, height], capture_rows=len(capture.rows),
                  camera=dict(view_row=selection['view'], view_caller=hex(view.fields[2]),
                              projection_row=selection['projection'], projection_caller=hex(projection.fields[2]),
                              vertical_fov_degrees=round(degrees(projection.floats(18, 1)[0]), 4)),
                  accepted_observations=selection.get('accepted_observations'),
                  accepted_nodes=selection.get('accepted_nodes'), rendered_nodes=len(nodes),
                  meshes=sections, omissions=selection['omissions'])
    if include_river:
        if not any(row.kind in (20, 21) and row.frame == capture.frame for row in capture.rows):
            raise ValueError(f'frame {capture.frame} has no river surface observations')
        tiles, omissions = select_surface(capture)
        mesh_slot = len(meshes)
        meshes.append(RIVER_MESH)
        instances.extend(Instance(mesh_slot, RIVER_COLOR, tile.transform) for tile in tiles)
        sections.append(dict(source='river surface builder', material='river water', instances=len(tiles)))
        triangles += len(tiles) * (len(RIVER_MESH.indices) // 3)
        report['river'] = dict(rendered_tiles=len(tiles), omissions=omissions)
    if shoreline_save is not None:
        shore_meshes, shore_instances, shoreline = load_shoreline(shoreline_save, game_root,
                                                                 include_ocean=include_ocean, albedo=albedo)
        first_mesh = len(meshes)
        meshes.extend(shore_meshes)
        instances.extend(replace(instance, mesh=first_mesh + instance.mesh) for instance in shore_instances)
        triangles += shoreline['triangles']
        report['shoreline'] = shoreline
    if house_save is not None:
        house_meshes, house_instances, house = load_house_shell(capture, house_save, game_root, albedo=albedo)
        first_mesh = len(meshes)
        meshes.extend(house_meshes)
        instances.extend(replace(instance, mesh=first_mesh + instance.mesh) for instance in house_instances)
        triangles += sum(section['triangles'] for section in house['sections'])
        report['house'] = house
    if tree_cells:
        tree_meshes, tree_instances, trees = load_tree_trunks(capture, game_root, cells=tree_cells)
        first_mesh = len(meshes)
        meshes.extend(tree_meshes)
        instances.extend(replace(instance, mesh=first_mesh + instance.mesh) for instance in tree_instances)
        triangles += sum(len(tree_meshes[instance.mesh].indices) // 3 for instance in tree_instances)
        report['trees'] = trees
    textures = list(albedo.textures) if albedo is not None else []
    if tree_canopy_archive is not None:
        leaves, leaf_textures, canopy = load_canopy_preview(tree_canopy_archive, albedo_untiler)
        oaks = [instance for instance in tree_instances
                if trees['sections'][instance.mesh]['model'] == 'PltTreeOak4']
        if not oaks:
            raise ValueError('the selected tree cells contain no verified mature oak')
        first_mesh, first_texture = len(meshes), len(textures)
        meshes.extend(replace(mesh, texture=first_texture + mesh.texture) for mesh in leaves)
        textures.extend(leaf_textures)
        instances.extend(Instance(first_mesh + offset, (1, 1, 1, 1), oak.model)
                         for oak in oaks for offset in range(len(leaves)))
        triangles += len(oaks) * sum(len(mesh.indices) // 3 for mesh in leaves)
        trees['canopy'] = {**canopy, 'instances': len(oaks) * len(leaves)}
    bone_palette = [] if gpu_skinning else None
    if include_player:
        body, body_instance, body_maps, body_report = load_player_body(
            capture, game_root, untiler=albedo_untiler, bone_palette=bone_palette,
        )
        parts = [(body, body_instance, body_maps[0], body_report),
                 load_player_cap(capture, game_root, albedo_untiler),
                 load_player_tops(capture, game_root, albedo_untiler, bone_palette=bone_palette)]
        if any(equipment.kind == 'bottoms' for equipment in select_equipment(capture)):
            parts.append(load_player_bottoms(capture, game_root, albedo_untiler, bone_palette=bone_palette))
        for mesh, instance, texture, _ in parts:
            instances.append(replace(instance, mesh=len(meshes)))
            meshes.append(replace(mesh, texture=len(textures)))
            textures.append(texture)
            triangles += len(mesh.indices) // 3
        report['player'] = dict(sections=[section for _, _, _, section in parts])
        if gpu_skinning:
            report['player']['gpu_skinning'] = dict(
                palette_matrices=len(bone_palette),
                sections=[dict(shape=section['shape'], joints=mesh.joint_count, offset=instance.palette_offset)
                          for mesh, instance, _, section in parts if mesh.skin],
            )
    report.update(instances=len(instances), triangles=triangles)
    if drum is not None:
        report['drum'] = dict(row=selection['drum'], wave=drum.wave, authored=drum.drum)
    scene = Scene(width, height, vp, meshes, instances, textures, drum)
    if gpu_skinning:
        scene = replace(scene, bone_palette=tuple(bone_palette))
    return scene, report


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('capture', type=Path)
    parser.add_argument('manifest', type=Path)
    parser.add_argument('game_root', type=Path)
    parser.add_argument('snapshot', type=Path)
    parser.add_argument('report', type=Path)
    parser.add_argument('--share-meshes-with', action='append', type=Path, default=[], metavar='MANIFEST')
    parser.add_argument('--river-surface', action='store_true', help='Draw observed planar river tiles')
    parser.add_argument('--shoreline-from', type=Path, metavar='DEVICE_SAVE', help='Use exterior acres in a copied save')
    parser.add_argument('--ocean', action='store_true', help='Include the authored ocean surface from exterior acres')
    parser.add_argument('--house-from', type=Path, metavar='DEVICE_SAVE', help='Draw the captured rigid house shell')
    parser.add_argument('--albedo', type=Path, metavar='TILING_TEST', help='Load authored cliff and house albedo with this untiler')
    parser.add_argument('--tree-cell', type=int, nargs=2, action='append', default=[], metavar=('X', 'Z'),
                        help='Draw the observed rigid trunk at a verified visible field cell')
    parser.add_argument('--tree-canopy-from', type=Path, metavar='OAK_ARCHIVE',
                        help='Use the corresponding local archive for the selected mature oak canopy')
    parser.add_argument('--player-assembly', action='store_true', help='Include the verified resident body and equipment')
    parser.add_argument('--gpu-skinning', action='store_true',
                        help='Keep player vertices and the observed bone palette separate for GPU skinning')
    args = parser.parse_args()
    if args.ocean and args.shoreline_from is None:
        parser.error('--ocean requires --shoreline-from')
    if args.tree_canopy_from is not None and (not args.tree_cell or args.albedo is None):
        parser.error('--tree-canopy-from requires --tree-cell and --albedo')
    if args.gpu_skinning and not args.player_assembly:
        parser.error('--gpu-skinning requires --player-assembly')
    if args.player_assembly and args.albedo is None:
        parser.error('--player-assembly requires --albedo')
    start = perf_counter()
    selection = json.loads(args.manifest.read_text(encoding='utf-8-sig'))
    capture = read_capture(args.capture, frame=selection['frame'])
    shared_assets = [item['asset'] for path in args.share_meshes_with
                     for item in json.loads(path.read_text(encoding='utf-8-sig'))['items']]
    scene, report = normalize(capture, selection, args.game_root, shared_assets=shared_assets,
                              include_river=args.river_surface, shoreline_save=args.shoreline_from,
                              include_ocean=args.ocean, house_save=args.house_from, albedo_untiler=args.albedo,
                              tree_cells=args.tree_cell, tree_canopy_archive=args.tree_canopy_from,
                              include_player=args.player_assembly, gpu_skinning=args.gpu_skinning)
    write_snapshot(args.snapshot, scene)
    report['normalization_ms'] = round((perf_counter() - start) * 1000, 3)
    args.report.write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')


if __name__ == '__main__':
    main()
