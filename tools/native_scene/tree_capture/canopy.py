"""Decode the mature oak's authored rigid canopy and independent base-level maps."""
from dataclasses import dataclass
from pathlib import Path
from struct import unpack_from
import subprocess
from tempfile import TemporaryDirectory

from tools.maxwell.bntx import find_textures

from ..bfres_geometry import Geometry, GeometryError, _Bfres, _resource_member
from ..snapshot import Mesh, Texture


_MODEL = 'PltTreeOak4'
_MATERIALS = {'mTreeOakLeaf', 'mTreeOakLeafBack'}
_STATE = {
    'gsys_render_state_mode': 'mask',
    'gsys_render_state_display_face': 'both',
    'gsys_render_state_blend_mode': 'none',
    'gsys_depth_test_enable': 'true',
    'gsys_depth_test_func': 'lequal',
    'gsys_depth_test_write': 'true',
    'gsys_alpha_test_enable': 'true',
    'gsys_alpha_test_func': 'gequal',
    'gsys_alpha_test_value': 0.5,
}
_FORMATS = {0x1D01: (4, 4, 8), 0x0B06: (1, 1, 4)}


@dataclass(frozen=True)
class CanopySection:
    name: str
    material: str
    geometry: Geometry | None
    opacity: str
    grayscale_albedo: str
    color_gradient: str
    alpha_cutoff: float


def _dictionary_names(asset, offset):
    asset.extent(offset, 24, 'canopy dictionary header')
    count = asset.u32(offset + 4)
    asset.extent(offset, 24 + 16 * count, 'canopy dictionary nodes')
    return tuple(asset.name(asset.u64(offset + 32 + i * 16)) for i in range(count))


def _assignments(asset, table, dictionary):
    keys = _dictionary_names(asset, dictionary)
    asset.extent(table, 8 * len(keys), 'canopy shader assignments')
    return {key: asset.name(asset.u64(table + i * 8)) for i, key in enumerate(keys)}


def render_info(asset, material, fields):
    offset, count = asset.u64(material + 16), asset.u16(material + 154)
    asset.extent(offset, count * 24, 'canopy render info records')
    state = {}
    for i in range(count):
        name, value, length, kind = unpack_from('<QQHB', asset.data, offset + 24 * i)
        name = asset.name(name)
        if name not in fields:
            continue
        if length != 1 or kind not in (1, 2) or name in state:
            raise GeometryError(f'unsupported canopy render state {name}')
        asset.extent(value, 8 if kind == 2 else 4, 'canopy render info value')
        state[name] = asset.name(asset.u64(value)) if kind == 2 else unpack_from('<f', asset.data, value)[0]
    return state


def _render_state(asset, material):
    state = render_info(asset, material, _STATE)
    if state != _STATE:
        raise GeometryError(f'unsupported canopy render state {state}')
    return state


def read_canopy(archive: Path) -> tuple[CanopySection, ...]:
    """Use the exact stock or reconstructed archive supplied by the caller."""
    asset = _Bfres(_resource_member(archive, 'output.bfres'))
    model = asset.model(_MODEL)
    skeleton = asset.u64(model + 24)
    asset.extent(skeleton, 64, 'canopy skeleton')
    if asset.data[skeleton:skeleton + 4] != b'FSKL' or asset.u16(skeleton + 56) != 1:
        raise GeometryError('expected one rigid canopy root bone')
    bone = asset.u64(skeleton + 16)
    asset.extent(bone, 96, 'canopy root bone')
    if (asset.name(asset.u64(bone)) != 'Root' or asset.u16(bone + 42) != 0xffff
            or unpack_from('<10f', asset.data, bone + 56) != (1, 1, 1, 0, 0, 0, 1, 0, 0, 0)):
        raise GeometryError('expected an identity canopy root bone')
    sections = []
    for entry in asset.sections(_MODEL):
        if entry.material not in _MATERIALS:
            continue
        shape = asset.named_record(asset.u64(model + 40), asset.u16(model + 106), 96, b'FSHP', entry.name)
        if entry.mesh_count != 1 or asset.u16(shape + 84) != 0 or asset.data[shape + 90] != 0:
            raise GeometryError('expected one unskinned canopy mesh at the model root')
        material = asset.u64(model + 56) + 168 * asset.u16(shape + 82)
        textures = asset.material_textures(model, shape, entry.material)
        samplers = _dictionary_names(asset, asset.u64(material + 72))
        if len(samplers) != len(textures):
            raise GeometryError('canopy sampler and texture counts differ')
        bindings = dict(zip(samplers, textures))
        state = _render_state(asset, material)
        assign = asset.u64(material + 32)
        asset.extent(assign, 64, 'canopy shader assignment')
        names = tuple(asset.name(asset.u64(assign + i)) for i in (0, 8))
        if names != ('Park_UBER', 'park_uber'):
            raise GeometryError('unexpected canopy shader')
        attributes, shader_samplers, options = (
            _assignments(asset, asset.u64(assign + i), asset.u64(assign + i + 8)) for i in (16, 32, 48)
        )
        if (attributes.get('_u0') != '_u0'
                or any(options.get(key) != '0' for key in ('albed_texcoord', 'opacity_texcoord', 'tex_coord0_uv'))
                or any(shader_samplers.get(key) not in bindings for key in ('_op0', '_a0', '_ex0'))):
            raise GeometryError('unsupported canopy opacity or albedo binding')
        mesh = asset.u64(shape + 24)
        asset.extent(mesh, 56, 'canopy mesh')
        count = asset.u32(mesh + 44)
        geometry = asset.decode(_MODEL, entry.name, 0, with_texcoords=True) if count else None
        sections.append(CanopySection(
            entry.name, entry.material, geometry,
            *(bindings[shader_samplers[key]] for key in ('_op0', '_a0', '_ex0')),
            state['gsys_alpha_test_value'],
        ))
    if len(sections) != 2 or {section.material for section in sections} != _MATERIALS:
        raise GeometryError('expected the two authored canopy materials')
    return tuple(sections)


def _base_size(format_code, width, height):
    if format_code not in _FORMATS or not 0 < width <= 8192 or not 0 < height <= 8192 or width * height > 16 << 20:
        raise ValueError('unsupported canopy base mip layout')
    block_w, block_h, block_bytes = _FORMATS[format_code]
    return ((width + block_w - 1) // block_w) * ((height + block_h - 1) // block_h) * block_bytes


def decode_linear_base(format_code, width, height, data):
    from PIL import Image

    if len(data) != _base_size(format_code, width, height):
        raise ValueError('incorrect canopy base mip byte count')
    if format_code == 0x1D01:
        return Image.frombytes('L', (width, height), data, 'bcn', (4, 'BC4'))
    return Image.frombytes('RGBA', (width, height), data)


def load_canopy_maps(archive: Path, untiler: Path, sections):
    """Untile and decode unique base mips, keyed by their authored BNTX names."""
    formats = {}
    for section in sections:
        formats[section.opacity] = formats[section.grayscale_albedo] = 0x1D01
        formats[section.color_gradient] = 0x0B06
    found = {}
    for texture in find_textures(str(archive)):
        if texture.name not in formats:
            continue
        if texture.name in found or texture.format != formats[texture.name]:
            raise ValueError(f'unsupported or duplicate canopy map {texture.name}')
        found[texture.name] = texture
    if found.keys() != formats.keys():
        raise ValueError('one or more authored canopy maps were absent')
    return {name: _untile_base(texture, untiler) for name, texture in found.items()}


def pack_masked_preview(grayscale, opacity):
    """Use the original opacity grid and resample only the neutral RGB preview."""
    from PIL import Image

    if grayscale.mode != 'L' or opacity.mode != 'L':
        raise ValueError('expected single-channel grayscale albedo and opacity')
    intensity = grayscale.resize(opacity.size, Image.Resampling.BILINEAR)
    image = Image.merge('RGBA', (intensity, intensity, intensity, opacity))
    return Texture(image.width, image.height, image.tobytes())


def load_canopy_preview(archive: Path, untiler: Path):
    """Return local-slot NXS4 meshes, textures and a neutral preview report."""
    sections = read_canopy(archive)
    active = [item for item in sections if item.geometry is not None]
    if not active:
        raise GeometryError('no active canopy geometry')
    maps = load_canopy_maps(archive, untiler, active)
    meshes, textures, report = [], [], []
    for section in active:
        geometry = section.geometry
        alpha = maps[section.opacity]
        gray = maps[section.grayscale_albedo]
        meshes.append(Mesh(geometry.positions, geometry.indices, geometry.texcoords, len(textures),
                           section.alpha_cutoff))
        textures.append(pack_masked_preview(gray, alpha))
        report.append(dict(name=section.name, material=section.material, vertices=len(geometry.positions),
                           triangles=len(geometry.indices) // 3, uv='_u0', alpha_compare='gequal',
                           alpha_cutoff=section.alpha_cutoff, opacity=section.opacity, rgba_size=alpha.size,
                           grayscale_albedo=section.grayscale_albedo, grayscale_size=gray.size,
                           color_gradient=section.color_gradient))
    return meshes, textures, dict(model=_MODEL, sections=report,
                                  rgb_policy='neutral grayscale base mip, bilinear to opacity grid',
                                  omitted_empty=[section.name for section in sections if section.geometry is None])


def _untile_base(texture, untiler):
    width, height = texture.width, texture.height
    size = _base_size(texture.format, width, height)
    if (texture.tile_mode != 0 or texture.depth != 1 or texture.layers != 1 or texture.samples != 1
            or not 1 <= texture.levels <= 15 or texture.block_height_log2 > 5):
        raise ValueError(f'unsupported canopy texture layout for {texture.name}')
    offsets = [offset - texture.mip_offsets[0] for offset in texture.mip_offsets]
    tiled = texture.tiled()
    if offsets != sorted(set(offsets)) or offsets[-1] >= len(tiled) or len(tiled) != texture.image_size:
        raise ValueError(f'invalid canopy mip offsets or data for {texture.name}')
    private = Path(__file__).resolve().parents[3] / 'private'
    with TemporaryDirectory(dir=private) as directory:
        folder = Path(directory)
        source = folder / 'canopy.tiled.bin'
        params = folder / 'canopy.txt'
        source.write_bytes(tiled)
        params.write_text(f'{width} {height} 1 {texture.levels} {texture.block_w} {texture.block_h} '
                          f'{texture.bpb} {1 << texture.block_height_log2} {texture.format_name}\n'
                          + ' '.join(map(str, offsets)) + '\n', encoding='ascii')
        result = subprocess.run([str(untiler.resolve(strict=True)), str(source), str(params), str(folder)],
                                capture_output=True, text=True)
        if result.returncode:
            raise ValueError(f'could not untile {texture.name}: {result.stderr.strip() or result.stdout.strip()}')
        with (folder / 'canopy.linear.bin').open('rb') as stream:
            data = stream.read(size)
    return decode_linear_base(texture.format, width, height, data)
