"""Decode local position/index streams from little-endian Nintendo Switch BFRES 9."""

from array import array
from collections.abc import Collection, Iterator
from dataclasses import dataclass
from math import isfinite
from pathlib import Path
from struct import Struct, error as StructError
import subprocess

from tools.maxwell import containers

Point = tuple[float, float, float]
_U16 = Struct("<H")
_U32 = Struct("<I")
_U64 = Struct("<Q")
_F32 = Struct("<f")
_BOX = Struct("<6f")
_POSITION_FORMATS = {0x0515: (Struct("<4e"), None), 0x0518: (Struct("<3f"), None)}
_TEXCOORD_FORMATS = {0x0109: (Struct("<2B"), 255), 0x0209: (Struct("<2b"), 127),
                     0x0112: (Struct("<2H"), 65535), 0x0212: (Struct("<2h"), 32767),
                     0x0512: (Struct("<2e"), None), 0x0517: (Struct("<2f"), None)}
_INDEX_FORMATS = {0: Struct("<B"), 1: _U16, 2: _U32}


class GeometryError(ValueError):
    """An absent, invalid, or unsupported local geometry resource."""


@dataclass(frozen=True, slots=True)
class BoundingBox:
    center: Point
    extent: Point


@dataclass(frozen=True, slots=True)
class Geometry:
    positions: tuple[Point, ...]
    indices: array
    material: str
    bounds: tuple[Point, Point]
    stored_boxes: tuple[BoundingBox, ...]
    stored_radius: float | None
    texcoords: tuple[tuple[float, float], ...] = ()
    texture_names: tuple[str, ...] = ()


@dataclass(frozen=True, slots=True)
class Section:
    name: str
    material: str
    mesh_count: int


def _resource_member(path: Path, member: str | None) -> bytes:
    try:
        raw = path.read_bytes()
    except OSError as error:
        raise GeometryError(f"Cannot read BFRES archive {path.name!r}") from error
    if path.suffix.lower() == ".zs":
        try:
            import zstandard
        except ImportError:
            try:
                raw = subprocess.run(["zstd", "-dc", "--", str(path.resolve())], capture_output=True, check=True).stdout
            except (OSError, subprocess.CalledProcessError) as error:
                raise GeometryError(f"Cannot decompress BFRES archive {path.name!r} with zstd") from error
        else:
            try:
                raw = zstandard.ZstdDecompressor().decompress(raw, max_output_size=1 << 31)
            except zstandard.ZstdError as error:
                raise GeometryError(f"Malformed Zstandard archive {path.name!r}") from error
    if raw.startswith(b"FRES"):
        if member not in (None, path.name.removesuffix(".zs")):
            raise GeometryError(f"BFRES member {member!r} was not found")
        return raw
    if not raw.startswith(b"SARC") or raw[6:8] != b"\xff\xfe":
        raise GeometryError("Expected a little-endian SARC or a standalone BFRES")
    if not member:
        raise GeometryError("A SARC member name is required")
    try:
        members = containers.sarc_files(raw, 0)
    except (StructError, IndexError, UnicodeError) as error:
        raise GeometryError("Malformed SARC member table") from error
    match = [(start, size) for name, start, size in members if name == member]
    if len(match) != 1:
        raise GeometryError(f"Expected one BFRES member named {member!r}")
    start, size = match[0]
    if start < _U32.unpack_from(raw, 12)[0] or size <= 0 or start + size > len(raw):
        raise GeometryError("SARC member is outside the archive data")
    return raw[start:start + size]


class _Bfres:
    def __init__(self, data: bytes):
        self.data = data

    def extent(self, offset: int, size: int, label: str) -> None:
        if offset < 0 or size < 0 or offset + size > len(self.data):
            raise GeometryError(f"{label} is outside the BFRES member")

    def u16(self, offset: int) -> int:
        return _U16.unpack_from(self.data, offset)[0]

    def u32(self, offset: int) -> int:
        return _U32.unpack_from(self.data, offset)[0]

    def u64(self, offset: int) -> int:
        return _U64.unpack_from(self.data, offset)[0]

    def name(self, offset: int) -> str:
        self.extent(offset, 2, "string length")
        size = self.u16(offset)
        self.extent(offset, size + 3, "string")
        if not size or self.data[offset + 2 + size] != 0:
            raise GeometryError("Invalid BFRES string")
        return self.data[offset + 2:offset + 2 + size].decode("utf-8")

    def named_record(self, offset: int, count: int, stride: int, kind: bytes, name: str) -> int:
        label = "model" if kind == b"FMDL" else "shape"
        self.extent(offset, count * stride, f"{label} table")
        found = None
        for i in range(count):
            entry = offset + i * stride
            if self.data[entry:entry + 4] != kind:
                raise GeometryError(f"Unexpected BFRES {label} table layout")
            if self.name(self.u64(entry + 8)) == name:
                if found is not None:
                    raise GeometryError(f"Duplicate BFRES {label} {name!r}")
                found = entry
        if found is None:
            raise GeometryError(f"BFRES {label} {name!r} was not found")
        return found

    def gpu_sections(self) -> tuple[tuple[int, int], tuple[int, int]]:
        rlt = self.u32(0x18)
        self.extent(rlt, 16 + 3 * 24, "GPU relocation sections")
        if self.data[rlt:rlt + 4] != b"_RLT" or self.u32(rlt + 4) != rlt or self.u32(rlt + 8) < 3:
            raise GeometryError("Unsupported BFRES relocation table")
        regions = []
        for i, label in ((1, "index"), (2, "vertex")):
            entry = rlt + 16 + i * 24
            start, size = self.u32(entry + 8), self.u32(entry + 12)
            self.extent(start, size, f"{label} GPU section")
            if not start or not size:
                raise GeometryError(f"Missing {label} GPU section")
            regions.append((start, start + size))
        if regions[0][1] > regions[1][0]:
            raise GeometryError("Overlapping BFRES GPU sections")
        return regions[0], regions[1]

    def vertex_stream(self, offset, gpu, region, semantic, label, formats, components):
        self.extent(offset, 88, "vertex header")
        if self.data[offset:offset + 4] != b"FVTX":
            raise GeometryError("Invalid BFRES vertex header")
        attribs, sizes, strides = (self.u64(offset + field) for field in (8, 48, 56))
        count = self.u32(offset + 80)
        attrib_count, stream_count = self.data[offset + 76:offset + 78]
        self.extent(attribs, attrib_count * 16, "vertex attributes")
        self.extent(sizes, stream_count * 16, "vertex stream sizes")
        self.extent(strides, stream_count * 16, "vertex stream strides")
        fields = [entry for entry in range(attribs, attribs + attrib_count * 16, 16)
                  if self.name(self.u64(entry)) == semantic]
        if len(fields) != 1 or not count:
            raise GeometryError(f"Expected one nonempty BFRES {label} stream")
        attr = fields[0]
        encoding = int.from_bytes(self.data[attr + 8:attr + 10], "big")
        if encoding not in formats:
            raise GeometryError(f"Unsupported BFRES {label} format 0x{encoding:04x}")
        fmt, divisor = formats[encoding]
        field, stream = self.u16(attr + 12), self.u16(attr + 14)
        if stream >= stream_count:
            raise GeometryError(f"{label.capitalize()} stream index is outside the vertex header")

        cursor = gpu + self.u32(offset + 72)
        for i in range(stream + 1):
            start = (cursor + 7) & ~7
            size = self.u32(sizes + 16 * i)
            cursor = start + size
            if start < region[0] or cursor > region[1]:
                raise GeometryError("Vertex stream is outside its GPU section")
        stride = self.u32(strides + 16 * stream)
        if field + fmt.size > stride or (count - 1) * stride + field + fmt.size > size:
            raise GeometryError(f"{label.capitalize()} attribute exceeds its vertex stride or stream")
        values = []
        for i in range(count):
            entry = fmt.unpack_from(self.data, start + field + i * stride)[:components]
            if divisor is not None:
                entry = tuple(max(-1.0, component / divisor) for component in entry)
            if not all(map(isfinite, entry)):
                raise GeometryError(f"Nonfinite local {label} in BFRES")
            values.append(entry)
        return tuple(values)

    def triangles(self, mesh: int, vertex_count: int, gpu: int, region: tuple[int, int]) -> array:
        if self.u32(mesh + 36) != 3:
            raise GeometryError("Unsupported BFRES topology, expected a triangle list")
        encoding = self.u32(mesh + 40)
        fmt = _INDEX_FORMATS.get(encoding)
        if fmt is None:
            raise GeometryError(f"Unsupported BFRES index format 0x{encoding:x}")
        count, first_vertex = self.u32(mesh + 44), self.u32(mesh + 48)
        if not count or count % 3:
            raise GeometryError("Incomplete BFRES triangle list")
        cap = self.u64(mesh + 24)
        self.extent(cap, 4, "mesh storage size")
        start = gpu + self.u32(mesh + 32)
        length = count * fmt.size
        if length > self.u32(cap) or start < region[0] or start + length > region[1]:
            raise GeometryError("Index stream is outside its GPU section")
        indices = array("I")
        if indices.itemsize != 4:
            raise GeometryError("This host has no 32-bit unsigned int array")
        for (value,) in fmt.iter_unpack(memoryview(self.data)[start:start + length]):
            index = value + first_vertex
            if index >= vertex_count:
                raise GeometryError("BFRES index exceeds the vertex count")
            indices.append(index)
        return indices

    def stored_bounds(self, shape: int, meshes: int, mesh_index: int) -> tuple[tuple[BoundingBox, ...], float | None]:
        """Read authored boxes and radius without assuming the runtime sphere uses them."""
        mesh = meshes + mesh_index * 56
        box_start, radius_start = self.u64(shape + 56), self.u64(shape + 64)
        boxes = []
        radius = None
        if box_start:
            boxes_before = sum(self.u16(meshes + 56 * i + 52) + 1 for i in range(mesh_index))
            first_box = box_start + boxes_before * _BOX.size
            byte_count = (self.u16(mesh + 52) + 1) * _BOX.size
            self.extent(first_box, byte_count, "mesh bounding boxes")
            for x, y, z, ex, ey, ez in _BOX.iter_unpack(memoryview(self.data)[first_box:first_box + byte_count]):
                if not all(map(isfinite, (x, y, z, ex, ey, ez))) or min(ex, ey, ez) < 0:
                    raise GeometryError("Invalid authored BFRES bounding box")
                boxes.append(BoundingBox((x, y, z), (ex, ey, ez)))
        if radius_start:
            radius_offset = radius_start + mesh_index * _F32.size
            self.extent(radius_offset, _F32.size, "mesh bounding radius")
            (radius,) = _F32.unpack_from(self.data, radius_offset)
            if not isfinite(radius) or radius < 0:
                raise GeometryError("Invalid authored BFRES bounding radius")
        return tuple(boxes), radius

    def model_table(self) -> tuple[int, int]:
        self.extent(0, 0xde, "file header")
        if self.data[:4] != b"FRES" or self.data[12:14] != b"\xff\xfe" or self.u32(8) != 0x00090000:
            raise GeometryError("Expected a little-endian Switch BFRES 9 member")
        if self.u32(0x1c) != len(self.data):
            raise GeometryError("BFRES file size does not match the member length")
        return self.u64(0x28), self.u16(0xdc)

    def model(self, model_name: str) -> int:
        start, count = self.model_table()
        return self.named_record(start, count, 120, b"FMDL", model_name)

    def model_names(self) -> tuple[str, ...]:
        start, count = self.model_table()
        self.extent(start, count * 120, "model table")
        names = []
        for index in range(count):
            model = start + index * 120
            if self.data[model:model + 4] != b"FMDL":
                raise GeometryError("Unexpected BFRES model table layout")
            names.append(self.name(self.u64(model + 8)))
        if len(set(names)) != count:
            raise GeometryError("Duplicate BFRES models")
        return tuple(names)

    def material(self, model: int, shape: int) -> str:
        material_index = self.u16(shape + 82)
        count = self.u16(model + 108)
        dictionary = self.u64(model + 72) or self.u64(model + 64)
        self.extent(dictionary, 24 + count * 16, "material dictionary")
        if not dictionary or self.u32(dictionary + 4) != count or material_index >= count:
            raise GeometryError("Invalid BFRES material dictionary or index")
        return self.name(self.u64(dictionary + 32 + material_index * 16))

    def material_textures(self, model, shape, expected_name):
        material = self.u64(model + 56) + self.u16(shape + 82) * 168
        self.extent(material, 168, "material record")
        if self.data[material:material + 4] != b"FMAT" or self.name(self.u64(material + 8)) != expected_name:
            raise GeometryError("BFRES material name differs from the material table")
        count = self.data[material + 157]
        names = self.u64(material + 48)
        self.extent(names, count * 8, "material texture names")
        if count and not names:
            raise GeometryError("Missing BFRES material texture names")
        return tuple(self.name(self.u64(names + index * 8)) for index in range(count))

    def sections(self, model_name: str) -> tuple[Section, ...]:
        model = self.model(model_name)
        start, count = self.u64(model + 40), self.u16(model + 106)
        self.extent(start, count * 96, "shape table")
        sections = []
        for index in range(count):
            shape = start + index * 96
            if self.data[shape:shape + 4] != b"FSHP":
                raise GeometryError("Unexpected BFRES shape record")
            sections.append(Section(self.name(self.u64(shape + 8)), self.material(model, shape), self.data[shape + 91]))
        return tuple(sections)

    def decode(self, model_name: str, shape_name: str, mesh_index: int, with_texcoords: bool) -> Geometry:
        model = self.model(model_name)
        shape = self.named_record(self.u64(model + 40), self.u16(model + 106), 96, b"FSHP", shape_name)
        mesh_count = self.data[shape + 91]
        if not isinstance(mesh_index, int) or not 0 <= mesh_index < mesh_count:
            raise GeometryError(f"BFRES mesh index {mesh_index!r} is outside the shape")
        meshes = self.u64(shape + 24)
        self.extent(meshes, mesh_count * 56, "mesh table")
        material = self.material(model, shape)

        index_region, vertex_region = self.gpu_sections()
        pool = self.u64(0xb0)
        self.extent(pool, 16, "GPU buffer info")
        gpu = self.u64(pool + 8)
        if gpu != index_region[0]:
            raise GeometryError("Unexpected BFRES GPU buffer base")
        vertices = self.u64(shape + 16)
        points = self.vertex_stream(vertices, gpu, vertex_region, "_p0", "position", _POSITION_FORMATS, 3)
        indices = self.triangles(meshes + mesh_index * 56, len(points), gpu, index_region)
        xs, ys, zs = zip(*points)
        boxes, radius = self.stored_bounds(shape, meshes, mesh_index)
        texcoords = ()
        if with_texcoords:
            texcoords = self.vertex_stream(vertices, gpu, vertex_region, "_u0", "texcoord", _TEXCOORD_FORMATS, 2)
        texture_names = self.material_textures(model, shape, material) if with_texcoords else ()
        return Geometry(points, indices, material,
                        ((min(xs), min(ys), min(zs)), (max(xs), max(ys), max(zs))), boxes, radius,
                        texcoords, texture_names)


def decode_geometry(archive: str | Path, member: str | None, model: str, shape: str,
                    mesh_index: int = 0, *, with_texcoords: bool = False) -> Geometry:
    """Return XYZ in asset-local units and flat uint32 indices in source winding order."""
    try:
        return _Bfres(_resource_member(Path(archive), member)).decode(model, shape, mesh_index, with_texcoords)
    except (StructError, UnicodeError) as error:
        raise GeometryError("Malformed BFRES record") from error


def model_sections(archive: str | Path, member: str | None, model: str) -> tuple[Section, ...]:
    """List mesh sections and their authored materials in model order."""
    try:
        return _Bfres(_resource_member(Path(archive), member)).sections(model)
    except (StructError, UnicodeError) as error:
        raise GeometryError("Malformed BFRES record") from error


def decode_single_mesh_sections(archive: str | Path, member: str | None,
                                materials: Collection[str]) -> Iterator[tuple[str, Section, Geometry]]:
    """Decode sections with the requested materials in the member's original model and shape order."""
    try:
        resource = _Bfres(_resource_member(Path(archive), member))
        for model in resource.model_names():
            for section in resource.sections(model):
                if section.mesh_count == 1 and section.material in materials:
                    yield model, section, resource.decode(model, section.name, 0, False)
    except (StructError, UnicodeError) as error:
        raise GeometryError("Malformed BFRES record") from error
