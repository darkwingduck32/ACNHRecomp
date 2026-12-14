#!/usr/bin/env python3
"""Export an audited SPIR-V inventory as individually compilable Vulkan GLSL stages."""

import argparse
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
import csv
import json
import os
from pathlib import Path
import re
import shutil
from struct import unpack
import subprocess
from tempfile import TemporaryDirectory

from containers import output_allowed


STAGES = {
    'vertex': 'vert',
    'tessellationcontrol': 'tesc',
    'tessellationevaluation': 'tese',
    'geometry': 'geom',
    'fragment': 'frag',
    'compute': 'comp',
}
VERIFIED = {'ok', 'ok-retry'}


def read_inventory(summary, supplemental):
    with summary.with_name('results.tsv').open(encoding='utf-8-sig', newline='') as stream:
        rows = list(csv.DictReader(stream, delimiter='\t'))
    headline = summary.read_text(encoding='utf-8-sig').splitlines()[0]
    counts = re.fullmatch(
        r'blocks (\d+) \(stages using them: (\d+)\), .*spirv-val --target-env (vulkan1\.[0-4])',
        headline,
    )
    if counts is None:
        raise ValueError(f'Unrecognized inventory summary: {headline}')
    blocks, references, target = counts.groups()
    hashes = {row['hash'] for row in rows}
    if not rows or len(rows) != len(hashes) or len(rows) != int(blocks):
        raise ValueError(f'{summary} and results.tsv disagree on distinct shader count')
    if sum(int(row['stages_using']) for row in rows) != int(references):
        raise ValueError(f'{summary} and results.tsv disagree on stage references')
    for row in rows:
        if not re.fullmatch(r'[0-9a-f]{16}', row['hash']) or row['stage'] not in STAGES:
            raise ValueError(f"Invalid shader identity or stage: {row['hash']} ({row['stage']})")
        if row['status'] not in VERIFIED:
            raise ValueError(f"Inventory contains an unvalidated shader: {row['hash']} ({row['status']})")

    report = json.loads(supplemental.read_text(encoding='utf-8-sig'))
    if report['errors']:
        raise ValueError(f'Supplemental scan reported {len(report["errors"])} errors')
    if report['new_distinct_total'] or report['new_distinct_by_stage']:
        raise ValueError('Add the new supplemental blocks to the SPIR-V inventory before exporting')
    return rows, target, report


def run(*args):
    result = subprocess.run(args, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            encoding='utf-8', errors='replace', timeout=120)
    if result.returncode:
        raise ValueError(result.stdout.strip() or f'{args[0]} exited with code {result.returncode}')


def spirv_interface(path):
    """Read the stage, execution modes, descriptor slots, and user I/O slots."""
    op_entry_point, op_execution_mode, op_function, op_variable, op_decorate = 15, 16, 54, 59, 71
    location, component, index, binding, descriptor_set = 30, 31, 32, 33, 34
    data = path.read_bytes()
    words = unpack(f'<{len(data) // 4}I', data)
    if len(words) < 5 or words[0] != 0x07230203:
        raise ValueError(f'Invalid SPIR-V header: {path}')
    entries, modes, variables, decorations = set(), set(), {}, {}
    offset = 5
    while offset < len(words):
        count, opcode = divmod(words[offset], 1 << 16)
        if not count or offset + count > len(words):
            raise ValueError(f'Invalid SPIR-V instruction at word {offset}: {path}')
        if opcode == op_function:
            break
        operands = words[offset + 1:offset + count]
        if opcode == op_entry_point:
            entries.add(operands[0])
        elif opcode == op_execution_mode:
            modes.add(operands[1:])
        elif opcode == op_variable:
            variables[operands[1]] = operands[2]
        elif opcode == op_decorate and operands[1] in {location, component, index, binding, descriptor_set}:
            decorations.setdefault(operands[0], {})[operands[1]] = operands[2]
        offset += count

    descriptors, locations = set(), set()
    for variable, layout in decorations.items():
        if binding in layout:
            descriptors.add((layout[descriptor_set], layout[binding]))
        if location in layout:
            locations.add((variables[variable], layout[location], layout.get(component, 0), layout.get(index, 0)))
    return {'stages': entries, 'execution modes': modes, 'descriptors': descriptors, 'locations': locations}


def verify_interface(source, compiled):
    original = spirv_interface(source)
    roundtrip = spirv_interface(compiled)
    for category, expected in original.items():
        actual = roundtrip[category]
        if actual != expected:
            raise ValueError(f'{category} changed (removed {sorted(expected - actual)}, added {sorted(actual - expected)})')


def export_shader(row, input_dir, output, scratch, target, cross, compiler, validator):
    hash_ = row['hash']
    source = input_dir / f'{hash_}.spv'
    stage = STAGES[row['stage']]
    name = f'{hash_}.{stage}'
    text = scratch / name
    compiled = scratch / f'{hash_}.spv'
    result = {**row, 'source': '', 'glsl_status': '', 'glsl_error': ''}
    step = 'input'
    try:
        if source.stat().st_size != int(row['spv_bytes']):
            raise ValueError(f'{source} does not match the inventory byte count')
        step = 'export'
        run(cross, source, '--version', '450', '--no-es', '--vulkan-semantics', '--output', text)
        step = 'compile'
        run(compiler, '-V', '--target-env', target, '-S', stage, '-o', compiled, text)
        step = 'validate'
        run(validator, '--target-env', target, compiled)
        step = 'interface'
        verify_interface(source, compiled)
        step = 'publish'
        text.replace(output / name)
        result.update(source=name, glsl_status='ok')
    except (OSError, ValueError, subprocess.TimeoutExpired) as error:
        result.update(glsl_status=step, glsl_error=str(error))
    finally:
        text.unlink(missing_ok=True)
        compiled.unlink(missing_ok=True)
    return result


def export_library(args):
    summary, supplemental, output = (path.resolve() for path in
                                     (args.inventory, args.supplemental, args.out))
    rows, target, report = read_inventory(summary, supplemental)
    if not output_allowed(output):
        raise ValueError(f'Choose an output directory under private/ or outside the repository: {output}')
    output.mkdir(parents=True)
    print(f'Exporting {len(rows)} blocks for {target} with {args.jobs} workers', flush=True)

    with TemporaryDirectory(prefix='.verify-', dir=output) as temp:
        scratch = Path(temp)

        def convert(row):
            return export_shader(row, summary.parent, output, scratch, target,
                                 args.spirv_cross, args.glslang, args.spirv_val)

        with ThreadPoolExecutor(max_workers=args.jobs) as workers:
            results = []
            for result in workers.map(convert, rows):
                results.append(result)
                if len(results) % 500 == 0:
                    validated = sum(result['glsl_status'] == 'ok' for result in results)
                    print(f'{len(results)}/{len(rows)} processed, {validated} validated', flush=True)

    with (output / 'manifest.tsv').open('w', encoding='utf-8', newline='') as stream:
        writer = csv.DictWriter(stream, fieldnames=list(results[0]), delimiter='\t', lineterminator='\n')
        writer.writeheader()
        writer.writerows(results)
    verified = [result for result in results if result['glsl_status'] == 'ok']
    coverage = {
        'target': target,
        'glsl_version': 450,
        'inventory_blocks': len(rows),
        'inventory_stage_references': sum(int(row['stages_using']) for row in rows),
        'verified_blocks': len(verified),
        'verified_stage_references': sum(int(row['stages_using']) for row in verified),
        'verified_blocks_by_stage': dict(Counter(row['stage'] for row in verified)),
        'failures_by_step': dict(Counter(row['glsl_status'] for row in results if row['glsl_status'] != 'ok')),
        'input_blocks_with_translator_messages': sum(bool(row['translator_messages']) for row in rows),
        'supplemental_stage_references': report['recognized_stage_references'],
        'supplemental_unique_blocks': report['recognized_unique_blocks'],
        'supplemental_new_blocks': report['new_distinct_total'],
    }
    (output / 'coverage.json').write_text(json.dumps(coverage, indent=2) + '\n', encoding='utf-8')
    print(f'Validated {len(verified)}/{len(rows)} GLSL stages. Reports: {output}', flush=True)
    return int(len(verified) != len(rows))


def executable(value):
    path = shutil.which(value)
    if path is None:
        raise ValueError(f'Executable not found: {value}')
    return str(Path(path).resolve())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--inventory', required=True, type=Path, help='summary.txt beside results.tsv and the SPIR-V blocks')
    parser.add_argument('--supplemental', required=True, type=Path, help='scan_supplemental.json')
    parser.add_argument('--out', required=True, type=Path, help='new output directory')
    parser.add_argument('--spirv-cross', default='spirv-cross')
    parser.add_argument('--glslang', default=shutil.which('glslang') or 'glslangValidator')
    parser.add_argument('--spirv-val', default='spirv-val')
    parser.add_argument('--jobs', type=int, default=min(8, os.cpu_count() or 1))
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error('--jobs must be at least 1')
    try:
        args.spirv_cross = executable(args.spirv_cross)
        args.glslang = executable(args.glslang)
        args.spirv_val = executable(args.spirv_val)
        return export_library(args)
    except (OSError, ValueError, KeyError) as error:
        parser.exit(2, f'error: {error}\n')


if __name__ == '__main__':
    raise SystemExit(main())
