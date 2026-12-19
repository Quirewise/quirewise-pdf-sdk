#!/usr/bin/env python3
"""Exercise the ABI 3 shared library with a self-contained two-page PDF.

The synthetic PDF has a 640x480 RGB scan with four colored quadrants and a
320x160 Type 3 text page. It validates the version gate, open/close,
page geometry, page raster (pixel orientation), text snapshot/search/selection
and pre-start cancellation without downloading fixtures or packages.

Usage:
  verify_native.py dist/quirewise.dll [--fixture build/smoke.pdf]
"""
import argparse
import base64
import ctypes as c
import pathlib
import sys
from pathlib import Path

from qwv_ctypes import (
    ABI_VERSION, PURPOSE_VIEW, QwvPageInfo, QwvRasterReport, QwvRasterRequest,
    QwvTextInfo, QwvTextSearchResult, bind, check_status, gate, open_options,
    require,
)

# Original 64x48 JPEG with red/green/blue/yellow quadrants, quality 93, 4:4:4.
QUADRANTS = base64.b64decode(
    '/9j/4AAQSkZJRgABAQAAAQABAAD/2wBDAAICAgICAQICAgIDAgIDAwYEAwMDAwcFBQQGCAcJCAgHCAgJ'
    'Cg0LCQoMCggICw8LDA0ODg8OCQsQERAOEQ0ODg7/2wBDAQIDAwMDAwcEBAcOCQgJDg4ODg4ODg4ODg4O'
    'Dg4ODg4ODg4ODg4ODg4ODg4ODg4ODg4ODg4ODg4ODg4ODg4ODg7/wAARCAAwAEADAREAAhEBAxEB/8QA'
    'FwABAQEBAAAAAAAAAAAAAAAAAAkKCP/EABQQAQAAAAAAAAAAAAAAAAAAAAD/xAAXAQEBAQEAAAAAAAAA'
    'AAAAAAAACAoJ/8QAFBEBAAAAAAAAAAAAAAAAAAAAAP/aAAwDAQACEQMRAD8A4vSm7+AAAKUJbYVwAAE1'
    '1SN1AAAClCW2FcAABNdUjdQAAApQlthXAAAQbbTHVgAABsUYA1UAAAMdbf4lcAABsUYA1UAAAMdbf4lc'
    'AABsUYA1UAAAP//Z'
)


def fixture():
    comment = b'\xff\xfe' + (60002).to_bytes(2, 'big') + b'x' * 60000
    jpeg = QUADRANTS[:20] + comment * 4 + QUADRANTS[20:]

    def stream(payload, attrs=b''):
        return (b'<< ' + attrs + b' /Length %d >>\nstream\n' % len(payload)
                + payload + b'\nendstream')

    objects = [
        b'<< /Type /Catalog /Pages 2 0 R >>',
        b'<< /Type /Pages /Kids [3 0 R 6 0 R] /Count 2 >>',
        b'<< /Type /Page /Parent 2 0 R /MediaBox [0 0 640 480] /Contents 4 0 R '
        b'/Resources << /XObject << /Scan 5 0 R >> >> >>',
        stream(b'q 640 0 0 480 0 0 cm /Scan Do Q'),
        stream(jpeg, b'/Type /XObject /Subtype /Image /Width 64 /Height 48 '
                     b'/ColorSpace /DeviceRGB /BitsPerComponent 8 /Filter /DCTDecode'),
        b'<< /Type /Page /Parent 2 0 R /MediaBox [0 0 320 160] /Contents 7 0 R '
        b'/Resources << /Font << /F 8 0 R >> >> >>',
        stream(b'BT /F 48 Tf 40 70 Td [(L) 10 (L)] TJ ET'),
        b'<< /Type /Font /Subtype /Type3 /FontBBox [0 0 600 800] '
        b'/FontMatrix [0.001 0 0 0.001 0 0] /CharProcs << /L 9 0 R >> '
        b'/Encoding << /Type /Encoding /Differences [76 /L] >> '
        b'/FirstChar 76 /LastChar 76 /Widths [650] /Resources << >> >>',
        stream(b'650 0 d0 0 0 0 rg 0 0 150 800 re 150 0 450 150 re f'),
    ]
    pdf = bytearray(b'%PDF-1.5\n%\x80\x90\xa0\xb0\n')
    entries = [b'0000000000 65535 f \n']
    for index, obj in enumerate(objects, 1):
        entries.append(b'%010d 00000 n \n' % len(pdf))
        pdf += b'%d 0 obj\n' % index + obj + b'\nendobj\n'
    xref = len(pdf)
    pdf += b'xref\n0 %d\n' % len(entries) + b''.join(entries)
    pdf += (b'trailer\n<< /Size %d /Root 1 0 R >>\nstartxref\n%d\n%%%%EOF\n'
            % (len(entries), xref))
    return pdf


def render(lib, doc, page, request=None):
    report = gate(QwvRasterReport)
    request_ref = c.byref(request) if request is not None else None
    code = lib.qwv_raster(doc, page, request_ref, c.byref(report))
    require(code == 0, f"raster failed on page {page + 1} ({code})")
    require(report.pixels and report.bytes == report.width * report.height * 4,
            "incomplete raster")
    data = c.string_at(report.pixels, report.bytes)
    width, height = report.width, report.height
    lib.qwv_raster_free(c.byref(report))
    return data, width, height


def verify(library, data):
    lib = bind(library)
    require(lib.qwv_abi_version() == ABI_VERSION,
            f"unexpected ABI {lib.qwv_abi_version()}")
    require(lib.qwv_abi_check(ABI_VERSION) == 0, "abi_check failed")
    import tempfile
    with tempfile.TemporaryDirectory() as folder:
        source = Path(folder, "sample.pdf")
        source.write_bytes(data)
        options = open_options()
        doc = c.c_void_p()
        code = lib.qwv_open_document(str(source).encode("utf-8"),
                                     c.byref(options), c.byref(doc))
        require(code == 0 and doc.value, f"open failed ({code})")
        try:
            source.rename(source.with_suffix(".moved")).unlink()
            pages = c.c_size_t()
            check_status(lib.qwv_page_count(doc, c.byref(pages)), 0,
                         "page count")
            require(pages.value == 2, "invalid page count")
            for index, dims in enumerate([(640.0, 480.0), (320.0, 160.0)]):
                info = gate(QwvPageInfo)
                check_status(lib.qwv_page_geometry(doc, index, c.byref(info)),
                             0, "page geometry")
                require((info.width, info.height) == dims
                        and info.rotation == 0 and info.user_unit == 1.0,
                        f"page {index + 1} geometry changed")
            text, width, height = render(lib, doc, 1)
            require((width, height) == (320, 160), "text raster size")
            ink = sum(value < 128 for value in text[::4])
            require(150 < ink < 5000, f"unexpected text coverage ({ink})")
            scan, width, height = render(lib, doc, 0)
            require((width, height) == (640, 480), "scan raster size")
            for x, y, rgb in [(160, 120, (255, 0, 0)),
                              (480, 120, (0, 255, 0)),
                              (160, 360, (0, 0, 255)),
                              (480, 360, (255, 255, 0))]:
                offset = (640 * y + x) * 4
                pixel = scan[offset:offset + 4]
                require(max(abs(a - b) for a, b in zip(pixel, (*rgb, 255)))
                        <= 12,
                        f"scan color or orientation changed at {x},{y}: "
                        f"{tuple(pixel)}")
            snapshot = c.c_void_p()
            check_status(lib.qwv_text_snapshot_open(doc, 1, 0,
                                                    c.byref(snapshot)), 0,
                         "text snapshot")
            try:
                info = gate(QwvTextInfo)
                check_status(lib.qwv_text_info(snapshot, c.byref(info)), 0,
                             "text info")
                require(info.line_count >= 1 and info.cluster_count >= 2,
                        "text snapshot is empty")
                source = lib.qwv_text_source_text(snapshot, None)
                require(source in (b"LL", b"L L"), "unexpected text")
                normalized = lib.qwv_text_normalized_text(snapshot, None)
                require(normalized == b"ll", "unexpected normalized text")
                result = gate(QwvTextSearchResult)
                check_status(lib.qwv_text_search(snapshot, b"ll", 0,
                                                 c.byref(result)), 0, "search")
                require(result.found == 1 and result.norm_start_u16 == 0,
                        "search result changed")
                selection = c.c_void_p()
                check_status(lib.qwv_text_select_logical(snapshot, 0, 2,
                                                         c.byref(selection)),
                             0, "selection")
                require(selection.value, "selection is empty")
                require(lib.qwv_text_selection_cluster_count(selection) >= 2,
                        "selection did not expand to clusters")
                lib.qwv_text_selection_close(selection)
            finally:
                lib.qwv_text_snapshot_close(snapshot)
            operation = c.c_uint64()
            check_status(lib.qwv_operation_open(c.byref(operation)), 0,
                         "operation open")
            check_status(lib.qwv_operation_cancel(operation.value), 0,
                         "operation pre-cancel")
            request = gate(QwvRasterRequest, purpose=PURPOSE_VIEW, scale=1.0,
                           max_pixels=0, operation_id=operation.value)
            report = gate(QwvRasterReport)
            check_status(lib.qwv_raster(doc, 0, c.byref(request),
                                        c.byref(report)), -12,
                         "pre-cancelled raster")
            require(not report.pixels and report.bytes == 0,
                    "cancelled raster allocated pixels")
            check_status(lib.qwv_operation_release(operation.value), 0,
                         "operation release")
        finally:
            lib.qwv_close(doc)
    print(f"verify_native: ok (abi=3 pages=2 ink={ink} text={info.cluster_count} "
          f"clusters, scan quadrants and cancellation verified)")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("library", type=Path)
    parser.add_argument("--fixture", type=Path,
                        help="write the generated two-page PDF here")
    args = parser.parse_args()
    data = fixture()
    if args.fixture:
        args.fixture.parent.mkdir(parents=True, exist_ok=True)
        args.fixture.write_bytes(data)
    verify(args.library, data)
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except RuntimeError as error:
        print(f"verify_native: {error}", file=sys.stderr)
        sys.exit(1)
