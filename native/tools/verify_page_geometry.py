#!/usr/bin/env python3
"""Verify ABI 3 page geometry and viewer preferences.

Uses view/tests/data/pdf/geometry-labels-prefs.pdf, whose 12 pages exercise
CropBox, /Rotate (0/90/180/270, 450 and -90), /UserUnit on cropped and
uncropped pages, and raw boxes. Also checks invalid/out-of-range requests.

Usage:
  verify_page_geometry.py <quirewise.dll|libquirewise.so> [--data-dir DIR]
"""
import argparse
import ctypes as c
import pathlib
import sys

from qwv_ctypes import (
    ABI_VERSION, QwvPageInfo, QwvViewPreferences, bind, check_status, gate,
    open_fixture, require,
)

# name, media[4], crop[4], has_crop, rotation, user_unit, width, height
PAGES = [
    ("cover-1", (0, 0, 300, 400), (20, 30, 220, 330), 1, 0, 1.0, 200, 300),
    ("cover-2", (0, 0, 300, 400), (20, 30, 220, 330), 1, 90, 1.0, 300, 200),
    ("roman-i", (0, 0, 300, 400), (20, 30, 220, 330), 1, 180, 1.0, 200, 300),
    ("roman-ii", (0, 0, 300, 400), (20, 30, 220, 330), 1, 270, 1.0, 300, 200),
    ("upper-iv", (0, 0, 120, 80), (10, 20, 110, 70), 1, 0, 2.0, 200, 100),
    ("upper-v", (0, 0, 120, 80), (10, 20, 110, 70), 1, 90, 2.0, 100, 200),
    ("alpha-b", (0, 0, 120, 80), (10, 20, 110, 70), 1, 180, 2.0, 200, 100),
    ("alpha-c", (0, 0, 120, 80), (10, 20, 110, 70), 1, 270, 2.0, 100, 200),
    ("no-crop-aa", (10, 20, 210, 320), (10, 20, 210, 320), 0, 90, 1.0,
     300, 200),
    ("no-crop-ab", (10, 20, 210, 320), (10, 20, 210, 320), 0, 270, 2.0,
     600, 400),
    ("rotate-450", (0, 0, 300, 400), (20, 30, 220, 330), 1, 90, 1.0, 300, 200),
    ("rotate-minus-90", (0, 0, 300, 400), (20, 30, 220, 330), 1, 270, 1.0,
     300, 200),
]


def close(a, b):
    return abs(a - b) <= 1e-6


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("library", type=pathlib.Path)
    parser.add_argument("--data-dir", type=pathlib.Path, default=None)
    args = parser.parse_args()
    lib = bind(args.library)
    require(lib.qwv_abi_version() == ABI_VERSION, "not an ABI 3 library")
    root = pathlib.Path(__file__).resolve().parents[2]
    data_dir = args.data_dir or root / "view" / "tests" / "data" / "pdf"
    code, doc = open_fixture(lib, data_dir, "geometry-labels-prefs.pdf")
    require(code == 0 and doc.value, f"geometry fixture open failed ({code})")
    try:
        count = c.c_size_t()
        check_status(lib.qwv_page_count(doc, c.byref(count)), 0, "page count")
        require(count.value == 12, f"page count {count.value} != 12")
        for index, page in enumerate(PAGES):
            name, media, crop, has_crop, rotation, user_unit, width, height = page
            info = gate(QwvPageInfo)
            check_status(lib.qwv_page_geometry(doc, index, c.byref(info)), 0,
                         f"page {index} geometry")
            require(info.index == index, f"{name}: index")
            require(all(close(a, b) for a, b in zip(
                (info.media_x0, info.media_y0, info.media_x1, info.media_y1),
                media)), f"{name}: media box {info.media_x0},{info.media_y0},"
                f"{info.media_x1},{info.media_y1}")
            require(all(close(a, b) for a, b in zip(
                (info.crop_x0, info.crop_y0, info.crop_x1, info.crop_y1),
                crop)), f"{name}: crop box")
            require(info.has_crop_box == has_crop, f"{name}: has_crop_box")
            require(info.rotation == rotation, f"{name}: rotation")
            require(close(info.user_unit, user_unit), f"{name}: user_unit")
            require(close(info.width, width) and close(info.height, height),
                    f"{name}: display size {info.width}x{info.height} != "
                    f"{width}x{height}")
        prefs = gate(QwvViewPreferences)
        check_status(lib.qwv_view_preferences(doc, c.byref(prefs)), 0,
                     "viewer preferences")
        require(prefs.print_scaling_none in (0, 1),
                "print_scaling_none is not boolean")
        bad = gate(QwvPageInfo)
        require(lib.qwv_page_geometry(doc, 12, c.byref(bad)) == -1,
                "out-of-range page not rejected")
        require(lib.qwv_page_geometry(None, 0, c.byref(bad)) == -1,
                "null handle not rejected")
        bad = gate(QwvPageInfo)
        bad.abi_version = 2
        require(lib.qwv_page_geometry(doc, 0, c.byref(bad)) == -15,
                "ABI 2 page info not rejected")
        bad = gate(QwvPageInfo, struct_size=c.sizeof(QwvPageInfo) - 8)
        require(lib.qwv_page_geometry(doc, 0, c.byref(bad)) == -16,
                "short page info not rejected")
    finally:
        lib.qwv_close(doc)
    print("verify_page_geometry: ok (12 pages: media/crop/rotation 0/90/180/"
          "270/450/-90, UserUnit, display size, invalid inputs)")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except RuntimeError as error:
        print(f"verify_page_geometry: {error}", file=sys.stderr)
        sys.exit(1)
