"""Compile owned shaders and the verified local Base_0 mesh for the private splice."""
from pathlib import Path
import subprocess
import sys

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
sys.path.insert(0, str(ROOT))
from tools.native_scene.bfres_geometry import decode_geometry
from authored_config import wave_bytes
from depth_meshes import generate_meshes


def generate_assets(game, output):
    generate_meshes(game / "romfs", output)
    mesh = decode_geometry(game / "romfs/Model/FldUnit.Nin_NX_NVN.zs",
                           "output.bfres", "Base_0", "Base_0__mGrass", 0)
    if len(mesh.indices) != 6 or len(mesh.positions) > 64:
        raise ValueError("Unexpected Base_0 position or index stream")
    vertices = ",\n".join("    {" + ", ".join(value.hex() + "f" for value in vertex) + "}"
                          for vertex in mesh.positions)
    indices = ", ".join(map(str, mesh.indices))
    (output / "owned_geometry.h").write_text(
        f"#pragma once\ninline constexpr float positions[][3] = {{\n{vertices}\n}};\n"
        f"inline constexpr uint32_t indices[] = {{{indices}}};\n", encoding="utf-8")
    wave = wave_bytes(game)
    bits = ", ".join(f"0x{int.from_bytes(wave[i:i + 4], 'little'):08x}u" for i in range(0, len(wave), 4))
    (output / "authored_wave.h").write_text(
        f"#pragma once\ninline constexpr std::array<uint32_t, 4> packaged_wave{{{bits}}};\n", encoding="utf-8")
    glslang = ROOT / "private/third_party/glslang-16.6.0/bin/glslang.exe"
    shaders = {
        "terrain_vert_spv": HERE.parent / "terrain.vert",
        "terrain_frag_spv": HERE / "terrain_color.frag",
    }
    for name, source in shaders.items():
        subprocess.run([str(glslang), "--target-env", "vulkan1.0", "--vn", name,
                        "-o", str(output / f"{name}.h"), str(source)], check=True)
    subprocess.run([str(glslang), "--target-env", "vulkan1.0", "-DNATIVE_SCENE_STANDALONE_DRUM=1",
                    "--vn", "terrain_drum_vert_spv", "-o", str(output / "terrain_drum_vert_spv.h"),
                    str(ROOT / "tools/native_scene/terrain.vert")], check=True)
