"""Build local geometry for the seven largest verified selector-2 spans."""
import json

from verify_shape_joins import owned_shapes
from tools.native_scene.bfres_geometry import decode_geometry

MESHES = (
    ("FldUnit", "Base_0", "Base_0__mGrass", 358),
    ("FldUnitCliff", "Cliff5B_0", "GrassB__mGrass", 49),
    ("FldUnitCliff", "Cliff5B_0", "GrassT__mGrass", 49),
    ("FldUnitCliff", "Cliff5B_0", "CliffC__mCliff", 49),
    ("FldUnitRiver", "River5B_0", "GrassA__mGrass", 48),
    ("FldUnitRiver", "River5B_0", "RiverA__mRiver", 48),
    ("FldUnitRiver", "River8A_0", "River__mRiver", 40),
)


def generate_meshes(romfs, output):
    geometries = []
    known_models = {}
    declarations = []
    for slot, (archive, model, shape, members) in enumerate(MESHES):
        identity = (archive, model)
        if identity not in known_models:
            known_models[identity] = owned_shapes(romfs, identity)
        candidates = [(index_format, count, offset, digest)
                      for (index_format, count), entries in known_models[identity].items()
                      for name, _, mesh, offset, digest in entries if name == shape and mesh == 0]
        if len(candidates) != 1:
            raise ValueError(f"Cannot verify the native mesh section {archive}/{model}/{shape}")
        index_format, count, offset, digest = candidates[0]
        geometry = decode_geometry(romfs / f"Model/{archive}.Nin_NX_NVN.zs", "output.bfres", model, shape, 0)
        if count != len(geometry.indices):
            raise ValueError(f"Index count differs for the native mesh section {shape}")
        vertices = ",\n".join("    {" + ", ".join(component.hex() + "f" for component in p) + "}"
                               for p in geometry.positions)
        indices = ", ".join(map(str, geometry.indices))
        declarations.append(f"inline constexpr float mesh_positions_{slot}[][3] = {{\n{vertices}\n}};\n"
                            f"inline constexpr uint32_t mesh_indices_{slot}[] = {{{indices}}};")
        names = ", ".join(map(json.dumps, (archive, model)))
        geometries.append(f"    {{{names}, {index_format}, {count}, {offset}, {members}, 0x{digest:016x}ull, "
                          f"mesh_positions_{slot}, std::size(mesh_positions_{slot}), mesh_indices_{slot}}},")
    (output / "owned_depth_meshes.h").write_text(
        "#pragma once\n" + "\n".join(declarations) + "\ninline constexpr OwnedDepthMesh depth_meshes[] = {\n"
        + "\n".join(geometries) + "\n};\n", encoding="utf-8")
