"""Pose the authored PlayerBody skin section from a verified live skeleton."""
from math import isfinite
from pathlib import Path
from struct import Struct

from ..albedo import load_albedo
from ..bfres_geometry import GeometryError, _Bfres, _resource_member
from ..snapshot import Instance, Mesh, Scene, SkinInfluence, write_snapshot
from .selection import select_player


_AFFINE = Struct('<12f')
_BYTES4 = Struct('<4B')
_IDENTITY = (1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0)


def _point(matrix, point):
    return tuple(sum(a * b for a, b in zip(matrix[row:row + 4], (*point, 1))) for row in (0, 4, 8))


def _validate_skin(positions, indices, weights, remap, inverse_bind, world_bones):
    if len(positions) != len(indices) or len(positions) != len(weights) or len(remap) != len(inverse_bind):
        raise GeometryError('player skin stream counts differ')
    if any(bone < 0 or bone >= len(world_bones) for bone in remap):
        raise GeometryError('player skin remap points outside its palette')
    for skin_indices, skin_weights in zip(indices, weights):
        if len(skin_indices) != 4 or len(skin_weights) != 4 or any(w < 0 for w in skin_weights) or sum(skin_weights) != 255:
            raise GeometryError('player skin requires four byte weights summing to 255')
        if any(weight and not 0 <= index < len(remap) for index, weight in zip(skin_indices, skin_weights)):
            raise GeometryError('player skin matrix index exceeds the smooth remap')


def skin_positions(positions, indices, weights, remap, inverse_bind, world_bones):
    _validate_skin(positions, indices, weights, remap, inverse_bind, world_bones)
    result = []
    for position, skin_indices, skin_weights in zip(positions, indices, weights):
        transformed = [0., 0., 0.]
        for index, weight in zip(skin_indices, skin_weights):
            if not weight:
                continue
            bone_local = _point(inverse_bind[index], position)
            world = _point(world_bones[remap[index]], bone_local)
            for axis, value in enumerate(world):
                transformed[axis] += value * (weight / 255)
        if not all(map(isfinite, transformed)):
            raise GeometryError('nonfinite posed player vertex')
        result.append(tuple(transformed))
    return tuple(result)


def load_player_body(capture, game_root: Path, *, untiler: Path | None = None, bone_palette=None, skin_base=False):
    player = select_player(capture)
    bodies = [part for part in player.parts if part.name == 'PlayerBody']
    if len(bodies) != 1 or len(bodies[0].bones) != 46:
        raise ValueError('expected a complete live PlayerBody palette')
    archive = game_root / 'Model/PlayerBody.Nin_NX_NVN.zs'
    asset = _Bfres(_resource_member(archive, 'output.bfres'))
    if skin_base and untiler is None:
        raise ValueError('skin-base preview requires the authored albedo untiler')
    textures = [] if untiler is None else [load_albedo(archive, 'mSkin_Alb', untiler)]
    geometry, mesh, instance = _smooth_part(
        asset, 'PlayerBody', 'Body__mSkin', bodies[0].bones, (46, 30, 1),
        bone_palette=bone_palette, textured=bool(textures),
        rgba=(1, 1, 1, 1) if textures else (0.81, 0.67, 0.55, 1),
    )
    report = dict(frame=capture.frame, model='PlayerBody', shape='Body__mSkin', material=geometry.material,
                  vertices=len(mesh.positions), triangles=len(geometry.indices) // 3,
                  root=list(player.world[3::4]), bones=46, author_smooth_matrices=30,
                  texture_refs=list(geometry.texture_names), rgb_policy='authored base albedo' if textures else 'flat preview')
    if skin_base:
        from .face import select_skin_const_color0
        from .skin_base import bake_skin_base

        selector, rgba = select_skin_const_color0(capture, game_root)
        textures[0] = bake_skin_base(textures[0], rgba)
        report.update(skin_base=True, skin_selector=selector, skin_const_color0=rgba,
                      rgb_policy='authored sRGB albedo times captured linear const_color0, encoded to sRGB')
    return mesh, instance, textures, report


def _multiply_affine(parent, local):
    return tuple(
        sum(parent[row + k] * local[4*k + col] for k in range(3))
        + (parent[row + 3] if col == 3 else 0)
        for row in (0, 4, 8) for col in range(4)
    )


def read_smooth_section(asset, model_name, name, world_bones, layout):
    geometry, indices, weights, remap, inverse = _read_smooth_source(
        asset, model_name, name, world_bones, layout,
    )
    return geometry, skin_positions(geometry.positions, indices, weights, remap, inverse, world_bones)


def write_resident_section(path, archive, material, texture):
    """Cache a PlayerBody section that uses the resident's composed live palette."""
    asset = _Bfres(_resource_member(archive, 'output.bfres'))
    geometry, indices, weights, remap, _ = _read_smooth_mesh(asset, 'PlayerBody', 'Body__' + material, (46, 30, 1))
    influences = tuple(SkinInfluence(tuple(joint if joint < len(remap) else 0 for joint in joints), tuple(values))
                       for joints, values in zip(indices, weights, strict=True))
    mesh = Mesh(geometry.positions, geometry.indices, geometry.texcoords, 0, skin=influences, joint_count=len(remap))
    instance = Instance(0, (1, 1, 1, 1), _IDENTITY, 0)
    write_snapshot(path, Scene(1, 1, (*_IDENTITY, 0, 0, 0, 1), (mesh,), (instance,), (texture,),
                               bone_palette=(_IDENTITY,) * len(remap)))


def _smooth_part(asset, model_name, name, world_bones, layout, *, textured, bone_palette,
                 alpha_cutoff=None, rgba=(1, 1, 1, 1)):
    if bone_palette is None:
        geometry, positions = read_smooth_section(asset, model_name, name, world_bones, layout)
        return (geometry,
                Mesh(positions, geometry.indices, geometry.texcoords if textured else (),
                     0 if textured else None, alpha_cutoff),
                Instance(0, rgba, _IDENTITY))

    geometry, indices, weights, remap, inverse = _read_smooth_source(
        asset, model_name, name, world_bones, layout,
    )
    _validate_skin(geometry.positions, indices, weights, remap, inverse, world_bones)
    palette = tuple(_multiply_affine(world_bones[bone], bind) for bone, bind in zip(remap, inverse))
    if not all(isfinite(value) for matrix in palette for value in matrix):
        raise GeometryError('nonfinite player palette matrix')
    influences = tuple(
        SkinInfluence(tuple(index if index < len(remap) else 0 for index in joints), tuple(values))
        for joints, values in zip(indices, weights)
    )
    mesh = Mesh(geometry.positions, geometry.indices, geometry.texcoords if textured else (),
                0 if textured else None, alpha_cutoff, skin=influences, joint_count=len(palette))
    instance = Instance(0, rgba, _IDENTITY, palette_offset=len(bone_palette))
    bone_palette.extend(palette)
    return geometry, mesh, instance


def _read_smooth_source(asset, model_name, name, world_bones, layout):
    if len(world_bones) != layout[0]:
        raise GeometryError('unexpected player bone and skin matrix layout')
    return _read_smooth_mesh(asset, model_name, name, layout)


def _read_smooth_mesh(asset, model_name, name, layout):
    model = asset.model(model_name)
    skeleton = asset.u64(model + 24)
    asset.extent(skeleton, 64, 'player skeleton')
    bone_count, smooth_count, rigid_count = layout
    if (asset.data[skeleton:skeleton + 4] != b'FSKL'
            or tuple(asset.u16(skeleton + i) for i in (56, 58, 60)) != layout):
        raise GeometryError('unexpected player bone and skin matrix layout')
    table, matrices = (asset.u64(skeleton + i) for i in (24, 32))
    asset.extent(table, 2 * (smooth_count + rigid_count), 'player skin remap')
    asset.extent(matrices, smooth_count * _AFFINE.size, 'player inverse binds')
    remap = tuple(asset.u16(table + 2 * i) for i in range(smooth_count))
    inverse = tuple(_AFFINE.unpack_from(asset.data, matrices + i * _AFFINE.size) for i in range(smooth_count))
    shape = asset.named_record(asset.u64(model + 40), asset.u16(model + 106), 96, b'FSHP', name)
    if tuple(asset.data[shape + 90:shape + 92]) != (4, 1):
        raise GeometryError('expected one smooth four-weight player skin mesh')
    vertex = asset.u64(shape + 16)
    index_region, vertex_region = asset.gpu_sections()
    gpu = index_region[0]
    indices = asset.vertex_stream(vertex, gpu, vertex_region, '_i0', 'skin indices', {0x030b: (_BYTES4, None)}, 4)
    weights = asset.vertex_stream(vertex, gpu, vertex_region, '_w0', 'skin weights', {0x010b: (_BYTES4, None)}, 4)
    geometry = asset.decode(model_name, name, 0, with_texcoords=True)
    return geometry, indices, weights, remap, inverse
