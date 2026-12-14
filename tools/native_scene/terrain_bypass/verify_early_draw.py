"""Check post-material field predictions against the original vertex binds."""
import argparse
from collections import Counter
import json
from pathlib import Path

from verify import read_capture


def measure(case):
    capture = read_capture(case / "scene.raw")
    before = [r for r in capture.rows if r.kind == 64 and r.frame == capture.frame]
    after = [r for r in capture.rows if r.kind == 65 and r.frame == capture.frame]
    if len(before) != len(after) or not before:
        raise ValueError("The predicted field draws and the original binds did not pair")
    counts = Counter()
    for early, original in zip(before, after):
        if (early.subtype != original.subtype or early.fields[:5] != original.fields[:5] or
                early.word(0) != 1 or early.fields[4] != 192 or (original.word(0), original.word(1)) != (0, 1)):
            raise ValueError(f"The post-material prediction differs at selector {early.subtype}, node {early.fields[1]:#x}")
        counts[early.subtype] += 1
    return dict(frame=capture.frame, selectors=dict(counts), original_uniform_binds=len(after))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("case", type=Path)
    args = parser.parse_args()
    report = measure(args.case)
    (args.case / "early-draw-report.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(report))


if __name__ == "__main__":
    main()
