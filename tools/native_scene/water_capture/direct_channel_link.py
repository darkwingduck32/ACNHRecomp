"""Relink the private direct-channel composition, reusing verified parent objects."""
from argparse import ArgumentParser
from hashlib import sha256
import json
from pathlib import Path
import re
import shutil
import subprocess

from ..terrain_bypass.relink import (COMPILER_RULES, LINK_RULE, TARGET_SOURCE_PREFIXES, compiler_args, linker_args, msvc_env)
from .direct_channel_overlay import AO_MAP, EXTERNAL_MAP, PRIVATE


INCLUDES = re.compile(r'^\s*#\s*include\s+"([^"\r\n]+)"', re.MULTILINE)


def includes(source):
    pending, found = [source], set()
    while pending:
        file = pending.pop()
        if file in found or not file.is_file():
            continue
        found.add(file)
        for name in INCLUDES.findall(file.read_text(encoding='utf-8')):
            pending.append((file.parent / name).resolve())
    return {file: sha256(file.read_bytes()).hexdigest() for file in found}


def current_object(obj, executable, source, dependency_check=None):
    if not obj.is_file() or not executable.is_file():
        return None
    dependencies = includes(source)
    when = obj.stat().st_mtime_ns
    if when > executable.stat().st_mtime_ns or any(file.stat().st_mtime_ns > when for file in dependencies):
        return None
    if dependency_check:
        # The parent used this older object only when the quoted generated inputs agreed.
        other = includes(dependency_check)
        if (any(not file.is_relative_to(source.parent) for file in dependencies) or
                any(not file.is_relative_to(dependency_check.parent) for file in other)):
            return None
        source_bytes = {file.relative_to(source.parent): digest for file, digest in dependencies.items()}
        other_bytes = {file.relative_to(dependency_check.parent): digest for file, digest in other.items()}
        if source_bytes != other_bytes:
            return None
    return obj


def load_paths(map_file):
    return {name: Path(path).resolve() for name, path in json.loads(map_file.read_text(encoding='utf-8')).items()}


def reuse_objects(sources, roles):
    external_map, ao_map = load_paths(EXTERNAL_MAP), load_paths(AO_MAP)
    external = EXTERNAL_MAP.parent.parent
    ao = AO_MAP.parent.parent / 'player'
    log = (external / 'relink.log').read_bytes()
    text = log.decode('utf-16' if log.startswith(b'\xff\xfe') else 'utf-8', errors='replace')
    fresh = set(re.findall(r'^Compiling (\S+)', text, re.MULTILINE))
    older = (('native-island-minimap-geography', 'objects'), ('native-island-minimap', 'native-island-minimap-obj'))
    legacy = [(PRIVATE / name, objects, load_paths(PRIVATE / name / 'overlay/mapping.json')) for name, objects in older
              if (PRIVATE / name / 'overlay/mapping.json').is_file()]
    result = {}
    for name, source in sources.items():
        role = roles[name]['parent']
        if role == 'ao' and source == ao_map[name]:
            candidate = current_object(ao / 'wave-ao-obj' / f'{name}.obj', ao / 'wave-ao.exe', source)
        elif role == 'external' and source == external_map[name]:
            binary = external / 'native-island-direct-channel.exe'
            candidate = None
            if name in fresh:
                candidate = current_object(external / 'objects' / f'{name}.obj', binary, source)
            else:
                for previous, objects, original in legacy:
                    obj = previous / objects / f'{name}.obj'
                    if obj.is_file():
                        candidate = current_object(obj, binary, original[name], source)
                        break  # Follow the prior player's exact object selection.
        else:
            candidate = None
        if candidate:
            result[name] = candidate
    return result


def link(base, overlay, executable, plan):
    if (not all(file.is_relative_to(PRIVATE) for file in (base, overlay, executable)) or
            executable.suffix.lower() != '.exe' or executable.exists()):
        raise ValueError('Choose a new private executable and generated overlay')
    sources = load_paths(overlay / 'mapping.json')
    roles = json.loads((overlay / 'build-inputs.json').read_text(encoding='utf-8'))
    for name, source in sources.items():
        if not source.is_relative_to(PRIVATE) or sha256(source.read_bytes()).hexdigest() != roles[name]['sha256']:
            raise ValueError(f'Generated build input changed for {name}')
    reuse = reuse_objects(sources, roles)
    ninja = PRIVATE / 'venv/Scripts/ninja.exe'
    db = json.loads(subprocess.check_output([str(ninja), '-t', 'compdb', '-x', LINK_RULE, *COMPILER_RULES], cwd=base))
    objects = executable.parent / f'{executable.stem}-obj'
    runtime, guest, compile_jobs = {}, [], []
    for name, source in sources.items():
        entry, = (item for item in db if Path(item['file']).name == name and
                  item.get('output', '').startswith(TARGET_SOURCE_PREFIXES))
        obj = reuse.get(name)
        if obj is None:
            obj = objects / f'{name}.obj'
            compile_jobs.append((name, compiler_args(entry, (base / entry['file']).resolve(), source, obj)))
        if entry['output'].startswith(TARGET_SOURCE_PREFIXES[0]):
            runtime[(base / entry['output']).resolve()] = obj
        else:
            guest.append(obj)
    item, = (entry for entry in db if entry.get('output') == 'acnh.exe')
    command = linker_args(item['command'], base, executable, runtime, guest)
    print(f'Reusing {len(reuse)} parent objects. Compiling {len(compile_jobs)} objects.', flush=True)
    for name, _ in compile_jobs:
        print(f'Compile {name}', flush=True)
    if plan:
        return
    objects.mkdir(parents=True, exist_ok=True)
    env = msvc_env()
    for _, compile_command in compile_jobs:
        subprocess.run(compile_command, cwd=base, env=env, check=True)
    subprocess.run(command, cwd=base, env=env, check=True)
    shutil.copyfile(EXTERNAL_MAP.parent.parent / 'SDL3.dll', executable.parent / 'SDL3.dll')
    print(executable)


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('--base', type=Path, default=PRIVATE / 'handoff-camera/static-build')
    parser.add_argument('--overlay', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--plan', action='store_true')
    args = parser.parse_args()
    try:
        link(args.base.resolve(), args.overlay.resolve(), args.output.resolve(), args.plan)
    except (OSError, KeyError, ValueError, subprocess.CalledProcessError) as error:
        parser.error(str(error))


if __name__ == '__main__':
    main()
