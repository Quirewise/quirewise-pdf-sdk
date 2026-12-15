#!/usr/bin/env python3
"""Run the screen/print purpose pixel-region matrix.

Usage:
    python pdf_raster_purpose_matrix.py <pdfrasterdump> <matrix.json>

The dump tool is invoked with --purpose and --rgba. Each fixture/case is
checked against matrix.json and the result is printed as a compact table.
"""

from __future__ import annotations

import json
import pathlib
import subprocess
import sys
import tempfile


def parse_summary(text: str) -> dict[str, str]:
    fields: dict[str, str] = {}
    for token in text.split():
        if "=" in token:
            key, value = token.split("=", 1)
            fields[key] = value
    return fields


def nonwhite(pixel: bytes) -> bool:
    return pixel[0] != 255 or pixel[1] != 255 or pixel[2] != 255


def check_region(data: bytes, width: int, height: int, region: dict) -> list[str]:
    problems: list[str] = []
    x0, y0, x1, y1 = region["rect"]
    if not (0 <= x0 < x1 <= width and 0 <= y0 < y1 <= height):
        return [f"rect {region['rect']} is outside {width}x{height}"]
    total = (x1 - x0) * (y1 - y0)
    nonwhite_count = 0
    white_count = 0
    dark_count = 0
    dominant_count = 0
    dominant_rgb = region.get("dominant_rgb")
    tolerance = int(region.get("dominant_tolerance", 0))
    for y in range(y0, y1):
        row = y * width * 4
        for x in range(x0, x1):
            base = row + x * 4
            p = data[base : base + 4]
            if nonwhite(p):
                nonwhite_count += 1
            else:
                white_count += 1
            if max(p[0], p[1], p[2]) < 128:
                dark_count += 1
            if dominant_rgb is not None:
                if all(abs(p[i] - dominant_rgb[i]) <= tolerance for i in range(3)):
                    dominant_count += 1
    if region.get("white") and nonwhite_count != 0:
        problems.append(
            f"{nonwhite_count}/{total} pixels are not white"
        )
    if "white_min" in region and white_count < int(region["white_min"]):
        problems.append(f"white pixels {white_count} < {region['white_min']}")
    if "dark_min" in region and dark_count < int(region["dark_min"]):
        problems.append(f"dark pixels {dark_count} < {region['dark_min']}")
    if "nonwhite_min" in region and nonwhite_count < int(region["nonwhite_min"]):
        problems.append(
            f"non-white pixels {nonwhite_count} < {region['nonwhite_min']}"
        )
    if dominant_rgb is not None:
        minimum = int(region.get("dominant_min", 1))
        if dominant_count < minimum:
            problems.append(
                f"pixels near {dominant_rgb} = {dominant_count} < {minimum}"
            )
    if "nonwhite_max" in region and nonwhite_count > int(region["nonwhite_max"]):
        problems.append(
            f"non-white pixels {nonwhite_count} > {region['nonwhite_max']}"
        )
    return problems


def main() -> int:
    if len(sys.argv) != 3:
        print(
            "usage: pdf_raster_purpose_matrix.py <pdfrasterdump> <matrix.json>",
            file=sys.stderr,
        )
        return 2
    tool = pathlib.Path(sys.argv[1])
    matrix_path = pathlib.Path(sys.argv[2])
    matrix = json.loads(matrix_path.read_text(encoding="utf-8"))
    data_dir = matrix_path.parent
    failures = 0
    checked_regions = 0
    for fixture in matrix["fixtures"]:
        pdf = data_dir / fixture["file"]
        if not pdf.is_file():
            print(f"FAIL {fixture['file']}: missing fixture", file=sys.stderr)
            failures += 1
            continue
        for case in fixture["cases"]:
            purpose = case["purpose"]
            with tempfile.NamedTemporaryFile(suffix=".rgba", delete=False) as handle:
                rgba_path = pathlib.Path(handle.name)
            try:
                result = subprocess.run(
                    [
                        str(tool),
                        "--purpose",
                        purpose,
                        "--rgba",
                        str(rgba_path),
                        str(pdf),
                    ],
                    capture_output=True,
                    text=True,
                )
                if result.returncode != 0:
                    print(
                        f"FAIL {fixture['file']} [{purpose}]: tool exited "
                        f"{result.returncode}: {result.stderr.strip()}",
                        file=sys.stderr,
                    )
                    failures += 1
                    continue
                summary = parse_summary(result.stdout)
                width = int(summary.get("w", "0"))
                height = int(summary.get("h", "0"))
                data = rgba_path.read_bytes()
                if (width, height) != (fixture["width"], fixture["height"]):
                    print(
                        f"FAIL {fixture['file']} [{purpose}]: size "
                        f"{width}x{height} != {fixture['width']}x{fixture['height']}",
                        file=sys.stderr,
                    )
                    failures += 1
                    continue
                if len(data) != width * height * 4:
                    print(
                        f"FAIL {fixture['file']} [{purpose}]: RGBA length "
                        f"{len(data)} != {width * height * 4}",
                        file=sys.stderr,
                    )
                    failures += 1
                    continue
                case_failures: list[str] = []
                for key, expected in case.get("diagnostics", {}).items():
                    actual = summary.get(key)
                    if actual != str(expected):
                        case_failures.append(
                            f"diagnostic {key}: {actual} != {expected}"
                        )
                for region in case["regions"]:
                    problems = check_region(data, width, height, region)
                    if problems:
                        case_failures.append(
                            f"{region['name']}: " + "; ".join(problems)
                        )
                    checked_regions += 1
                if case_failures:
                    print(
                        f"FAIL {fixture['file']} [{purpose}]:", file=sys.stderr
                    )
                    for problem in case_failures:
                        print(f"  - {problem}", file=sys.stderr)
                    failures += 1
                else:
                    print(
                        f"PASS {fixture['file']} [{purpose}]: "
                        f"{len(case['regions'])} region(s), "
                        f"missing={summary.get('missing_annotations')}/"
                        f"{summary.get('missing_widgets')}"
                    )
            finally:
                try:
                    rgba_path.unlink()
                except OSError:
                    pass
    if failures:
        print(
            f"purpose matrix: {failures} case(s) failed, "
            f"{checked_regions} region(s) checked",
            file=sys.stderr,
        )
        return 1
    print(
        f"purpose matrix: all cases passed, {checked_regions} region(s) checked"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
