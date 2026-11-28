"""Build the opt-in ACNH recorder idle experiment from a local Windows Release build."""
import argparse
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
BUILD = ROOT / "private/acnh/build"
OUTPUT = ROOT / "private/acnh-recorder-idle"
SOURCE = ROOT / "runtime/src/nvn/nvn_vk_defer.cpp"


def replace_once(text, old, new):
    if text.count(old) != 1:
        raise ValueError(f"Expected one Ninja anchor for {old!r}")
    return text.replace(old, new, 1)


def write_if_changed(path, text):
    if not path.is_file() or path.read_text(encoding="utf-8") != text:
        path.write_text(text, encoding="utf-8", newline="\n")


def overlay_source():
    staging = OUTPUT / "patch-input"
    staging.mkdir(exist_ok=True)
    staged = staging / SOURCE.name
    staged.write_text(SOURCE.read_text(encoding="utf-8"), encoding="utf-8", newline="\n")
    subprocess.run(["git", "apply", "--no-index", "--whitespace=nowarn", str(HERE / "runtime.patch")],
                   cwd=staging, env=dict(os.environ, GIT_CEILING_DIRECTORIES=str(OUTPUT)), check=True)
    target = OUTPUT / SOURCE.name
    write_if_changed(target, staged.read_text(encoding="utf-8"))
    return target


def ninja_path(path):
    return str(path).replace("\\", "/").replace("$", "$$").replace(" ", "$ ").replace(":", "$:")


def overlay_manifest(source):
    edges = (BUILD / "build.ninja").read_text(encoding="utf-8").split("\n\n")

    def edge(name):
        token = f"build {name}:"
        for entry in edges:
            lines = entry.splitlines()
            for i, line in enumerate(lines):
                rule = line.replace("\\", "/")
                if rule.startswith(token):
                    return "\n".join([rule, *lines[i + 1:]])
        raise ValueError(f"Missing Ninja build edge for {name}")

    out = f"../../{OUTPUT.name}"
    objdir = f"{out}/obj"
    obj = "CMakeFiles/acnh.dir/runtime/src/nvn/nvn_vk_defer.cpp.obj"
    overlay_obj = f"{objdir}/{SOURCE.name}.obj"
    compile_edge = edge(obj)
    head, fields = compile_edge.split("\n", 1)
    head = replace_once(head, ninja_path(SOURCE), ninja_path(source))
    head = replace_once(head, f"build {obj}:", f"build {overlay_obj}:")
    fields = replace_once(fields, "  INCLUDES = ", f'  INCLUDES = -I"{SOURCE.parent.as_posix()}" ')
    fields = re.sub(r"(?m)^  (OBJECT_DIR|OBJECT_FILE_DIR|TARGET_SUPPORT_DIR) = .+$",
                    lambda m: f"  {m[1]} = {objdir}", fields)
    fields = re.sub(r"(?m)^  TARGET_COMPILE_PDB = .+$", f"  TARGET_COMPILE_PDB = {objdir}/recorder.pdb", fields)
    fields = re.sub(r"(?m)^  TARGET_PDB = .+$", f"  TARGET_PDB = {out}/acnh.pdb", fields)
    fields = re.sub(r"(?m)^  DEP_FILE = .+$", f"  DEP_FILE = {overlay_obj}.d", fields)
    link = replace_once(edge("acnh.exe"), obj, overlay_obj)
    link = replace_once(link, "build acnh.exe:", f"build {out}/acnh.exe:")
    link = re.sub(r"(?m)^  (TARGET_(?:FILE|PDB|IMPLIB)) = (acnh\.(?:exe|pdb|lib))$",
                  lambda m: f"  {m[1]} = {out}/{m[2]}", link)
    link = re.sub(r"(?m)^  (OBJECT_DIR|TARGET_SUPPORT_DIR) = .+$",
                  lambda m: f"  {m[1]} = {objdir}", link)
    link = re.sub(r"(?m)^  RSP_FILE = .+$", f"  RSP_FILE = {objdir}/acnh.rsp", link)
    link = re.sub(r"(?m)^  POST_BUILD = .+$", "  POST_BUILD = cd .", link)
    if not all(f"  {key} = {out}/" in link for key in ("TARGET_FILE", "TARGET_PDB", "TARGET_IMPLIB")):
        raise ValueError("Link output paths differ from the supported CMake Ninja Release graph")
    manifest = OUTPUT / "recorder-idle.ninja"
    # Use the normal graph and its existing header dependency and command caches.
    write_if_changed(manifest, f"include build.ninja\n\n{head}\n{fields}\n\n{link}\n")
    return manifest, f"{out}/acnh.exe"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", action="store_true", help="compile and link the overlay")
    args = parser.parse_args()
    if sys.platform != "win32" or not (BUILD / "build.ninja").is_file():
        parser.error("Prepare the regular Windows ACNH build with tools/setup_acnh.py first.")
    cache = (BUILD / "CMakeCache.txt").read_text(encoding="utf-8")
    ninja = re.search(r"^CMAKE_MAKE_PROGRAM:[^=]+=(.+)$", cache, re.M)
    if not ninja or not re.search(r"^CMAKE_BUILD_TYPE:[^=]+=Release$", cache, re.M):
        parser.error("The regular build must be a Windows Ninja Release build.")
    if not all((BUILD / filename).is_file() for filename in ("acnh.exe", "SDL3.dll")):
        parser.error("Build the regular executable before building the experiment.")

    try:
        OUTPUT.mkdir(exist_ok=True)
        (OUTPUT / "obj").mkdir(exist_ok=True)
        manifest, target = overlay_manifest(overlay_source())
        command = [ninja[1], "-C", BUILD, "-f", manifest, target]
        env = os.environ
        if args.build:
            sys.path.insert(0, str(ROOT / "tools"))
            from setup_acnh import msvc_env

            env = msvc_env()
        else:
            command.insert(1, "-n")
        subprocess.run(command, check=True, env=env)
        if args.build:
            for dll in BUILD.glob("*.dll"):
                destination = OUTPUT / dll.name
                source_stat = dll.stat()
                destination_stat = destination.stat() if destination.exists() else None
                if not destination_stat or (source_stat.st_size, source_stat.st_mtime_ns) != (
                    destination_stat.st_size, destination_stat.st_mtime_ns
                ):
                    shutil.copy2(dll, destination)
            print(f"Experimental player: {OUTPUT / 'acnh.exe'}")
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        parser.exit(1, f"Could not build the experiment against this checkout: {error}\n")


if __name__ == "__main__":
    main()
