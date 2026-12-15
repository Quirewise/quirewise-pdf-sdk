#!/usr/bin/env python3
"""Generate the deterministic U08 page geometry, page label and preference PDFs.

Samples (all synthetic, stdlib only, byte-for-byte reproducible):

  geometry-labels-prefs.pdf 12 pages
      * non-zero CropBox origin [20 30 220 330] and [10 20 110 70]
      * /Rotate 0/90/180/270 plus normalisation cases 450 and -90
      * /UserUnit 2 on four pages and 1 elsewhere
      * pages without /CropBox (effective crop = /MediaBox)
      * /PageLabels with every style (D/r/R/a/A), prefixes and /St
      * /ViewerPreferences including /PrintScaling /None
  page-labels-gap.pdf 4 pages
      * /PageLabels starts at real page 2; pages 0 and 1 keep the PDF default
        decimal labels ("1", "2")
  prefs-appdefault.pdf 1 page
      * /PrintScaling /AppDefault, no /CropBox, /Rotate -90, /UserUnit 2

Coordinate contract (same as U04):

  * PDF user space: origin at the lower-left of the MediaBox, y up, user units.
    `media_box` and `crop_box` are raw user-space rectangles: unrotated and NOT
    multiplied by /UserUnit.
  * Display space: origin at the top-left of the rotated effective CropBox,
    x right, y down, unit = display point (user unit * /UserUnit). `width` and
    `height` are the display size; /UserUnit is applied exactly once.
  * /Rotate is applied clockwise. The forward mapping from a user-space point
    (x, y) to display space, with crop=(cx0, cy0, cx1, cy1) and uu=/UserUnit:

        rotate    display x          display y
        0         (x - cx0) * uu     (cy1 - y) * uu
        90        (y - cy0) * uu     (x - cx0) * uu
        180       (cx1 - x) * uu     (y - cy0) * uu
        270       (cy1 - y) * uu     (cx1 - x) * uu

  * Logical page labels are separate from the real 0-based page index. A page
    before the first /PageLabels range, or a document without /PageLabels,
    uses the PDF default decimal numbering (1, 2, ...). The implementation only
    reads the /Nums array of /PageLabels; /Kids trees are not expanded.

Run:
    python view/tests/generate_geometry_samples.py
    python view/tests/generate_geometry_samples.py --table geometry-table.json
"""
import argparse
import json
import os

HERE = os.path.dirname(os.path.abspath(__file__))
DEFAULT_OUT = os.path.join(HERE, "data", "pdf")

# (name, style_code, style_name, start_number, prefix)
STYLE_NAMES = {0: "D", 1: "R", 2: "r", 3: "A", 4: "a"}

COORDS_BLOCK = (30.0, 40.0, 90.0, 120.0)      # user-space [x0, y0, x1, y1]
USERUNIT2_BLOCK = (20.0, 30.0, 50.0, 60.0)
NO_CROP_BLOCK = (20.0, 30.0, 60.0, 80.0)
PLAIN_BLOCK = (20.0, 40.0, 80.0, 120.0)

GEOMETRY_PAGES = [
    # (media, crop or None, rotate, user_unit, label, block)
    ((0, 0, 300, 400), (20, 30, 220, 330), 0, 1.0, "Cover 1", COORDS_BLOCK),
    ((0, 0, 300, 400), (20, 30, 220, 330), 90, 1.0, "Cover 2", COORDS_BLOCK),
    ((0, 0, 300, 400), (20, 30, 220, 330), 180, 1.0, "i", COORDS_BLOCK),
    ((0, 0, 300, 400), (20, 30, 220, 330), 270, 1.0, "ii", COORDS_BLOCK),
    ((0, 0, 120, 80), (10, 20, 110, 70), 0, 2.0, "IV", USERUNIT2_BLOCK),
    ((0, 0, 120, 80), (10, 20, 110, 70), 90, 2.0, "V", USERUNIT2_BLOCK),
    ((0, 0, 120, 80), (10, 20, 110, 70), 180, 2.0, "App-b", USERUNIT2_BLOCK),
    ((0, 0, 120, 80), (10, 20, 110, 70), 270, 2.0, "App-c", USERUNIT2_BLOCK),
    ((10, 20, 210, 320), None, 90, 1.0, "AA", NO_CROP_BLOCK),
    ((10, 20, 210, 320), None, 270, 2.0, "AB", NO_CROP_BLOCK),
    ((0, 0, 300, 400), (20, 30, 220, 330), 450, 1.0, "AC", COORDS_BLOCK),
    ((0, 0, 300, 400), (20, 30, 220, 330), -90, 1.0, "AD", COORDS_BLOCK),
]

GEOMETRY_LABELS = [
    (0, 0, 1, "Cover "),   # /D, /St 1, prefix "Cover "
    (2, 2, 1, ""),         # /r, default /St 1
    (4, 1, 4, ""),         # /R, /St 4
    (6, 4, 2, "App-"),     # /a, /St 2, prefix "App-"
    (8, 3, 27, ""),        # /A, /St 27 -> AA, AB, AC, AD
]

GEOMETRY_PREFS = {
    "HideToolbar": True,
    "HideMenubar": True,
    "HideWindowUI": True,
    "FitWindow": True,
    "DisplayDocTitle": True,
    "Direction": "R2L",
    "PrintScaling": "None",
}

GAP_PAGES = [
    ((0, 0, 200, 300), None, 0, 1.0, "1", PLAIN_BLOCK),
    ((0, 0, 200, 300), None, 0, 1.0, "2", PLAIN_BLOCK),
    ((0, 0, 200, 300), None, 0, 1.0, "P-5", PLAIN_BLOCK),
    ((0, 0, 200, 300), None, 0, 1.0, "P-6", PLAIN_BLOCK),
]
GAP_LABELS = [(2, 0, 5, "P-")]

APPDEFAULT_PAGES = [
    ((10, 20, 210, 320), None, -90, 2.0, "1", NO_CROP_BLOCK),
]
APPDEFAULT_PREFS = {"PrintScaling": "AppDefault"}


def normalize_rotation(rotate):
    value = rotate % 360
    if value < 0:
        value += 360
    if value % 90 != 0:
        value = ((value + 45) // 90) * 90
        value %= 360
    return value


def display_rect(crop, rotate, uu, user_rect):
    """Map a user-space rectangle through /Rotate and /UserUnit exactly once."""
    cx0, cy0, cx1, cy1 = crop
    x0, y0, x1, y1 = user_rect
    rotate = normalize_rotation(rotate)

    def point(x, y):
        if rotate == 0:
            return (x - cx0) * uu, (cy1 - y) * uu
        if rotate == 90:
            return (y - cy0) * uu, (x - cx0) * uu
        if rotate == 180:
            return (cx1 - x) * uu, (y - cy0) * uu
        return (cy1 - y) * uu, (cx1 - x) * uu

    ax, ay = point(x0, y0)
    bx, by = point(x1, y1)
    return [min(ax, bx), min(ay, by), max(ax, bx), max(ay, by)]


def display_size(media, crop, rotate, uu):
    box = crop if crop is not None else media
    cw = abs(box[2] - box[0])
    ch = abs(box[3] - box[1])
    if normalize_rotation(rotate) in (90, 270):
        return ch * uu, cw * uu
    return cw * uu, ch * uu


def format_label(style_code, start_number, prefix, page_index, start_page):
    number = start_number + (page_index - start_page)
    if number <= 0:
        return prefix + str(number)
    if style_code == 0:
        return prefix + str(number)
    if style_code in (1, 2):
        return prefix + roman(number, upper=(style_code == 1))
    if style_code in (3, 4):
        return prefix + alpha(number, upper=(style_code == 3))
    return prefix + str(number)


def roman(number, upper):
    table = [
        (1000, "M"), (900, "CM"), (500, "D"), (400, "CD"),
        (100, "C"), (90, "XC"), (50, "L"), (40, "XL"),
        (10, "X"), (9, "IX"), (5, "V"), (4, "IV"), (1, "I"),
    ]
    if number > 3999:
        return str(number)
    out = []
    rest = number
    for value, token in table:
        while rest >= value:
            out.append(token)
            rest -= value
    text = "".join(out)
    return text if upper else text.lower()


def alpha(number, upper):
    out = []
    rest = number
    while rest > 0:
        rest -= 1
        out.append(chr((65 if upper else 97) + rest % 26))
        rest //= 26
    text = "".join(reversed(out))
    return text if upper else text.lower()


def logical_label(ranges, page_index, page_count):
    """Apply the documented /PageLabels rule; ranges are (start_page, code, st, prefix)."""
    if page_index < 0 or page_index >= page_count:
        raise ValueError("page index out of range")
    best = None
    for start_page, style_code, start_number, prefix in ranges:
        if start_page <= page_index and (best is None or start_page >= best[0]):
            best = (start_page, style_code, start_number, prefix)
    if best is None:
        # Before the first range (or no explicit labels): default decimal, 1-based.
        return str(page_index + 1)
    return format_label(best[1], best[2], best[3], page_index, best[0])


def content_stream(block, rgb=(0.10, 0.40, 0.80)):
    x0, y0, x1, y1 = block
    return "%.2f %.2f %.2f rg %g %g %g %g re f\n" % (
        rgb[0], rgb[1], rgb[2], x0, y0, x1 - x0, y1 - y0
    )


def labels_object_text(ranges):
    parts = []
    for start_page, style_code, start_number, prefix in ranges:
        parts.append(
            "%d << /S /%s /St %d /P (%s) >>"
            % (start_page, STYLE_NAMES[style_code], start_number, prefix)
        )
    return "<< /Nums [%s] >>" % " ".join(parts)


def prefs_object_text(prefs):
    parts = []
    for key in ("HideToolbar", "HideMenubar", "HideWindowUI", "FitWindow",
                "DisplayDocTitle"):
        if key in prefs:
            parts.append("/%s %s" % (key, "true" if prefs[key] else "false"))
    if "Direction" in prefs:
        parts.append("/Direction /%s" % prefs["Direction"])
    if "PrintScaling" in prefs:
        parts.append("/PrintScaling /%s" % prefs["PrintScaling"])
    return "<< %s >>" % " ".join(parts)


def build_pdf(pages, label_ranges, prefs):
    objects = []
    page_count = len(pages)
    catalog = "<< /Type /Catalog /Pages 2 0 R"
    if label_ranges is not None:
        catalog += " /PageLabels " + labels_object_text(label_ranges)
    if prefs is not None:
        catalog += " /ViewerPreferences " + prefs_object_text(prefs)
    catalog += " >>"
    objects.append(catalog)
    kids = " ".join("%d 0 R" % (3 + i) for i in range(page_count))
    objects.append("<< /Type /Pages /Kids [%s] /Count %d >>" % (kids, page_count))
    first_content = 3 + page_count
    for i, (media, crop, rotate, uu, _label, block) in enumerate(pages):
        page = "<< /Type /Page /Parent 2 0 R /MediaBox [%g %g %g %g]" % media
        if crop is not None:
            page += " /CropBox [%g %g %g %g]" % crop
        page += " /Rotate %d" % rotate
        if uu != 1.0:
            page += " /UserUnit %g" % uu
        page += " /Resources << >> /Contents %d 0 R >>" % (first_content + i)
        objects.append(page)
    for _media, _crop, _rotate, _uu, _label, block in pages:
        body = content_stream(block).encode("ascii")
        objects.append("<< /Length %d >>\nstream\n%sendstream" % (len(body), body.decode("ascii")))
    out = bytearray(b"%PDF-1.7\n%\xe2\xe3\xcf\xd3\n")
    offsets = []
    for i, obj in enumerate(objects):
        offsets.append(len(out))
        out += ("%d 0 obj\n%s\nendobj\n" % (i + 1, obj)).encode("ascii")
    xref = len(out)
    out += ("xref\n0 %d\n" % (len(objects) + 1)).encode("ascii")
    out += b"0000000000 65535 f \n"
    for offset in offsets:
        out += ("%010d 00000 n \n" % offset).encode("ascii")
    out += (
        "trailer\n<< /Size %d /Root 1 0 R >>\nstartxref\n%d\n%%%%EOF\n"
        % (len(objects) + 1, xref)
    ).encode("ascii")
    return bytes(out)


def table_for(name, pages, label_ranges, prefs):
    rows = []
    for index, (media, crop, rotate, uu, label, block) in enumerate(pages):
        effective_crop = crop if crop is not None else media
        width, height = display_size(media, crop, rotate, uu)
        if label_ranges is None:
            expected_label = logical_label([], index, len(pages))
        else:
            expected_label = logical_label(label_ranges, index, len(pages))
        assert expected_label == label, (name, index, expected_label, label)
        rows.append(
            {
                "index": index,
                "media_box": list(media),
                "has_crop_box": crop is not None,
                "crop_box": list(effective_crop),
                "rotate": rotate,
                "rotation": normalize_rotation(rotate),
                "user_unit": uu,
                "display_width_pt": width,
                "display_height_pt": height,
                "label": label,
                "block": {
                    "user_rect": list(block),
                    "display_rect_pt": display_rect(effective_crop, rotate, uu, block),
                },
            }
        )
    doc = {
        "page_count": len(pages),
        "label_ranges": [] if label_ranges is None else [
            {
                "start_page": start,
                "style": style_code,
                "style_name": STYLE_NAMES[style_code],
                "start_number": number,
                "prefix": prefix,
            }
            for start, style_code, number, prefix in label_ranges
        ],
        "viewer_preferences": prefs,
        "pages": rows,
    }
    return doc


def build_all():
    geometry = build_pdf(GEOMETRY_PAGES, GEOMETRY_LABELS, GEOMETRY_PREFS)
    gap = build_pdf(GAP_PAGES, GAP_LABELS, None)
    appdefault = build_pdf(APPDEFAULT_PAGES, None, APPDEFAULT_PREFS)
    files = {
        "geometry-labels-prefs.pdf": geometry,
        "page-labels-gap.pdf": gap,
        "prefs-appdefault.pdf": appdefault,
    }
    table = {
        "schema": 1,
        "generated_by": "view/tests/generate_geometry_samples.py",
        "coordinate_frames": {
            "user_space": "PDF default user space: MediaBox lower-left origin, y up, user units; raw boxes are unrotated and before /UserUnit",
            "display_space": "rotated CropBox, top-left origin, y down, display points = user units * /UserUnit (once)",
            "rotate_direction": "clockwise; normalised to 0/90/180/270",
            "label_rule": "largest /PageLabels start_page <= real page index; before first range or no /PageLabels -> default decimal 1-based",
        },
        "files": {
            "geometry-labels-prefs.pdf": table_for(
                "geometry-labels-prefs.pdf", GEOMETRY_PAGES, GEOMETRY_LABELS, GEOMETRY_PREFS),
            "page-labels-gap.pdf": table_for(
                "page-labels-gap.pdf", GAP_PAGES, GAP_LABELS, None),
            "prefs-appdefault.pdf": table_for(
                "prefs-appdefault.pdf", APPDEFAULT_PAGES, None, APPDEFAULT_PREFS),
        },
    }
    return files, table


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", default=DEFAULT_OUT, help="directory for the PDFs")
    parser.add_argument("--table", help="write the expectation table as JSON")
    args = parser.parse_args()
    os.makedirs(args.out, exist_ok=True)
    files, table = build_all()
    for name, data in files.items():
        path = os.path.join(args.out, name)
        with open(path, "wb") as handle:
            handle.write(data)
        print("wrote %s (%d bytes)" % (path, len(data)))
    if args.table:
        with open(args.table, "w", encoding="utf-8", newline="\n") as handle:
            json.dump(table, handle, ensure_ascii=False, indent=2)
            handle.write("\n")
        print("wrote %s" % args.table)


if __name__ == "__main__":
    main()
