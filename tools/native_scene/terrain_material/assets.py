"""Attach the authored ground lookup and select its same-frame grass parameters."""

from dataclasses import replace
from math import isfinite
from pathlib import Path
from struct import pack, unpack

from .. import snapshot
from ..capture import Capture, Record


GRASS_ROW_KIND = 82
GRASS_PASS_SITE = 0x39052E0
GRASS_AUTHOR_SITES = {0: GRASS_PASS_SITE, 1: 0x153E2E0, 2: 0x1468D2C, 3: 0x146938C}
GRASS_UV0 = (1.0, 1.0, 0.0, 0.0)
GRASS_UV1 = unpack('<4f', pack('<4f', 0.2, 0.2, 0.0, 0.8))


def add_grass_assets(scene: snapshot.Scene, romfs: Path, untiler: Path, ground_mesh_index: int) -> snapshot.Scene:
    """Attach mGrass's two textures to the selected Base_0 mesh in an owned scene."""
    from .ground import load_ground

    if not isinstance(ground_mesh_index, int) or not 0 <= ground_mesh_index < len(scene.meshes):
        raise ValueError('invalid Base_0 mesh index')
    mesh = _rigid_opaque_mesh(scene, ground_mesh_index)
    decoded, evidence = load_ground(romfs / 'Model/FldUnit.Nin_NX_NVN.zs', untiler, expected_mesh=mesh)
    return _attach_atlases(scene, decoded, evidence, (ground_mesh_index,))


def add_grass_normal(scene: snapshot.Scene, romfs: Path, untiler: Path, ground_mesh_index: int) -> snapshot.Scene:
    """Attach the original signed BC5 base mip to the verified Base_0 lookup."""
    from .grass_edge import load_edge_inputs

    mesh = _base_grass_mesh(scene, ground_mesh_index)
    _, encoded, material, _ = load_edge_inputs(romfs, untiler, expected_mesh=mesh)
    return _attach_grass_normal(scene, ground_mesh_index, encoded, material.normal_bias)


def _base_grass_mesh(scene, ground_mesh_index):
    if not isinstance(ground_mesh_index, int) or not 0 <= ground_mesh_index < len(scene.meshes):
        raise ValueError('invalid Base_0 mesh index')
    mesh = _rigid_opaque_mesh(scene, ground_mesh_index)
    if mesh.grass is None or mesh.grass.normal is not None:
        raise ValueError('the Base_0 normal requires an existing grass lookup')
    return mesh


def _attach_grass_normal(scene, ground_mesh_index, encoded, normal_bias):
    if pack('<f', normal_bias) != pack('<f', 0.2):
        raise ValueError('Base_0 normal-R bias differs from the Vulkan material')
    normal = snapshot.Texture(256, 256, encoded, bc5_signed=True)
    meshes = list(scene.meshes)
    mesh = meshes[ground_mesh_index]
    meshes[ground_mesh_index] = replace(mesh, grass=replace(mesh.grass, normal=len(scene.textures)))
    return replace(scene, meshes=tuple(meshes), textures=(*scene.textures, normal))


def add_grass_edge_assets(scene: snapshot.Scene, romfs: Path, untiler: Path, ground_mesh_index: int) -> snapshot.Scene:
    from .grass_edge import load_edge_inputs

    mesh = _base_grass_mesh(scene, ground_mesh_index)
    atlas, encoded, material, _ = load_edge_inputs(romfs, untiler, expected_mesh=mesh)
    if material.exponent != 6:
        raise ValueError('Base_0 edge exponent differs from the Vulkan material')
    scene = _attach_grass_normal(scene, ground_mesh_index, encoded, material.normal_bias)
    return replace(scene, textures=(*scene.textures, atlas))


def add_captured_grass_edge(scene: snapshot.Scene, capture: Capture, romfs: Path, untiler: Path,
                            ground_mesh_index: int) -> snapshot.Scene:
    """Attach the Base_0 edge term from one typed outdoor camera and environment."""
    from ..camera import OUTDOOR_BENT_VIEW_CALLER, vulkan_view_projection
    from ..terrain_selection import camera_rows, drum_row, projection_row, unique_camera_matrix
    from .grass_edge import select_edge_ratio

    if scene.grass is None or scene.grass != select_grass_parameters(capture):
        raise ValueError('the grass edge requires the same source frame as the grass material')
    views = list(camera_rows(capture, 3, OUTDOOR_BENT_VIEW_CALLER))
    view = capture.rows[unique_camera_matrix(capture, views, 60, 'grass edge camera')]
    projection = capture.rows[projection_row(capture, 0x3883AB0, 100000, scene.width / scene.height)]
    expected = vulkan_view_projection(view.floats(0, 12), projection.floats(0, 16))
    if pack('<16f', *scene.view_projection) != pack('<16f', *expected):
        raise ValueError('the grass edge camera differs from the author of the snapshot projection')
    deformation = capture.rows[drum_row(capture)]
    if (scene.drum is None or not all(map(isfinite, deformation.floats(0, 8))) or
            pack('<8f', *scene.drum.wave, *scene.drum.drum) != deformation.words[:32]):
        raise ValueError('the grass edge requires the same authored Drum parameters as its bent camera')
    eye = view.floats(12, 3)
    if not all(map(isfinite, eye)):
        raise ValueError('invalid typed grass edge eye')
    ratio = select_edge_ratio(capture)
    scene = add_grass_edge_assets(scene, romfs, untiler, ground_mesh_index)
    return replace(scene, grass_edge=snapshot.GrassEdgeParameters(len(scene.textures) - 1, eye, ratio))


def certified_grass_slots(catalog) -> tuple[int, ...]:
    """Select witnessed standard-field sections in resident terrain mesh order."""
    from ..reference_capture.live_assets import resident_sections

    return _certified_slots(resident_sections(catalog))


def _certified_slots(sections):
    from .coverage import CERTIFIED

    return tuple(slot for slot, section in enumerate(sections)
                 if section.material == 'mGrass' and (section.archive, section.model, section.shape) in CERTIFIED)


def add_certified_grass_assets(scene: snapshot.Scene, romfs: Path, untiler: Path, catalog) -> snapshot.Scene:
    """Attach shared atlases to the witnessed sections of a standard-field resident catalog."""
    from ..reference_capture.live_assets import resident_sections
    from .coverage import BASE, verified_atlases

    sections = resident_sections(catalog)
    slots = _certified_slots(sections)
    if len(scene.meshes) < len(sections) or not slots:
        raise ValueError('expected resident terrain catalog meshes before any other meshes')
    expected_meshes = {(sections[slot].archive, sections[slot].model, sections[slot].shape):
                       _rigid_opaque_mesh(scene, slot) for slot in slots}
    if BASE not in expected_meshes:
        raise ValueError('expected Base_0 in the standard-field resident terrain catalog')
    decoded, materials = verified_atlases(romfs, untiler, expected_meshes)
    return _attach_atlases(scene, decoded, materials[BASE], slots)


def _rigid_opaque_mesh(scene, index):
    mesh = scene.meshes[index]
    if mesh.alpha_cutoff is not None or mesh.skin or mesh.joint_count:
        raise ValueError('expected a rigid opaque mesh for the Base_0 grass lookup')
    return mesh


def _attach_atlases(scene, decoded, evidence, mesh_slots):
    from .ground import GRADATION, MIX, material_srt_rows

    for index, expected in enumerate((GRASS_UV0, GRASS_UV1)):
        linear, offset = material_srt_rows(evidence['texture_srt'][f'tex_srt{index}'])
        if pack('<4f', linear[0], linear[3], *offset[:2]) != pack('<4f', *expected):
            raise ValueError(f'unexpected authored Base_0 texture transform tex_srt{index}')

    textures = list(scene.textures)
    slots = []
    for name, srgb, clamp in ((MIX, False, False), (GRADATION, True, True)):
        texture = replace(decoded[name], srgb=srgb, clamp=clamp)
        if texture not in textures:
            textures.append(texture)
        slots.append(textures.index(texture))

    meshes = list(scene.meshes)
    lookup = snapshot.GrassTextures(*slots)
    for slot in mesh_slots:
        meshes[slot] = replace(meshes[slot], texcoords=(), texture=None, grass=lookup)
    return replace(scene, meshes=tuple(meshes), textures=tuple(textures))


def is_grass_row(row: Record) -> bool:
    if row.kind == GRASS_ROW_KIND:
        return True
    # The historical kind overlaps player part rows. Only typed rows have pinned sites.
    return row.kind == 71 and GRASS_AUTHOR_SITES.get(row.subtype) == row.fields[1]


def select_grass_parameters(capture: Capture) -> 'snapshot.GrassParameters':
    """Read the unique independently owned outdoor pass observation for the selected frame."""
    rows = [row for row in capture.rows if row.subtype == 0 and row.frame == capture.frame and is_grass_row(row)]
    if len(rows) != 1 or rows[0].fields[0] == 0 or rows[0].fields[1] != GRASS_PASS_SITE:
        raise ValueError(f'expected one typed Base_0 grass observation at frame {capture.frame}')
    row, = rows
    season, = row.floats(0, 1)
    project_u, project_v = row.floats(1, 4), row.floats(5, 4)
    if not 0 <= season <= 1 or not all(isfinite(value) for value in (*project_u, *project_v)):
        raise ValueError(f'invalid typed Base_0 grass parameters at frame {capture.frame}')
    return snapshot.GrassParameters(project_u, project_v, GRASS_UV0, GRASS_UV1, season)
