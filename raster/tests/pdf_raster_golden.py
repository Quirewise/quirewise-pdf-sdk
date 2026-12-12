#!/usr/bin/env python3
"""Structural pixel golden for quirewise-pdf-raster.

Runs pdfrasterdump on each fixture and compares the digest with
tests/golden/<fixture>.txt. Dimensions and skipped counts are exact; the
non-background count, bounding box and average colour allow a small tolerance
so that different compilers/platforms agree.

Set QW_UPDATE_GOLDEN=1 to regenerate.
"""

from __future__ import annotations

import os
import pathlib
import subprocess
import sys


def parse(text: str) -> dict[str, str]:
    fields: dict[str, str] = {}
    for token in text.split():
        if "=" in token:
            key, value = token.split("=", 1)
            fields[key] = value
    return fields


def close_int(actual: int, expected: int, tolerance: int) -> bool:
    return abs(actual - expected) <= tolerance


def main() -> int:
    if len(sys.argv) != 4:
        print("usage: pdf_raster_golden.py <pdfrasterdump> <data_dir> <golden_dir>",
              file=sys.stderr)
        return 2
    tool = pathlib.Path(sys.argv[1])
    data_dir = pathlib.Path(sys.argv[2])
    golden_dir = pathlib.Path(sys.argv[3])
    update = os.environ.get("QW_UPDATE_GOLDEN") == "1"
    golden_dir.mkdir(parents=True, exist_ok=True)
    failures = 0
    fixtures = sorted(p for p in data_dir.glob("*.pdf")
                      if "encrypted" not in p.stem)
    if not fixtures:
        print("no fixtures", file=sys.stderr)
        return 1
    for fixture in fixtures:
        result = subprocess.run([str(tool), str(fixture)],
                                capture_output=True, text=True)
        if result.returncode != 0:
            print(f"FAIL {fixture.name}: dump exited {result.returncode}",
                  file=sys.stderr)
            failures += 1
            continue
        golden = golden_dir / (fixture.stem + ".txt")
        if update:
            golden.write_text(result.stdout, encoding="utf-8")
            print(f"updated {golden.name}")
            continue
        if not golden.is_file():
            print(f"FAIL {fixture.name}: missing {golden.name}", file=sys.stderr)
            failures += 1
            continue
        expected = parse(golden.read_text(encoding="utf-8"))
        actual = parse(result.stdout)
        problems: list[str] = []
        for key in ("w", "h", "skipped", "bbox"):
            if actual.get(key) != expected.get(key):
                problems.append(f"{key}: {actual.get(key)} != {expected.get(key)}")
        for key in ("nonbg", "avg"):
            av = [int(v) for v in actual.get(key, "0,0,0").split(",")]
            ev = [int(v) for v in expected.get(key, "0,0,0").split(",")]
            if len(av) != len(ev):
                problems.append(f"{key}: shape mismatch")
                continue
            for a, e in zip(av, ev):
                limit = 2 if key == "nonbg" else 3
                if not close_int(a, e, max(limit, abs(e) // 50)):
                    problems.append(f"{key}: {a} != {e}")
                    break
        if problems:
            print(f"FAIL {fixture.name}: " + "; ".join(problems),
                  file=sys.stderr)
            failures += 1
    if failures:
        print(f"golden: {failures} fixture(s) failed", file=sys.stderr)
        return 1
    print(f"golden: {len(fixtures)} fixture(s) match")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
