"""Build the opt-in ACNH visible-group experiment using a local Windows Release build."""
import argparse
from hashlib import sha256
import os
from pathlib import Path
import re
import shutil
from struct import iter_unpack
import subprocess
import sys

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
DATA = ROOT / "private/acnh"
BUILD = DATA / "build"
OUTPUT = ROOT / "private/acnh-visible-groups"
RUNTIME = ROOT / "runtime/src/nvn"
RUNTIME_FILES = (
    "nvn_binds.cpp", "nvn_cmd.cpp", "nvn_draw.cpp", "nvn_frames.cpp",
    "nvn_parallel.cpp", "nvn_queue.cpp", "nvn_replay.cpp",
)
BUILD_ID = bytes.fromhex("ff1d1c05670db6021c85b624a710b963").ljust(32, b"\0")
FINGERPRINTS = (
    (0x146B304, 40, "05e6775ff3b6b9bc3435b112ebe49d7fdf7c060e7d98ce77c7e35e0c29bf99ec"),
    (0x146B3B4, 84, "dfdeedeeba40801752e970ff6a164ff2d9ebceee6fceb1da81b7bc1a3ad1565e"),
    (0x380E16C, 36, "b8fafa73d915f726e1a6d8c195f2034d2d073e08673a9171957487940be37789"),
)


def replace_once(source, anchor, replacement):
    if source.count(anchor) != 1:
        raise ValueError(f"Expected one anchor: {anchor}")
    return source.replace(anchor, replacement, 1)


def verify_game():
    with (DATA / "exefs/main").open("rb") as source:
        header = source.read(0x60)
    if header[:4] != b"NSO0" or header[0x40:0x60] != BUILD_ID:
        raise ValueError("The experiment requires the verified ACNH 3.0.3 executable.")
    comparisons = []
    with (DATA / "analysis/main.bin").open("rb") as source:
        for start, size, digest in FINGERPRINTS:
            source.seek(start)
            region = source.read(size)
            if sha256(region).hexdigest() != digest:
                raise ValueError(f"ACNH instruction fingerprint differs at {start:#x}.")
            for index, (word,) in enumerate(iter_unpack("<I", region)):
                comparisons.append(f"ld<uint32_t>(base + {start + index * 4:#x}) == {word:#010x}u")
    return "    return " + " &&\n           ".join(comparisons) + ";\n"


def patch_guest(text):
    start = text.index("void main_0146B080(")
    end = text.index("\nvoid ", start + 1)
    scope = text[start:end]
    opening = "void main_0146B080(nx::CPU& NX_RESTRICT c) {"
    scope = replace_once(scope, opening, opening + "\n    nx::nvn::VisibleGuestEmitter visible_emitter(NXB);")
    for address, method in (("146b328", "bind"), ("146b404", "call")):
        line, = (line for line in scope.splitlines() if f"x30 = NXB + 0x{address}ull;" in line)
        scope = replace_once(scope, line, replace_once(
            line, "nx::call(c, t);", f"if (!visible_emitter.{method}(c, t)) nx::call(c, t);"))
    return '#include "visible_guest.h"\n' + text[:start] + scope + text[end:]


def write_if_changed(path, text):
    if not path.is_file() or path.read_text(encoding="utf-8") != text:
        path.write_text(text, encoding="utf-8", newline="\n")


def generate_sources():
    guard = verify_game()
    generated = OUTPUT / "generated"
    staged_runtime = OUTPUT / "patch-input"
    generated.mkdir(parents=True, exist_ok=True)
    staged_runtime.mkdir(exist_ok=True)
    for filename in RUNTIME_FILES:
        # Git apply reads native source as LF, independent of checkout CRLF settings.
        (staged_runtime / filename).write_text((RUNTIME / filename).read_text(encoding="utf-8"),
                                               encoding="utf-8", newline="\n")
    env = dict(os.environ, GIT_CEILING_DIRECTORIES=str(OUTPUT))
    subprocess.run(["git", "apply", "--no-index", "--whitespace=nowarn", str(HERE / "runtime.patch")],
                   cwd=staged_runtime, env=env, check=True)
    sources = {}
    for filename in RUNTIME_FILES:
        src = RUNTIME / filename
        dst = generated / filename
        write_if_changed(dst, (staged_runtime / filename).read_text(encoding="utf-8"))
        sources[src] = dst
    guest = DATA / "gen/main/code_427.cpp"
    dst = generated / guest.name
    write_if_changed(dst, patch_guest(guest.read_text(encoding="utf-8")))
    sources[guest] = dst
    write_if_changed(generated / "visible_guard.inc", guard)
    return sources


def ninja_path(path):
    return str(path).replace("\\", "/").replace("$", "$$").replace(" ", "$ ").replace(":", "$:")


def ninja_manifest(sources):
    edges = (BUILD / "build.ninja").read_text(encoding="utf-8").split("\n\n")

    def edge(name):
        token = "build " + name + ":"
        for entry in edges:
            lines = entry.splitlines()
            for index, line in enumerate(lines):
                if line.startswith("build "):
                    rule = line.replace("\\", "/")
                    if rule.startswith(token):
                        return "\n".join([rule, *lines[index + 1:]])
        raise ValueError(f"Missing Ninja build edge for {name}")

    out = "../.." + "/" + OUTPUT.name
    obj_dir = out + "/obj"
    obj_dir_win = obj_dir.replace("/", "\\")
    target = out + "/acnh.exe"
    link = edge("acnh.exe")
    commands = ["include build.ninja"]
    for src, dst in sources.items():
        guest = src.name == "code_427.cpp"
        role = "game_main" if guest else "acnh"
        obj = f"CMakeFiles/{role}.dir/{src.relative_to(ROOT).as_posix()}.obj"
        obj_out = f"{obj_dir}/{src.name}.obj"
        command = replace_once(edge(obj), ninja_path(src), ninja_path(dst))
        command = command.replace(obj, obj_out).replace(obj.replace("/", "\\"), obj_out.replace("/", "\\"))
        includes = (HERE, dst.parent, src.parent, ROOT / "runtime/src", RUNTIME)
        command = replace_once(command, "  INCLUDES = ", "  INCLUDES = " +
                               " ".join(f'-I"{path.as_posix()}"' for path in includes) + " ")
        command = re.sub(r"^  (OBJECT_DIR|OBJECT_FILE_DIR|TARGET_SUPPORT_DIR|TARGET_COMPILE_PDB) = .+$",
                         lambda match: f"  {match[1]} = {obj_dir_win}\\", command, flags=re.M)
        command = re.sub(r"^  TARGET_PDB = .+$", lambda _: f"  TARGET_PDB = {obj_dir_win}\\{role}.pdb",
                         command, flags=re.M)
        commands.append(command)
        if guest:
            anchor = "build acnh.exe: CXX_EXECUTABLE_LINKER__acnh_Release "
            link = replace_once(link, anchor, anchor + obj_out + " ")
        else:
            link = replace_once(link, obj, obj_out)
    link = replace_once(link, "build acnh.exe:", "build " + target + ":")
    for suffix in ("exe", "pdb", "lib"):
        link = re.sub(r"(?m)^(  TARGET_(?:FILE|PDB|IMPLIB) = )acnh\." + suffix + "$",
                      r"\g<1>" + out + "/acnh." + suffix, link)
    link = re.sub(r"^  (OBJECT_DIR|TARGET_SUPPORT_DIR|TARGET_COMPILE_PDB) = .+$",
                  lambda match: f"  {match[1]} = {obj_dir_win}", link, flags=re.M)
    link = re.sub(r"^  RSP_FILE = .+$", lambda _: f"  RSP_FILE = {obj_dir_win}\\acnh.rsp", link, flags=re.M)
    link = re.sub(r"^  POST_BUILD = .*$", "  POST_BUILD = cd .", link, flags=re.M)
    manifest = OUTPUT / "visible-groups.ninja"
    write_if_changed(manifest, "\n\n".join([*commands, link, ""]))
    return manifest, target


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", action="store_true", help="compile and link after preparing the overlay")
    args = parser.parse_args()
    if sys.platform != "win32" or not (BUILD / "build.ninja").is_file():
        parser.error("Prepare the normal Windows ACNH Release build with tools/setup_acnh.py first.")
    cache = (BUILD / "CMakeCache.txt").read_text(encoding="utf-8")
    ninja = re.search(r"^CMAKE_MAKE_PROGRAM:[^=]+=(.+)$", cache, re.M)
    if not ninja or not re.search(r"^CMAKE_BUILD_TYPE:[^=]+=Release$", cache, re.M):
        parser.error("The default local build must be configured for Release with Ninja.")
    if args.build and not (BUILD / "SDL3.dll").is_file():
        parser.error("Build the regular executable first so the runtime DLLs are available.")

    try:
        manifest, target = ninja_manifest(generate_sources())
    except (OSError, ValueError, StopIteration, subprocess.CalledProcessError) as error:
        parser.exit(1, f"Could not prepare the experiment against this checkout: {error}\n")
    print(f"Prepared the local overlay in {OUTPUT}", flush=True)
    command = [ninja[1], "-C", BUILD, "-f", manifest, target]
    if not args.build:
        subprocess.run([*command, "-n"], check=True)
        return
    sys.path.insert(0, str(ROOT / "tools"))
    from setup_acnh import msvc_env

    (OUTPUT / "obj").mkdir(exist_ok=True)
    subprocess.run(command, check=True, env=msvc_env())
    for dll in BUILD.glob("*.dll"):
        shutil.copy2(dll, OUTPUT / dll.name)


if __name__ == "__main__":
    main()
