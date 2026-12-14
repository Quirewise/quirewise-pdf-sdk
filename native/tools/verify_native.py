"""Exercise the public native ABI without downloading test documents or packages."""
import argparse
import base64
import ctypes as c
from pathlib import Path
from statistics import median
from tempfile import TemporaryDirectory
from time import perf_counter_ns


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
REPEATS = 20


def fixture():
    # Four legal JPEG COM segments make each raw-stream copy larger than a
    # document arena block. A tiny JPEG can hide the regression for many reads.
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
    pdf += b'trailer\n<< /Size %d /Root 1 0 R >>\nstartxref\n%d\n%%%%EOF\n' % (len(entries), xref)
    return pdf


def require(condition, message):
    if not condition:
        raise RuntimeError(message)


def bind(path):
    lib = c.CDLL(str(path.resolve(strict=True)))
    ptr, number, size, real = c.c_void_p, c.c_int, c.c_size_t, c.c_double
    ref = c.POINTER

    def api(name, result, *args):
        func = getattr(lib, 'qwv_' + name)
        func.argtypes = args
        func.restype = result
        return func

    require(api('abi_version', number)() == 2, 'unexpected native ABI')
    for name in ('open_file_with_repair', 'unlock', 'lock_state', 'outline',
                 'outline_free', 'page_text', 'page_text_free'):
        getattr(lib, 'qwv_' + name)
    api('open_file', number, c.c_char_p, c.c_char_p, ref(ptr))
    api('page_count', number, ptr, ref(size))
    api('repair_count', size, ptr)
    api('document_bytes', size, ptr)
    api('page_info', number, ptr, size, ref(real), ref(real), ref(number))
    api('raster_page', number, ptr, size, real, size, ref(ptr), ref(number),
        ref(number), ref(size), ref(size))
    api('free_pixels', None, ptr)
    api('close', None, ptr)
    return lib


def raster(lib, doc, page, width, height):
    pointer, w, h = c.c_void_p(), c.c_int(), c.c_int()
    length, skipped = c.c_size_t(), c.c_size_t()
    start = perf_counter_ns()
    code = lib.qwv_raster_page(doc, page, 1.0, 1048576, c.byref(pointer),
                               c.byref(w), c.byref(h), c.byref(length), c.byref(skipped))
    elapsed = (perf_counter_ns() - start) / 1e6
    require(code == 0, f'render failed on page {page + 1} ({code})')
    try:
        require((w.value, h.value) == (width, height), 'unexpected raster size')
        require(pointer.value and length.value == width * height * 4, 'incomplete image')
        require(skipped.value == 0, f'skipped {skipped.value} drawing operations')
        return c.string_at(pointer, length.value), elapsed
    finally:
        lib.qwv_free_pixels(pointer)


def verify(path, data, label):
    lib = bind(path)
    with TemporaryDirectory() as folder:
        source = Path(folder, 'sample.pdf')
        source.write_bytes(data)
        doc = c.c_void_p()
        code = lib.qwv_open_file(str(source).encode('utf-8'), None, c.byref(doc))
        require(code == 0 and doc.value, f'open failed ({code})')
        try:
            source.rename(source.with_suffix('.moved')).unlink()
            pages = c.c_size_t()
            require(lib.qwv_page_count(doc, c.byref(pages)) == 0 and pages.value == 2,
                    'invalid page count')
            require(lib.qwv_repair_count(doc) == 0, 'unexpected document repair')
            for page, dims in enumerate([(640, 480), (320, 160)]):
                w, h, rotation = c.c_double(), c.c_double(), c.c_int()
                code = lib.qwv_page_info(doc, page, c.byref(w), c.byref(h), c.byref(rotation))
                require(code == 0 and (w.value, h.value) == dims and rotation.value == 0,
                        f'page {page + 1} geometry changed')
            text, _ = raster(lib, doc, 1, 320, 160)
            ink = sum(value < 128 for value in text[::4])
            require(150 < ink < 5000, f'unexpected text coverage ({ink} pixels)')
            scan, _ = raster(lib, doc, 0, 640, 480)
            for x, y, rgb in [(160, 120, (255, 0, 0)), (480, 120, (0, 255, 0)),
                              (160, 360, (0, 0, 255)), (480, 360, (255, 255, 0))]:
                offset = (640 * y + x) * 4
                pixel = scan[offset:offset + 4]
                require(max(abs(a - b) for a, b in zip(pixel, (*rgb, 255))) <= 12,
                        f'scan color or orientation changed at {x},{y}: {tuple(pixel)}')
            warm = lib.qwv_document_bytes(doc)
            require(warm >= len(data), 'invalid arena size')
            samples = []
            for _ in range(REPEATS):
                image, elapsed = raster(lib, doc, 0, 640, 480)
                require(image == scan, 'unstable scan pixels')
                samples.append(elapsed)
            growth = lib.qwv_document_bytes(doc) - warm
        finally:
            lib.qwv_close(doc)
    duration = median(samples)
    print(f'{label} ABI=2 pages=2 ink={ink} repeats={REPEATS} '
          f'arena_delta={growth} median_ms={duration:.3f}', flush=True)
    return duration, growth, text


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('candidate', type=Path)
    parser.add_argument('--baseline', type=Path)
    parser.add_argument('--fixture', type=Path, help='save the same two-page PDF for Dart tests')
    args = parser.parse_args()
    data = fixture()
    if args.fixture:
        args.fixture.parent.mkdir(parents=True, exist_ok=True)
        args.fixture.write_bytes(data)
    baseline = verify(args.baseline, data, 'baseline') if args.baseline else None
    duration, growth, text = verify(args.candidate, data, 'candidate')
    require(growth == 0, f'document arena grew by {growth} bytes after warm-up')
    if baseline:
        previous, _, reference = baseline
        difference = sum(abs(a - b) for a, b in zip(text[::4], reference[::4]))
        require(difference < 0.15 * sum(255 - v for v in reference[::4]),
                'text pixels changed by more than 15% of reference ink')
        # Allow for CI jitter on very fast hosts. Only native render time is measured.
        require(duration <= previous * 1.5 + 0.5, 'median render time regressed')


if __name__ == '__main__':
    main()
