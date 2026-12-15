#!/usr/bin/env python3
"""Verify U08 page geometry, viewer preferences and page labels through qwv.

Runs against a freshly built ABI 2 dynamic library (Windows x64 or Linux x64)
and against the pre-U08 baseline library. With the new symbols present it
checks the additive queries, struct-size validation and the locked-document
error path; with an older library it checks that the historical qwv_page_info
still reports the same display size and rotation and that the new symbols are
absent from the export table (callers then keep the new fields unknown).
"""
import argparse
import ctypes as c
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
DEFAULT_DATA = ROOT / "view" / "tests" / "data" / "pdf"

OK = 0
INVALID_ARGUMENT = -1
SECURITY = -13

# (media, crop, has_crop, rotation, user_unit, width, height)
GEOMETRY_PAGES = [
    ((0, 0, 300, 400), (20, 30, 220, 330), 1, 0, 1.0, 200, 300),
    ((0, 0, 300, 400), (20, 30, 220, 330), 1, 90, 1.0, 300, 200),
    ((0, 0, 300, 400), (20, 30, 220, 330), 1, 180, 1.0, 200, 300),
    ((0, 0, 300, 400), (20, 30, 220, 330), 1, 270, 1.0, 300, 200),
    ((0, 0, 120, 80), (10, 20, 110, 70), 1, 0, 2.0, 200, 100),
    ((0, 0, 120, 80), (10, 20, 110, 70), 1, 90, 2.0, 100, 200),
    ((0, 0, 120, 80), (10, 20, 110, 70), 1, 180, 2.0, 200, 100),
    ((0, 0, 120, 80), (10, 20, 110, 70), 1, 270, 2.0, 100, 200),
    ((10, 20, 210, 320), (10, 20, 210, 320), 0, 90, 1.0, 300, 200),
    ((10, 20, 210, 320), (10, 20, 210, 320), 0, 270, 2.0, 600, 400),
    ((0, 0, 300, 400), (20, 30, 220, 330), 1, 90, 1.0, 300, 200),
    ((0, 0, 300, 400), (20, 30, 220, 330), 1, 270, 1.0, 300, 200),
]

# (start_page, style, start_number, prefix)
GEOMETRY_LABELS = [
    (0, 0, 1, "Cover "),
    (2, 2, 1, ""),
    (4, 1, 4, ""),
    (6, 4, 2, "App-"),
    (8, 3, 27, ""),
]


class PageInfoEx(c.Structure):
    _fields_ = (
        ("struct_size", c.c_size_t),
        ("index", c.c_size_t),
        ("media_x0", c.c_double),
        ("media_y0", c.c_double),
        ("media_x1", c.c_double),
        ("media_y1", c.c_double),
        ("crop_x0", c.c_double),
        ("crop_y0", c.c_double),
        ("crop_x1", c.c_double),
        ("crop_y1", c.c_double),
        ("width", c.c_double),
        ("height", c.c_double),
        ("user_unit", c.c_double),
        ("has_crop_box", c.c_int),
        ("rotation", c.c_int),
    )


class ViewPreferences(c.Structure):
    _fields_ = (
        ("struct_size", c.c_size_t),
        ("hide_toolbar", c.c_int),
        ("hide_menubar", c.c_int),
        ("hide_window_ui", c.c_int),
        ("fit_window", c.c_int),
        ("display_doc_title", c.c_int),
        ("direction", c.c_int),
        ("print_scaling_none", c.c_int),
    )


class PageLabelRange(c.Structure):
    _fields_ = (
        ("start_page", c.c_size_t),
        ("style", c.c_int),
        ("start_number", c.c_int),
        ("prefix", c.c_char_p),
    )


def require(condition, message):
    if not condition:
        raise RuntimeError(message)


def close_enough(actual, expected):
    return abs(actual - expected) < 1e-9


NEW_SYMBOLS = ("page_info_ex", "view_preferences", "page_labels",
               "page_labels_free")


def bind(path):
    lib = c.CDLL(str(path.resolve(strict=True)))
    ptr, number, size, real = c.c_void_p, c.c_int, c.c_size_t, c.c_double
    ref = c.POINTER

    def api(name, result, *args):
        function = getattr(lib, "qwv_" + name)
        function.argtypes = args
        function.restype = result
        return function

    require(api("abi_version", number)() == 2, "unexpected native ABI")
    names = {"ptr": ptr, "number": number, "size": size, "real": real, "ref": ref}
    names["open_file"] = api("open_file", number, c.c_char_p, c.c_char_p, ref(ptr))
    names["unlock"] = api("unlock", number, ptr, c.c_char_p)
    names["close"] = api("close", None, ptr)
    names["page_count"] = api("page_count", number, ptr, ref(size))
    names["page_info"] = api("page_info", number, ptr, size, ref(real), ref(real),
                             ref(number))
    present = {name: hasattr(lib, "qwv_" + name) for name in NEW_SYMBOLS}
    if present["page_info_ex"]:
        names["page_info_ex"] = api("page_info_ex", number, ptr, size,
                                    ref(PageInfoEx))
    if present["view_preferences"]:
        names["view_preferences"] = api("view_preferences", number, ptr,
                                        ref(ViewPreferences))
    if present["page_labels"] and present["page_labels_free"]:
        names["page_labels"] = api("page_labels", number, ptr,
                                   ref(ref(PageLabelRange)), ref(size))
        names["page_labels_free"] = api("page_labels_free", None,
                                        ref(PageLabelRange), size)
    return lib, names, present


def open_doc(names, path):
    doc = c.c_void_p()
    code = names["open_file"](str(path).encode("utf-8"), None, c.byref(doc))
    require(code == OK and doc.value, f"open failed for {path} ({code})")
    return doc


def page_info_legacy(names, doc, page):
    width, height, rotation = c.c_double(), c.c_double(), c.c_int()
    code = names["page_info"](doc, page, c.byref(width), c.byref(height),
                              c.byref(rotation))
    return code, width.value, height.value, rotation.value


def verify_legacy(names, data_dir):
    doc = open_doc(names, data_dir / "geometry-labels-prefs.pdf")
    try:
        pages = c.c_size_t()
        require(names["page_count"](doc, c.byref(pages)) == OK and pages.value == 12,
                "legacy page count changed")
        for index, expected in enumerate(GEOMETRY_PAGES):
            code, width, height, rotation = page_info_legacy(names, doc, index)
            require(code == OK, f"legacy page_info failed on page {index}")
            require(close_enough(width, expected[5]) and
                    close_enough(height, expected[6]) and
                    rotation == expected[3],
                    f"legacy page {index} display size/rotation changed")
    finally:
        names["close"](doc)
    print("legacy ABI 2 (pre-U08): qwv_page_info unchanged, new symbols absent")


def verify_new(names, data_dir):
    # --- geometry, labels and preferences on the main fixture -------------
    doc = open_doc(names, data_dir / "geometry-labels-prefs.pdf")
    try:
        pages = c.c_size_t()
        require(names["page_count"](doc, c.byref(pages)) == OK and pages.value == 12,
                "page count")
        for index, expected in enumerate(GEOMETRY_PAGES):
            info = PageInfoEx()
            info.struct_size = c.sizeof(PageInfoEx)
            code = names["page_info_ex"](doc, index, c.byref(info))
            require(code == OK, f"page_info_ex failed on page {index} ({code})")
            require(info.index == index, f"index on page {index}")
            media = (info.media_x0, info.media_y0, info.media_x1, info.media_y1)
            crop = (info.crop_x0, info.crop_y0, info.crop_x1, info.crop_y1)
            require(all(close_enough(a, b) for a, b in zip(media, expected[0])),
                    f"raw MediaBox on page {index}: {media}")
            require(all(close_enough(a, b) for a, b in zip(crop, expected[1])),
                    f"raw CropBox on page {index}: {crop}")
            require(info.has_crop_box == expected[2],
                    f"has_crop_box on page {index}")
            require(info.rotation == expected[3],
                    f"normalised rotation on page {index}: {info.rotation}")
            require(close_enough(info.user_unit, expected[4]),
                    f"user_unit on page {index}: {info.user_unit}")
            require(close_enough(info.width, expected[5]) and
                    close_enough(info.height, expected[6]),
                    f"display size on page {index}: {info.width}x{info.height}")
            # The historical symbol must keep the same display size/rotation.
            code, width, height, rotation = page_info_legacy(names, doc, index)
            require(code == OK and close_enough(width, expected[5]) and
                    close_enough(height, expected[6]) and rotation == expected[3],
                    f"legacy page_info changed on page {index}")

        # Struct-size and handle validation.
        short = PageInfoEx()
        short.struct_size = c.sizeof(PageInfoEx) - 1
        require(names["page_info_ex"](doc, 0, c.byref(short)) ==
                INVALID_ARGUMENT, "short page_info_ex struct accepted")
        zero = PageInfoEx()
        zero.struct_size = 0
        require(names["page_info_ex"](doc, 0, c.byref(zero)) ==
                INVALID_ARGUMENT, "zero-struct page_info_ex accepted")
        require(names["page_info_ex"](doc, 0, None) ==
                INVALID_ARGUMENT, "null page_info_ex output accepted")
        require(names["page_info_ex"](None, 0, c.byref(info)) ==
                INVALID_ARGUMENT, "null handle accepted by page_info_ex")
        require(names["page_info_ex"](doc, 12, c.byref(info)) ==
                INVALID_ARGUMENT, "out-of-range page accepted")
        require(info.struct_size == c.sizeof(PageInfoEx),
                "page_info_ex does not write struct_size")

        # Page labels: real start_page, style, start_number, prefix.
        ranges = c.POINTER(PageLabelRange)()
        count = c.c_size_t()
        code = names["page_labels"](doc, c.byref(ranges), c.byref(count))
        require(code == OK and count.value == len(GEOMETRY_LABELS),
                f"page label count ({code}, {count.value})")
        try:
            for index, (start, style, number, prefix) in enumerate(GEOMETRY_LABELS):
                item = ranges[index]
                require(item.start_page == start and item.style == style and
                        item.start_number == number and
                        (item.prefix or b"").decode("utf-8") == prefix,
                        f"page label range {index}: "
                        f"{item.start_page}/{item.style}/{item.start_number}/"
                        f"{item.prefix!r}")
        finally:
            names["page_labels_free"](ranges, count.value)
        require(names["page_labels_free"](None, 0) is None,
                "freeing NULL label ranges failed")
        require(names["page_labels"](None, c.byref(ranges), c.byref(count)) ==
                INVALID_ARGUMENT, "null handle accepted by page_labels")

        # Viewer preferences: /PrintScaling /None plus all boolean keys.
        prefs = ViewPreferences()
        prefs.struct_size = c.sizeof(ViewPreferences)
        code = names["view_preferences"](doc, c.byref(prefs))
        require(code == OK, f"view_preferences failed ({code})")
        require(prefs.hide_toolbar == 1 and prefs.hide_menubar == 1 and
                prefs.hide_window_ui == 1 and prefs.fit_window == 1 and
                prefs.display_doc_title == 1 and prefs.direction == 1 and
                prefs.print_scaling_none == 1,
                "viewer preferences on main fixture")
        short_prefs = ViewPreferences()
        short_prefs.struct_size = c.sizeof(ViewPreferences) - 1
        require(names["view_preferences"](doc, c.byref(short_prefs)) ==
                INVALID_ARGUMENT, "short view_preferences struct accepted")
        require(names["view_preferences"](doc, None) ==
                INVALID_ARGUMENT, "null prefs output accepted")
        require(names["view_preferences"](None, c.byref(prefs)) ==
                INVALID_ARGUMENT, "null handle accepted by view_preferences")
    finally:
        names["close"](doc)

    # --- defaults, no /CropBox, negative rotation -------------------------
    doc = open_doc(names, data_dir / "prefs-appdefault.pdf")
    try:
        info = PageInfoEx()
        info.struct_size = c.sizeof(PageInfoEx)
        require(names["page_info_ex"](doc, 0, c.byref(info)) == OK,
                "appdefault page_info_ex")
        require(info.has_crop_box == 0 and close_enough(info.rotation, 270) and
                close_enough(info.user_unit, 2.0) and
                close_enough(info.width, 600.0) and
                close_enough(info.height, 400.0),
                "appdefault geometry")
        require(close_enough(info.crop_x0, 10.0) and
                close_enough(info.crop_y0, 20.0) and
                close_enough(info.crop_x1, 210.0) and
                close_enough(info.crop_y1, 320.0),
                "appdefault CropBox defaults to MediaBox")
        prefs = ViewPreferences()
        prefs.struct_size = c.sizeof(ViewPreferences)
        require(names["view_preferences"](doc, c.byref(prefs)) == OK and
                prefs.print_scaling_none == 0 and prefs.direction == 0 and
                prefs.hide_toolbar == 0,
                "PrintScaling /AppDefault must not report None")
        ranges = c.POINTER(PageLabelRange)()
        count = c.c_size_t()
        require(names["page_labels"](doc, c.byref(ranges), c.byref(count)) == OK
                and count.value == 0 and not ranges, "no /PageLabels")
    finally:
        names["close"](doc)

    # --- gap labels: real start_page is 2, not logical 5 -------------------
    doc = open_doc(names, data_dir / "page-labels-gap.pdf")
    try:
        ranges = c.POINTER(PageLabelRange)()
        count = c.c_size_t()
        require(names["page_labels"](doc, c.byref(ranges), c.byref(count)) == OK
                and count.value == 1, "gap label count")
        try:
            item = ranges[0]
            require(item.start_page == 2 and item.style == 0 and
                    item.start_number == 5 and item.prefix == b"P-",
                    "gap label range")
        finally:
            names["page_labels_free"](ranges, count.value)
    finally:
        names["close"](doc)

    # --- locked document: geometry/preferences/labels require unlock -------
    doc = open_doc(names, data_dir / "encrypted-rc4.pdf")
    try:
        info = PageInfoEx()
        info.struct_size = c.sizeof(PageInfoEx)
        require(names["page_info_ex"](doc, 0, c.byref(info)) == SECURITY,
                "locked page_info_ex must fail with SECURITY")
        prefs = ViewPreferences()
        prefs.struct_size = c.sizeof(ViewPreferences)
        require(names["view_preferences"](doc, c.byref(prefs)) == SECURITY,
                "locked view_preferences must fail with SECURITY")
        ranges = c.POINTER(PageLabelRange)()
        count = c.c_size_t()
        require(names["page_labels"](doc, c.byref(ranges), c.byref(count)) ==
                SECURITY, "locked page_labels must fail with SECURITY")
        require(not ranges and count.value == 0, "locked labels allocated")
        require(names["unlock"](doc, b"secret") == OK, "unlock")
        require(names["page_info_ex"](doc, 0, c.byref(info)) == OK and
                close_enough(info.width, 595.0) and
                close_enough(info.height, 842.0), "unlocked geometry")
        require(names["view_preferences"](doc, c.byref(prefs)) == OK and
                prefs.print_scaling_none == 0, "unlocked preferences")
        require(names["page_labels"](doc, c.byref(ranges), c.byref(count)) == OK
                and count.value == 0, "unlocked labels")
    finally:
        names["close"](doc)

    checks = "geometry=12 prefs=3 labels=3 locked=1 legacy=12"
    print(f"page geometry: ok (ABI 2, qwv_page_info_ex/view_preferences/"
          f"page_labels; {checks})")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("library", type=Path)
    parser.add_argument("--data-dir", type=Path, default=DEFAULT_DATA)
    args = parser.parse_args()
    data_dir = args.data_dir.resolve(strict=True)
    lib, names, present = bind(args.library)
    if all(present.values()):
        verify_new(names, data_dir)
    elif not any(present.values()):
        verify_legacy(names, data_dir)
    else:
        raise RuntimeError(f"partial U08 export set: {present}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
