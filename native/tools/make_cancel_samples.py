#!/usr/bin/env python3
"""Generate deterministic long-running PDFs for U07 cancellation/limit tests.

Outputs (default: directory given by --out):
  scan-large.pdf    page 1: one large DeviceGray image (a scan-like page);
                    page 2: a small vector page usable after a cancelled call.
  vector-heavy.pdf  page 1: many filled rectangles plus a long polyline;
                    page 2: the same small vector page.

The files are public synthetic fixtures: no private document is copied. The
generator is deterministic (fixed seed-free pixel formula and content stream).
"""
import argparse
import io
import os
import sys
import zlib

PAGE_W = 600.0
PAGE_H = 800.0


def _small_page_content():
    """Second page: a handful of solid shapes, fast and unambiguous."""
    return (b"q\n"
            b"1 0 0 rg 40 40 200 120 re f\n"
            b"0 0 1 rg 300 500 120 120 re f\n"
            b"0 g 0 0 1 RG 2 w 40 700 m 560 700 l S\n"
            b"Q\n")


def _scan_image(width, height):
    """Deterministic pseudo-scan: smooth gradient plus a diagonal band."""
    rows = []
    for y in range(height):
        row = bytearray(width)
        base = (y * 255) // max(1, height - 1)
        for x in range(width):
            band = 120 if ((x * 3 + y) // 17) % 23 < 3 else 0
            value = (base + (x * 255) // max(1, width - 1) + band) // 2
            row[x] = 255 if value > 255 else value
        rows.append(bytes(row))
    return b"".join(rows)


def _image_xobject(width, height, data, filter_name=b"FlateDecode"):
    compressed = zlib.compress(data, 6)
    return (b"<< /Type /XObject /Subtype /Image /Width %d /Height %d "
            b"/ColorSpace /DeviceGray /BitsPerComponent 8 "
            b"/Filter /%s /Length %d >>\nstream\n"
            % (width, height, filter_name, len(compressed))
            + compressed + b"\nendstream")


def _rgb_scan(width, height):
    """Deterministic raw RGB scan (Flate-compressed), no Pillow required."""
    rows = []
    for y in range(height):
        row = bytearray(width * 3)
        for x in range(width):
            i = x * 3
            row[i] = (x * 255) // max(1, width - 1)
            row[i + 1] = (y * 255) // max(1, height - 1)
            row[i + 2] = ((x * 3 + y * 5) // 7) & 0xFF
        rows.append(bytes(row))
    return b"".join(rows)


def _rgb_image_xobject(width, height):
    compressed = zlib.compress(_rgb_scan(width, height), 6)
    return (b"<< /Type /XObject /Subtype /Image /Width %d /Height %d "
            b"/ColorSpace /DeviceRGB /BitsPerComponent 8 "
            b"/Filter /FlateDecode /Length %d >>\nstream\n"
            % (width, height, len(compressed))
            + compressed + b"\nendstream")


def _jpeg_scan(width, height):
    """Returns JPEG bytes for a deterministic scan-like RGB image, or None when
    Pillow is unavailable (caller falls back to the raw grayscale image)."""
    try:
        from PIL import Image
    except ImportError:
        return None
    # Build a small deterministic gradient and scale it up; this keeps the
    # generator fast while the JPEG still decodes to a multi-megapixel image.
    base_w, base_h = 64, 64
    small = bytearray(base_w * base_h * 3)
    for y in range(base_h):
        for x in range(base_w):
            i = (y * base_w + x) * 3
            small[i] = (x * 4 + y * 2) & 0xFF
            small[i + 1] = (y * 4 + 40) & 0xFF
            small[i + 2] = ((x * 3 + y * 5) + 90) & 0xFF
    image = Image.frombytes("RGB", (base_w, base_h), bytes(small))
    image = image.resize((width, height), Image.BILINEAR)
    buffer = io.BytesIO()
    image.save(buffer, format="JPEG", quality=85, optimize=False)
    return buffer.getvalue()


def _build_pdf(pages, out_path):
    """pages: list of (content_bytes, resources_bytes, extra_objects).

    extra_objects is a list of complete object bodies; page content and
    resources are always objects. Object numbering is 1 catalog, 2 pages,
    then per page: page, contents, resources, extras.
    """
    objects = []
    objects.append(b"<< /Type /Catalog /Pages 2 0 R >>")
    kids = []
    page_objs = []
    next_id = 3
    # First pass: reserve page object ids, then content/resources/extras.
    page_ids = []
    for _page in pages:
        page_ids.append(next_id)
        next_id += 4  # page, content, resources, extra (extra may be empty)
    kids = " ".join("%d 0 R" % pid for pid in page_ids)
    objects.append(("<< /Type /Pages /Kids [%s] /Count %d >>"
                    % (kids, len(pages))).encode())
    body = {}
    for index, page in enumerate(pages):
        content, resources, extra = page[0], page[1], page[2]
        compress_content = len(page) > 3 and page[3]
        pid = page_ids[index]
        content_id = pid + 1
        res_id = pid + 2
        extra_id = pid + 3
        body[pid] = ("<< /Type /Page /Parent 2 0 R "
                     "/MediaBox [0 0 %g %g] /Resources %d 0 R "
                     "/Contents %d 0 R >>"
                     % (PAGE_W, PAGE_H, res_id, content_id)).encode()
        if compress_content:
            payload = zlib.compress(content, 9)
            body[content_id] = (b"<< /Length %d /Filter /FlateDecode >>\n"
                                b"stream\n" % len(payload)
                                + payload + b"\nendstream")
        else:
            body[content_id] = (b"<< /Length %d >>\nstream\n" % len(content)
                                + content + b"\nendstream")
        body[res_id] = resources
        if extra is not None:
            body[extra_id] = extra
    out = bytearray(b"%PDF-1.4\n%\xe2\xe3\xcf\xd3\n")
    offsets = {}
    for oid in range(1, next_id):
        payload = objects[oid - 1] if oid <= 2 else body.get(oid)
        if payload is None:
            payload = b"null"
        offsets[oid] = len(out)
        out += b"%d 0 obj\n" % oid + payload + b"\nendobj\n"
    xref_at = len(out)
    out += b"xref\n0 %d\n" % next_id
    out += b"0000000000 65535 f \n"
    for oid in range(1, next_id):
        out += b"%010d 00000 n \n" % offsets[oid]
    out += (b"trailer\n<< /Size %d /Root 1 0 R >>\nstartxref\n%d\n%%%%EOF\n"
            % (next_id, xref_at))
    with open(out_path, "wb") as fh:
        fh.write(out)
    return len(out)


def build_scan(out_path, image_w=1400, image_h=1000, scan_format="auto"):
    jpeg = None
    if scan_format in ("auto", "jpeg"):
        jpeg = _jpeg_scan(image_w, image_h)
    if jpeg is not None:
        image = (b"<< /Type /XObject /Subtype /Image /Width %d /Height %d "
                 b"/ColorSpace /DeviceRGB /BitsPerComponent 8 "
                 b"/Filter /DCTDecode /Length %d >>\nstream\n"
                 % (image_w, image_h, len(jpeg))
                 + jpeg + b"\nendstream")
    elif scan_format == "rgb":
        image = _rgb_image_xobject(image_w, image_h)
    else:
        data = _scan_image(image_w, image_h)
        image = _image_xobject(image_w, image_h, data)
    # Page 1: full-page scan. u = 600/image_w, v = 800/image_h.
    content = (b"q\n%g 0 0 %g 0 0 cm\n/Im0 Do\nQ\n"
               % (PAGE_W / image_w, PAGE_H / image_h))
    # Page 1 objects: 3 page, 4 contents, 5 resources, 6 image XObject.
    resources = b"<< /XObject << /Im0 6 0 R >> >>"
    pages = [(content, resources, image),
             (_small_page_content(), b"<< >>", None)]
    return _build_pdf(pages, out_path)


def build_vector(out_path, rects=120, polyline_segments=20000):
    lines = [b"q\n"]
    # Many small filled rectangles spread over the page: raster fill cost.
    for i in range(rects):
        x = 10 + (i * 37) % 500
        y = 10 + (i * 53) % 700
        w = 20 + (i % 7) * 8
        h = 20 + (i % 5) * 10
        lines.append(b"%g %g %g %g re f\n" % (x, y, w, h))
    lines.append(b"0.1 0.4 0.8 rg\n")
    for i in range(rects):
        x = 20 + (i * 41) % 480
        y = 20 + (i * 29) % 660
        lines.append(b"%g %g 30 24 re f\n" % (x, y))
    # Long polyline: interpreter emits per-segment ops and one heavy stroke.
    lines.append(b"0 g 1 w\n")
    lines.append(b"10 10 m\n")
    for i in range(polyline_segments):
        x = 10 + (i * 7) % 580
        y = 10 + (i * 11) % 780
        lines.append(b"%d %d l\n" % (x, y))
    lines.append(b"S\nQ\n")
    content = b"".join(lines)
    pages = [(content, b"<< >>", None),
             (_small_page_content(), b"<< >>", None)]
    return _build_pdf(pages, out_path)


def build_render_heavy(out_path, moves=400000):
    """Page 1 has a huge, cheap content stream: the render interpreter emits
    one display-list op per move, while the raster executor does almost no
    pixel work. Used to cancel inside the display-list construction phase."""
    lines = [b"q\n"]
    for i in range(moves):
        lines.append(b"%d %d m\n" % ((i * 7) % 600, (i * 11) % 800))
    lines.append(b"n\nQ\n")
    content = b"".join(lines)
    pages = [(content, b"<< >>", None, True),
             (_small_page_content(), b"<< >>", None)]
    return _build_pdf(pages, out_path)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--out", default=".")
    parser.add_argument("--rects", type=int, default=120)
    parser.add_argument("--segments", type=int, default=20000)
    parser.add_argument("--moves", type=int, default=400000)
    parser.add_argument("--image-width", type=int, default=1400)
    parser.add_argument("--image-height", type=int, default=1000)
    parser.add_argument("--scan-format", choices=("auto", "jpeg", "raw", "rgb"),
                        default="auto")
    opts = parser.parse_args()
    os.makedirs(opts.out, exist_ok=True)
    scan_path = os.path.join(opts.out, "scan-large.pdf")
    vector_path = os.path.join(opts.out, "vector-heavy.pdf")
    render_path = os.path.join(opts.out, "render-heavy.pdf")
    scan_size = build_scan(scan_path, opts.image_width, opts.image_height,
                           opts.scan_format)
    vector_size = build_vector(vector_path, opts.rects, opts.segments)
    render_size = build_render_heavy(render_path, opts.moves)
    print("scan-large.pdf %d bytes" % scan_size)
    print("vector-heavy.pdf %d bytes" % vector_size)
    print("render-heavy.pdf %d bytes" % render_size)
    return 0


if __name__ == "__main__":
    sys.exit(main())
