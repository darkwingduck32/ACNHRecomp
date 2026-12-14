"""Resolve same-program stock depth leaves to owned BFRES index ranges."""
import argparse
from collections import Counter, defaultdict
import json
from pathlib import Path
import sys

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
sys.path.insert(0, str(ROOT))

from tools.native_scene.bfres_geometry import _Bfres, _resource_member
from tools.native_scene.capture import read_capture

DEPTH_PROGRAM = (0xF6B2598606445ADE, 0x9DEFA7B050D05F3B)
ARCHIVES = frozenset(("FldUnit", "FldUnitCliff", "FldUnitRiver", "FldUnitFall", "FldProcGrass"))
DRAW_ELEMENTS = 24
FNV_OFFSET = 14695981039346656037
FNV_MULTIPLIER = 1099511628211
FNV_INVERSE = pow(FNV_MULTIPLIER, -1, 1 << 64)
U64_MASK = (1 << 64) - 1


def stock_index_address(row):
    # This leaf kind has exactly one nonzero 64-bit command argument. All other
    # hashed fields are fixed by the leaf guard or recorded beside the fingerprint.
    if (row.word(0), row.word(1), row.word(2), row.word(3), row.word(4), row.word(5)) != (
            1, 0, 0, 0, DRAW_ELEMENTS + 1, 4):
        raise ValueError("Expected one blob-free, dispatch-free triangle list draw")
    if (row.word(8), row.word(9), row.word(10)) != (0, 0, 1):
        raise ValueError("Unexpected base vertex, base instance or instance count")
    after_address = row.fields[4]
    for word in reversed([0] * 8 + [row.word(i) for i in range(7, 11)]):
        after_address = ((after_address * FNV_INVERSE) & U64_MASK) ^ word
    before_address = FNV_OFFSET
    for word in (1, 0, 1, 0, DRAW_ELEMENTS, row.word(5), row.word(6)):
        before_address = ((before_address ^ word) * FNV_MULTIPLIER) & U64_MASK
    address = ((after_address * FNV_INVERSE) & U64_MASK) ^ before_address
    if not address:
        raise ValueError("Recovered an empty stock GPU index address")
    return address


def owned_shapes(game_root, identity):
    archive, model = identity
    source = _Bfres(_resource_member(game_root / f"Model/{archive}.Nin_NX_NVN.zs", "output.bfres"))
    index_region, _ = source.gpu_sections()
    model_entry = source.model(model)
    sites = defaultdict(list)
    for section in source.sections(model):
        shape = source.named_record(source.u64(model_entry + 40), source.u16(model_entry + 106),
                                    96, b"FSHP", section.name)
        for mesh_index in range(section.mesh_count):
            mesh = source.u64(shape + 24) + mesh_index * 56
            topology, encoding, count, first_vertex = (source.u32(mesh + field) for field in (36, 40, 44, 48))
            if topology != 3 or first_vertex or encoding > 2:
                continue
            offset = source.u32(mesh + 32)
            start = index_region[0] + offset
            end = start + (count << encoding)
            if end > index_region[1]:
                raise ValueError(f"BFRES section {section.name} exceeds the index region")
            digest = FNV_OFFSET
            for byte in source.data[start:end]:
                digest = ((digest ^ byte) * FNV_MULTIPLIER) & U64_MASK
            geometry = section.name, section.material, mesh_index, offset, digest
            sites[(encoding, count)].append(geometry)
    return sites


def resource_identity(resource, identities):
    candidates = set(identities.get(hex(resource), {}).get("candidates", ()))
    archives = ARCHIVES & candidates
    if len(archives) != 1:
        raise ValueError(f"Missing unambiguous archive and model identity for live resource {resource:#x}")
    archive, = archives
    models = candidates - archives
    if archive == "FldProcGrass":
        models = {model for model in models if model.startswith("FldProcGrass")}
    if len(models) != 1:
        raise ValueError(f"Missing unambiguous model identity for {archive} resource {resource:#x}")
    model, = models
    return archive, model


def collect(case, game_root, require_live=False, all_programs=False):
    capture = read_capture(case / "scene.raw")
    frame = capture.frame
    identities = json.loads((case / "scene.raw.identity.json").read_text(encoding="utf-8-sig"))
    programs = {r.fields[0]: tuple(r.word(i) | r.word(i + 1) << 32 for i in (2, 4))
                for r in capture.rows if r.kind == 13 and r.frame == frame + 1}
    calls = {r.fields[0]: r for r in capture.rows if r.kind == 9 and r.frame == frame}
    parent = {r.fields[0]: r.fields[1] for r in capture.rows if r.kind == 12 and r.frame == frame}
    observations = defaultdict(list)
    for row in capture.rows:
        if row.kind == 62 and row.frame == frame:
            observations[row.fields[:5]].append(row)
    known_geometry = {}
    producers = defaultdict(set)
    latest_bank = {}
    for row in capture.rows:
        if row.frame != frame:
            continue
        if row.kind == 1 and row.fields[5] == 0x146AA8C:
            producers[row.fields[:2]].add((row.fields[3], row.words[:48]))
        if row.kind == 52:
            latest_bank[row.fields[4]] = tuple(hex(row.word(i)) for i in range(5))
        if row.kind != 8 or row.subtype != 2:
            continue
        program = programs.get(row.fields[0])
        if not program or (not all_programs and program != DEPTH_PROGRAM):
            continue
        sequence = row.fields[0]
        resources = producers[row.fields[1:3]]
        if len(resources) != 1:
            raise ValueError(f"A matching stock depth call lacks one unique preceding resource ({sequence})")
        resource, transform = next(iter(resources))
        identity = resource_identity(resource, identities)
        if identity not in known_geometry:
            known_geometry[identity] = owned_shapes(game_root, identity)
        call = calls[sequence]
        geometry = known_geometry[identity][(call.word(6), call.word(7))]
        if len(geometry) != 1:
            raise ValueError(f"The stock index type and count do not resolve a unique section in {identity}")
        shape, material, mesh, offset, index_digest = geometry[0]
        address = stock_index_address(call)
        live = observations[(*row.fields[1:3], row.fields[5], *call.fields[1:3])]
        guards = None
        matrix_exact = None
        if live or require_live:
            if len(live) != 1:
                raise ValueError(f"No unique pre-encoding index bytes for {identity} / {shape} call {sequence}")
            witness = live[0]
            words = tuple(witness.word(i) | (witness.word(i + 1) << 32) for i in (3, 5, 7, 9, 11))
            if (witness.fields[5] != call.fields[5] or (witness.word(1), witness.word(2)) != (call.word(6), call.word(7)) or
                    words != (address, address - offset, offset, index_digest, call.fields[4])):
                raise ValueError(f"The live archive-relative stock index range or bytes differ in {identity} / {shape}")
            guards = witness.word(0)
            matrix_exact = bool(witness.word(13)) and witness.words[56:104] == transform
        yield dict(sequence=sequence, archive=identity[0], model=identity[1], shape=shape, material=material,
                   mesh=mesh, index_type=call.word(6), index_count=call.word(7), index_offset=offset,
                   index_address=address, pool_origin=address - offset, index_digest=index_digest,
                   program=tuple(f"{stage:016x}" for stage in program), preceding_bank_stack=latest_bank.get(row.word(0)),
                   parent=parent[sequence], command_index=call.fields[3], handle=call.fields[2],
                   epoch=call.fields[5], guards=guards, model_matrix_exact=matrix_exact)


def summarize(rows):
    pools = defaultdict(set)
    shapes = Counter()
    spans = []
    eligible_spans = []
    eligible_pairs = 0
    programs = Counter()
    bank_stacks = Counter()
    for row in sorted(rows, key=lambda row: (row["parent"], row["command_index"])):
        pools[row["archive"]].add(row["pool_origin"])
        programs[row["program"]] += 1
        if row["preceding_bank_stack"] is not None:
            bank_stacks[row["program"], row["preceding_bank_stack"]] += 1
        shape = tuple(row[key] for key in ("archive", "model", "shape", "material", "mesh", "index_type",
                                          "index_count", "index_offset", "index_address", "index_digest"))
        shapes[shape] += 1
        identity = tuple(row[key] for key in ("parent", "handle", "epoch", "archive", "model", "shape"))
        index = row["command_index"]
        if spans and spans[-1]["identity"] == identity and spans[-1]["last"] + 2 == index:
            spans[-1]["last"] = index
            spans[-1]["count"] += 1
        else:
            spans.append(dict(identity=identity, first=index, last=index, count=1))
        if row["guards"] == 0xFF and row["model_matrix_exact"]:
            eligible_pairs += 1
            if (eligible_spans and eligible_spans[-1]["identity"] == identity and
                    eligible_spans[-1]["last"] + 2 == index):
                eligible_spans[-1]["last"] = index
                eligible_spans[-1]["count"] += 1
            else:
                eligible_spans.append(dict(identity=identity, first=index, last=index, count=1))
    if any(len(origins) != 1 or (next(iter(origins)) & 0xFFFF) for origins in pools.values()):
        raise ValueError("BFRES offsets and recovered stock GPU addresses disagree on the per-archive pool origin")
    fields = ("archive", "model", "shape", "material", "mesh", "index_type", "index_count", "index_offset",
              "index_address", "index_digest")
    guard_counts = Counter(hex(row["guards"]) for row in rows if row["guards"] is not None)
    model_count = Counter(row["model_matrix_exact"] for row in rows)
    return dict(matched_calls=len(rows), matched_shapes=len(shapes), contiguous_spans=len(spans),
                live_guard_counts=dict(guard_counts),
                live_model_matrices=dict(exact=model_count[True], different=model_count[False], unmeasured=model_count[None]),
                live_candidate_pairs=eligible_pairs, live_candidate_spans=eligible_spans,
                programs=[dict(vertex=vertex, fragment=fragment, calls=count)
                          for (vertex, fragment), count in programs.most_common()],
                preceding_bank_stacks=[dict(program=program, stack=stack, count=count)
                                       for (program, stack), count in bank_stacks.most_common()],
                pool_origins={archive: hex(next(iter(origins))) for archive, origins in sorted(pools.items())},
                shapes=[dict(zip(fields, values), count=count) for values, count in shapes.most_common()],
                spans=spans)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("case", type=Path)
    parser.add_argument("--game-root", type=Path, default=ROOT / "private/game/romfs")
    parser.add_argument("--require-live", action="store_true")
    parser.add_argument("--all-depth-programs", action="store_true")
    args = parser.parse_args()
    if args.require_live and args.all_depth_programs:
        parser.error("The live index witness is scoped to the currently implemented depth program")
    rows = list(collect(args.case, args.game_root, args.require_live, args.all_depth_programs))
    report = summarize(rows)
    if not rows:
        raise ValueError("No stock depth leaves matched the measured native program")
    name = "selector2-program-audit.json" if args.all_depth_programs else "selector2-shape-joins.json"
    (args.case / name).write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(f"{report['matched_calls']} calls, {report['matched_shapes']} shapes, {report['contiguous_spans']} contiguous spans")


if __name__ == "__main__":
    main()
