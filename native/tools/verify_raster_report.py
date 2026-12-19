#!/usr/bin/env python3
"""Verify ABI 3 unified raster report, purpose, region, truncation and layers.

Uses raster fixtures: a standard-14 text page, a Type 3 invisible page and a
partially invisible page. Checks VIEW/PRINT, crop-aligned region pixels, hard
and allowed pixel budgets, report ownership and hidden-text painting.

Usage:
  verify_raster_report.py <quirewise.dll|libquirewise.so> [--data-dir DIR]
"""
import argparse
import ctypes as c
import pathlib
import sys

from qwv_ctypes import (
    ABI_VERSION, PURPOSE_PRINT, PURPOSE_VIEW, QwvRasterReport,
    QwvRasterRequest, bind, check_status, gate, open_fixture, require,
)


def render(lib, doc, request=None):
    report = gate(QwvRasterReport)
    request_ref = c.byref(request) if request is not None else None
    code = lib.qwv_raster(doc, 0, request_ref, c.byref(report))
    data = (c.string_at(report.pixels, report.bytes)
            if report.pixels and report.bytes else b"")
    width, height = report.width, report.height
    result = {"code": code, "data": data, "width": width, "height": height,
              "bytes": report.bytes, "purpose": report.purpose,
              "flags": report.flags, "coverage": report.coverage,
              "ops_applied": report.ops_applied,
              "has_pixels": bool(report.pixels)}
    if report.pixels:
        lib.qwv_raster_free(c.byref(report))
    return result


def nonwhite(data):
    return sum(1 for i in range(0, len(data) - 3, 4)
               if data[i] <= 250 or data[i + 1] <= 250 or data[i + 2] <= 250)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("library", type=pathlib.Path)
    parser.add_argument("--data-dir", type=pathlib.Path, default=None)
    args = parser.parse_args()
    lib = bind(args.library)
    require(lib.qwv_abi_version() == ABI_VERSION, "not an ABI 3 library")
    root = pathlib.Path(__file__).resolve().parents[2]
    data_dir = args.data_dir or root / "raster" / "tests" / "data" / "pdf"

    code, doc = open_fixture(lib, data_dir, "textlayout/std14-helvetica-16.pdf")
    require(code == 0 and doc.value, f"text fixture open failed ({code})")
    try:
        view = render(lib, doc)
        require(view["code"] == 0, f"default raster failed ({view['code']})")
        require((view["width"], view["height"]) == (300, 120),
                "unexpected default raster size")
        require(view["bytes"] == 300 * 120 * 4 and view["has_pixels"],
                "incomplete default raster")
        require(view["purpose"] == PURPOSE_VIEW and view["coverage"] != 0
                and view["ops_applied"] > 0, "report fields missing")
        require(nonwhite(view["data"]) > 100, "visible text produced no ink")

        request = gate(QwvRasterRequest, purpose=PURPOSE_PRINT, scale=1.0,
                       max_pixels=0)
        printed = render(lib, doc, request)
        require(printed["code"] == 0 and printed["purpose"] == PURPOSE_PRINT,
                "PRINT purpose failed")
        require(printed["data"] == view["data"],
                "unencrypted PRINT pixels differ from VIEW")

        request = gate(QwvRasterRequest, purpose=PURPOSE_VIEW, scale=1.0,
                       max_pixels=0, has_region=1, region_x=20.0,
                       region_y=20.0, region_width=100.0, region_height=50.0)
        region = render(lib, doc, request)
        require(region["code"] == 0 and
                (region["width"], region["height"]) == (100, 50),
                "region size changed")
        same = True
        for row in range(50):
            a = region["data"][row * 400:(row + 1) * 400]
            offset = ((row + 20) * 300 + 20) * 4
            if a != view["data"][offset:offset + 400]:
                same = False
                break
        require(same, "region pixels do not match the full crop")

        request = gate(QwvRasterRequest, purpose=PURPOSE_VIEW, scale=2.0,
                       max_pixels=10000, flags=0)
        failed = render(lib, doc, request)
        require(failed["code"] == -11 and not failed["has_pixels"]
                and failed["bytes"] == 0, "hard pixel budget did not fail")
        request = gate(QwvRasterRequest, purpose=PURPOSE_VIEW, scale=2.0,
                       max_pixels=10000, flags=1)
        truncated = render(lib, doc, request)
        require(truncated["code"] == 0 and truncated["has_pixels"] and
                (truncated["flags"] & 1) != 0 and
                truncated["width"] * truncated["height"] <= 10000 and
                truncated["bytes"] ==
                truncated["width"] * truncated["height"] * 4,
                "allowed truncation report incorrect")
    finally:
        lib.qwv_close(doc)

    code, doc = open_fixture(lib, data_dir, "text-type3-invisible.pdf")
    require(code == 0 and doc.value, "type3 invisible open failed")
    try:
        hidden = render(lib, doc)
        require(hidden["code"] == 0 and nonwhite(hidden["data"]) == 0,
                "Type 3 invisible text painted ink")
    finally:
        lib.qwv_close(doc)

    code, doc = open_fixture(lib, data_dir, "textlayout/invisible.pdf")
    require(code == 0 and doc.value, "mixed invisible open failed")
    try:
        mixed = render(lib, doc)
        require(mixed["code"] == 0 and nonwhite(mixed["data"]) == 29,
                f"mixed invisible page painted {nonwhite(mixed['data'])} "
                f"pixels, expected 29")
    finally:
        lib.qwv_close(doc)

    # Bad requests allocate nothing and preserve the report gate.
    code, doc = open_fixture(lib, data_dir,
                             "textlayout/std14-helvetica-16.pdf")
    require(code == 0 and doc.value, "bad-request fixture open failed")
    try:
        report = gate(QwvRasterReport)
        request = gate(QwvRasterRequest, purpose=2, scale=1.0, max_pixels=0)
        require(lib.qwv_raster(doc, 0, c.byref(request), c.byref(report)) == -1
                and not report.pixels and report.bytes == 0,
                "legacy purpose not rejected")
    finally:
        lib.qwv_close(doc)
    print("verify_raster_report: ok (VIEW/PRINT, region crop, hard/allowed "
          "budget, hidden-text layers, report ownership)")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except RuntimeError as error:
        print(f"verify_raster_report: {error}", file=sys.stderr)
        sys.exit(1)
