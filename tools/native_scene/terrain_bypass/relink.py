"""Re-link a private player against a quiescent existing static Ninja build."""
import argparse
from ctypes import POINTER, WinDLL, byref, c_int, c_wchar_p
import json
from pathlib import Path
import shutil
import subprocess
import sys

here = Path(__file__).resolve().parent
repo = here.parents[2]
sys.path.insert(0, str(repo / "tools"))
from setup_acnh import msvc_env

COMPILER_RULES = ("CXX_COMPILER__acnh_unscanned_Release", "CXX_COMPILER__game_main_unscanned_Release")
LINK_RULE = "CXX_EXECUTABLE_LINKER__acnh_Release"
TARGET_SOURCE_PREFIXES = ("CMakeFiles/acnh.dir/", "CMakeFiles/game_main.dir/")


def windows_argv(text):
    parse = WinDLL("shell32").CommandLineToArgvW
    parse.argtypes = (c_wchar_p, POINTER(c_int))
    parse.restype = POINTER(c_wchar_p)
    free = WinDLL("kernel32").LocalFree
    free.argtypes = (POINTER(c_wchar_p),)
    free.restype = POINTER(c_wchar_p)
    count = c_int()
    items = parse(text.strip(), byref(count))
    if not items:
        raise ValueError("Bad Windows compiler or linker command")
    try:
        return [items[i] for i in range(count.value)]
    finally:
        free(items)


def compiler_args(entry, original, source, obj):
    command = windows_argv(entry["command"])
    skipped = ("/Yu", "/Fp", "/FI", "-clang:-M", "/Fo", "/Fd")
    flags = [arg for arg in command[1:] if not arg.startswith(skipped)
             and arg not in ("-c", "--", entry["file"])]
    return [command[0], *flags, f"-I{original.parent}", f"/Fo{obj}", "-c", str(source)]


def linker_args(cmd, base, exe, runtime_objects, guest_objects):
    prelude, rest = cmd.split(" -- ", 1)
    manifests = windows_argv(prelude.split(" --manifests ", 1)[1])
    tool, *original_args = windows_argv(rest.split(" && ", 1)[0])
    if Path(tool).name.lower() not in ("lld-link.exe", "link.exe"):
        raise ValueError(f"Unexpected executable linker in {tool}")
    seen = set()
    output_link_args = []
    for arg in original_args:
        if arg.lower().startswith(("/out:", "/implib:", "/pdb:", "/map")):
            continue
        item = (base / arg).resolve() if arg.lower().endswith(".obj") else None
        if item in runtime_objects:
            seen.add(item)
            arg = str(runtime_objects[item])
        output_link_args.append(arg)
    if seen != set(runtime_objects):
        raise ValueError("Some runtime replacement objects were missing from the link command")
    if guest_objects and not any(Path(item).name == "game_main.lib" for item in original_args):
        raise ValueError("Guest object replacement requires a static game_main archive")
    return [
        tool, *map(str, guest_objects), *output_link_args, f"/out:{exe}", f"/implib:{exe.with_suffix('.lib')}",
        f"/pdb:{exe.with_suffix('.pdb')}", "/manifest:embed", *(f"/manifestinput:{path}" for path in manifests)
    ]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--base", required=True, type=Path, help="Quiescent base build folder")
    parser.add_argument("--mapping", required=True, type=Path, help="JSON map of source filenames to replacement files")
    parser.add_argument("--output", required=True, type=Path, help="Private replacement executable")
    parser.add_argument("--plan", action="store_true", help="Inspect compiler/linker input without building")
    args = parser.parse_args()
    base = args.base.resolve()
    exe = args.output.resolve()
    if not exe.is_relative_to(repo / "private") or exe.suffix.lower() != ".exe":
        parser.error("The output must be an .exe under private/.")
    if exe.is_relative_to(base):
        parser.error("The output executable must be outside the base build.")
    mapping = json.loads(args.mapping.read_text(encoding="utf-8-sig"))
    if not isinstance(mapping, dict) or not mapping:
        parser.error("The mapping must be a nonempty JSON object.")
    ninja = repo / "private/venv/Scripts/ninja.exe"
    db = json.loads(subprocess.run([str(ninja), "-t", "compdb", "-x", LINK_RULE, *COMPILER_RULES],
                                   cwd=base, capture_output=True, check=True).stdout)
    build_objects = exe.parent / (exe.stem + "-obj")
    runtime_objects = {}
    guest_objects = []
    compiles = []
    for filename, replacement in mapping.items():
        target, = [entry for entry in db if Path(entry["file"]).name == filename
                  and entry.get("output", "").startswith(TARGET_SOURCE_PREFIXES)]
        source = Path(replacement).resolve()
        if not source.is_file():
            raise FileNotFoundError(source)
        original = (base / target["file"]).resolve()
        obj = build_objects / f"{filename}.obj"
        if target["output"].startswith(TARGET_SOURCE_PREFIXES[0]):
            runtime_objects[(base / target["output"]).resolve()] = obj
        else:
            guest_objects.append(obj)
        compiles.append((filename, compiler_args(target, original, source, obj)))
    link, = [entry for entry in db if entry.get("output") == "acnh.exe"]
    final = linker_args(link["command"], base, exe, runtime_objects, guest_objects)
    print(f"{len(runtime_objects)} runtime and {len(guest_objects)} guest replacements for {exe}", flush=True)
    if args.plan:
        return
    build_objects.mkdir(parents=True, exist_ok=True)
    env = msvc_env()
    for name, compile_cmd in compiles:
        print(f"Compiling {name}", flush=True)
        subprocess.run(compile_cmd, cwd=base, env=env, check=True)
    subprocess.run(final, cwd=base, env=env, check=True)
    for dll in base.glob("*.dll"):
        shutil.copy2(dll, exe.parent / dll.name)
    print(exe)


if __name__ == "__main__":
    main()
