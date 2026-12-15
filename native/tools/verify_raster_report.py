"""Check the additively unified qwv raster diagnostics on ABI 2/3 and legacy libraries.

`QwvRasterReport` is the unified U02+U03 layout: the nine U02 fields followed
by the three U03 appearance fields (x64 sizeof = 80). A caller that still
passes the older 56-byte layout is rejected without its structure being
written; the U02 fields keep their original validation and the legacy path
(`report=absent`) still works with an older library.

The fixtures are synthetic single-page PDFs: a normal filled rectangle, a PDF
whose DCT image stream is deliberately truncated (the PDF still opens), a
soft-mask group whose mask image is truncated, and the same normal page under
an explicit pixel budget. With --baseline the legacy qwv_raster_page call must
keep byte-identical pixels and skip counts on the normal and corrupt pages.
"""
import argparse
import base64
import ctypes as c
import os
import sys
from pathlib import Path
from tempfile import TemporaryDirectory


# Same valid 64x48 JPEG used by verify_native.py.
QUADRANTS = base64.b64decode(
    '/9j/4AAQSkZJRgABAQAAAQABAAD/2wBDAAICAgICAQICAgIDAgIDAwYEAwMDAwcFBQQGCAcJCAgHCAgJ'
    'Cg0LCQoMCggICw8LDA0ODg8OCQsQERAOEQ0ODg7/2wBDAQIDAwMDAwcEBAcOCQgJDg4ODg4ODg4ODg4O'
    'Dg4ODg4ODg4ODg4ODg4ODg4ODg4ODg4ODg4ODg4ODg4ODg4ODg4ODg4ODg7/wAARCAAwAEADAREAAhEBAxEB/8QA'
    'FwABAQEBAAAAAAAAAAAAAAAAAAkKCP/EABQQAQAAAAAAAAAAAAAAAAAAAAD/xAAXAQEBAQEAAAAAAAAA'
    'AAAAAAAACAoJ/8QAFBEBAAAAAAAAAAAAAAAAAAAAAP/aAAwDAQACEQMRAD8A4vSm7+AAAKUJbYVwAAE1'
    '1SN1AAAClCW2FcAABNdUjdQAAApQlthXAAAQbbTHVgAABsUYA1UAAAMdbf4lcAABsUYA1UAAAMdbf4lc'
    'AABsUYA1UAAAP//Z'
)


def stream(payload, attrs=b''):
    return (b'<< ' + attrs + b' /Length %d >>\nstream\n' % len(payload)
            + payload + b'\nendstream')


def make_pdf(kind):
    objects = [
        b'<< /Type /Catalog /Pages 2 0 R >>',
        b'<< /Type /Pages /Kids [3 0 R] /Count 1 >>',
    ]
    if kind == 'normal':
        objects.append(b'<< /Type /Page /Parent 2 0 R /MediaBox [0 0 200 300] '
                       b'/Contents 4 0 R >>')
        objects.append(stream(b'0 0 200 300 re f'))
    elif kind == 'softmask':
        objects.append(
            b'<< /Type /Page /Parent 2 0 R /MediaBox [0 0 200 300] '
            b'/Contents 4 0 R /Resources << /ExtGState << /GS1 << /Type '
            b'/ExtGState /SMask << /S /Luminosity /G 5 0 R >> >> >> >> >>')
        objects.append(stream(b'/GS1 gs 1 0 0 rg 0 0 200 300 re f'))
        objects.append(stream(
            b'q 200 0 0 300 0 0 cm /Bad Do Q',
            b'/Type /XObject /Subtype /Form /BBox [0 0 200 300] '
            b'/Resources << /XObject << /Bad 6 0 R >> >>'))
        objects.append(stream(
            QUADRANTS[:40],
            b'/Type /XObject /Subtype /Image /Width 64 /Height 48 '
            b'/ColorSpace /DeviceRGB /BitsPerComponent 8 /Filter /DCTDecode'))
    else:
        jpeg = QUADRANTS[:40]
        objects.append(
            b'<< /Type /Page /Parent 2 0 R /MediaBox [0 0 200 300] '
            b'/Contents 4 0 R /Resources << /XObject << /Im0 5 0 R >> >> >>')
        objects.append(stream(b'q 200 0 0 300 0 0 cm /Im0 Do Q'))
        objects.append(stream(
            jpeg,
            b'/Type /XObject /Subtype /Image /Width 64 /Height 48 '
            b'/ColorSpace /DeviceRGB /BitsPerComponent 8 /Filter /DCTDecode'))
    pdf = bytearray(b'%PDF-1.5\n%\x80\x90\xa0\xb0\n')
    entries = [b'0000000000 65535 f \n']
    for index, obj in enumerate(objects, 1):
        entries.append(b'%010d 00000 n \n' % len(pdf))
        pdf += b'%d 0 obj\n' % index + obj + b'\nendobj\n'
    xref = len(pdf)
    pdf += b'xref\n0 %d\n' % len(entries) + b''.join(entries)
    pdf += (b'trailer\n<< /Size %d /Root 1 0 R >>\nstartxref\n%d\n%%%%EOF\n'
            % (len(entries), xref))
    return bytes(pdf)


class Report(c.Structure):
    _fields_ = [
        ('struct_size', c.c_size_t),
        ('pixels', c.c_void_p),
        ('width', c.c_int),
        ('height', c.c_int),
        ('bytes', c.c_size_t),
        ('ops_applied', c.c_size_t),
        ('ops_skipped', c.c_size_t),
        ('truncated', c.c_int),
        ('coverage', c.c_uint32),
        # U03 appended appearance diagnostics (zero on the legacy path).
        ('annotations_missing_appearance', c.c_size_t),
        ('widgets_missing_appearance', c.c_size_t),
        ('needs_appearances', c.c_int),
    ]


class ReportV2(Report):
    _fields_ = [('reserved', c.c_uint64)]


class OldReport(c.Structure):
    """The pre-integration U02 56-byte layout: must be rejected, not written."""
    _fields_ = [
        ('struct_size', c.c_size_t),
        ('pixels', c.c_void_p),
        ('width', c.c_int),
        ('height', c.c_int),
        ('bytes', c.c_size_t),
        ('ops_applied', c.c_size_t),
        ('ops_skipped', c.c_size_t),
        ('truncated', c.c_int),
        ('coverage', c.c_uint32),
    ]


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

    require(api('abi_version', number)() == 2, 'unexpected qwv ABI version')
    api('open_file', number, c.c_char_p, c.c_char_p, ref(ptr))
    api('page_info', number, ptr, size, ref(real), ref(real), ref(number))
    api('free_pixels', None, ptr)
    api('close', None, ptr)
    api('raster_page', number, ptr, size, real, size, ref(ptr), ref(number),
        ref(number), ref(size), ref(size))
    has_report = (hasattr(lib, 'qwv_raster_page_report') and
                  hasattr(lib, 'qwv_raster_report_free'))
    if has_report:
        api('raster_page_report', number, ptr, size, real, size, number,
            ref(Report))
        api('raster_report_free', None, ref(Report))
        api('raster_diagnostic_coverage', c.c_uint32)
    return lib, has_report


def open_pdf(lib, path):
    doc = c.c_void_p()
    code = lib.qwv_open_file(str(path).encode('utf-8'), None, c.byref(doc))
    require(code == 0 and doc.value, 'open failed (%s)' % code)
    return doc


def old_raster(lib, doc, max_pixels):
    pointer, w, h = c.c_void_p(), c.c_int(), c.c_int()
    length, skipped = c.c_size_t(), c.c_size_t()
    code = lib.qwv_raster_page(doc, 0, 1.0, max_pixels, c.byref(pointer),
                               c.byref(w), c.byref(h), c.byref(length),
                               c.byref(skipped))
    if code == 0:
        require(pointer.value and length.value == w.value * h.value * 4,
                'legacy raster returned an incomplete buffer')
        lib.qwv_free_pixels(pointer)
    return code, w.value, h.value, length.value, skipped.value


def old_raster_bytes(lib, doc, max_pixels):
    pointer, w, h = c.c_void_p(), c.c_int(), c.c_int()
    length, skipped = c.c_size_t(), c.c_size_t()
    code = lib.qwv_raster_page(doc, 0, 1.0, max_pixels, c.byref(pointer),
                               c.byref(w), c.byref(h), c.byref(length),
                               c.byref(skipped))
    data = None
    if code == 0:
        require(pointer.value and length.value == w.value * h.value * 4,
                'legacy raster returned an incomplete buffer')
        data = c.string_at(pointer, length.value)
        lib.qwv_free_pixels(pointer)
    return code, w.value, h.value, skipped.value, data


def new_raster(lib, doc, max_pixels, allow_truncated):
    report = Report()
    report.struct_size = c.sizeof(Report)
    code = lib.qwv_raster_page_report(doc, 0, 1.0, max_pixels,
                                      int(allow_truncated), c.byref(report))
    if code != 0:
        require(not report.pixels and report.width == 0 and report.height == 0,
                'failed report kept a pixel buffer')
    result = (code, report.width, report.height, report.bytes,
              report.ops_skipped, report.truncated, report.coverage,
              report.annotations_missing_appearance,
              report.widgets_missing_appearance, report.needs_appearances)
    lib.qwv_raster_report_free(c.byref(report))
    require(not report.pixels and report.width == 0,
            'report free did not reset the structure')
    return result


def private_kb():
    if os.name == 'nt':
        class Counters(c.Structure):
            _fields_ = [
                ('cb', c.c_ulong), ('PageFaultCount', c.c_ulong),
                ('PeakWorkingSetSize', c.c_size_t),
                ('WorkingSetSize', c.c_size_t),
                ('QuotaPeakPagedPoolUsage', c.c_size_t),
                ('QuotaPagedPoolUsage', c.c_size_t),
                ('QuotaPeakNonPagedPoolUsage', c.c_size_t),
                ('QuotaNonPagedPoolUsage', c.c_size_t),
                ('PagefileUsage', c.c_size_t),
                ('PeakPagefileUsage', c.c_size_t),
                ('PrivateUsage', c.c_size_t),
            ]
        psapi = c.WinDLL('psapi')
        kernel32 = c.WinDLL('kernel32')
        counters = Counters()
        counters.cb = c.sizeof(Counters)
        if not psapi.GetProcessMemoryInfo(
                kernel32.GetCurrentProcess(), c.byref(counters),
                c.sizeof(Counters)):
            return -1
        return int(counters.PrivateUsage // 1024)
    try:
        with open('/proc/self/statm', encoding='ascii') as handle:
            parts = handle.read().split()
        return int(parts[1]) * (os.sysconf('SC_PAGE_SIZE') // 1024)
    except (OSError, ValueError):
        return -1


def stress(lib, doc, has_report, iterations):
    for _ in range(10):
        if has_report:
            new_raster(lib, doc, 10000, True)
        old_raster(lib, doc, 1000000)
    before = private_kb()
    for _ in range(iterations):
        if has_report:
            new_raster(lib, doc, 10000, True)
        old_raster(lib, doc, 10000)  # deliberate RESOURCE_LIMIT failure
        old_raster(lib, doc, 1000000)
    after = private_kb()
    print('stress iterations=%d private_delta_kib=%d'
          % (iterations, after - before))
    if before > 0 and after > 0:
        require(after - before < 8192,
                'private bytes grew during repeated failure/truncated calls')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('candidate', type=Path)
    parser.add_argument('--baseline', type=Path,
                        help='older library whose legacy call must match')
    parser.add_argument('--stress', type=int, default=0)
    args = parser.parse_args()

    lib, has_report = bind(args.candidate)
    baseline = bind(args.baseline) if args.baseline else None
    with TemporaryDirectory() as folder:
        normal = Path(folder, 'normal.pdf')
        normal.write_bytes(make_pdf('normal'))
        corrupt = Path(folder, 'corrupt.pdf')
        corrupt.write_bytes(make_pdf('corrupt'))
        softmask = Path(folder, 'softmask.pdf')
        softmask.write_bytes(make_pdf('softmask'))

        if baseline:
            base_lib, base_has_report = baseline
            base_doc = open_pdf(base_lib, normal)
            try:
                base = old_raster_bytes(base_lib, base_doc, 1000000)
            finally:
                base_lib.qwv_close(base_doc)
            cand_doc = open_pdf(lib, normal)
            try:
                cand = old_raster_bytes(lib, cand_doc, 1000000)
            finally:
                lib.qwv_close(cand_doc)
            require(cand == base, 'legacy normal render differs from baseline')
            base_doc = open_pdf(base_lib, corrupt)
            try:
                base = old_raster_bytes(base_lib, base_doc, 1000000)
            finally:
                base_lib.qwv_close(base_doc)
            cand_doc = open_pdf(lib, corrupt)
            try:
                cand = old_raster_bytes(lib, cand_doc, 1000000)
            finally:
                lib.qwv_close(cand_doc)
            require(cand == base,
                    'legacy corrupt-image render differs from baseline')
            print('baseline_legacy_pixels=identical baseline_report=%s'
                  % ('yes' if base_has_report else 'no'))

        doc = open_pdf(lib, normal)
        try:
            code, w, h, _, skipped = old_raster(lib, doc, 1000000)
            require(code == 0 and (w, h) == (200, 300) and skipped == 0,
                    'legacy normal render changed')
            code, _, _, _, skipped = old_raster(lib, doc, 10000)
            require(code == -11, 'legacy over-budget render did not return -11')
            if has_report:
                if c.sizeof(c.c_void_p) == 8:
                    require(c.sizeof(Report) == 80,
                            'unified report layout is not 80 bytes on x64')
                coverage = lib.qwv_raster_diagnostic_coverage()
                require(coverage == 0x0F, 'unexpected diagnostic coverage')
                code, w, h, length, skipped, truncated, report_coverage, \
                    missing, missing_widgets, needs = \
                    new_raster(lib, doc, 1000000, False)
                require(code == 0 and (w, h) == (200, 300) and
                        length == 240000 and skipped == 0 and truncated == 0 and
                        report_coverage == coverage,
                        'report normal render changed')
                require(missing == 0 and missing_widgets == 0 and needs == 0,
                        'legacy report path reported U03 appearance gaps')
                larger = ReportV2()
                larger.struct_size = c.sizeof(ReportV2)
                code = lib.qwv_raster_page_report(
                    doc, 0, 1.0, 1000000, 0,
                    c.cast(c.byref(larger), c.POINTER(Report)))
                require(code == 0 and larger.width == 200 and
                        larger.height == 300 and larger.reserved == 0,
                        'a larger report structure was rejected or overrun')
                require(larger.annotations_missing_appearance == 0 and
                        larger.widgets_missing_appearance == 0 and
                        larger.needs_appearances == 0,
                        'larger report did not zero the U03 fields')
                lib.qwv_raster_report_free(
                    c.cast(c.byref(larger), c.POINTER(Report)))
                require(not larger.pixels,
                        'free did not clear the larger report structure')
                old = OldReport()
                old.struct_size = c.sizeof(OldReport)
                old.width = 777
                old.height = 888
                old.pixels = 0x1234
                code = lib.qwv_raster_page_report(
                    doc, 0, 1.0, 1000000, 0,
                    c.cast(c.byref(old), c.POINTER(Report)))
                require(code == -1 and old.width == 777 and old.height == 888
                        and old.pixels == 0x1234 and
                        old.struct_size == c.sizeof(OldReport),
                        'the old 56-byte report layout was not rejected '
                        'without being written')
                code, _, _, _, _, _, _, _, _, _ = new_raster(
                    lib, doc, 10000, False)
                require(code == -11, 'report strict budget did not return -11')
                code, w, h, length, skipped, truncated, report_coverage, \
                    missing, missing_widgets, needs = \
                    new_raster(lib, doc, 10000, True)
                require(code == 0 and (w, h) == (200, 50) and
                        length == 40000 and skipped == 0 and truncated == 1 and
                        report_coverage == coverage,
                        'report truncated render changed')
                require(missing == 0 and missing_widgets == 0 and needs == 0,
                        'legacy report path reported U03 appearance gaps')
            else:
                print('report=absent legacy_ok')
        finally:
            lib.qwv_close(doc)

        doc = open_pdf(lib, corrupt)
        try:
            code, _, _, _, skipped = old_raster(lib, doc, 1000000)
            require(code == 0 and skipped == 1,
                    'legacy corrupt image skip was not reported')
            if has_report:
                code, w, h, _, skipped, truncated, _, missing, \
                    missing_widgets, needs = new_raster(
                        lib, doc, 1000000, False)
                require(code == 0 and (w, h) == (200, 300) and skipped == 1
                        and truncated == 0,
                        'report corrupt image skip was not reported')
                require(missing == 0 and missing_widgets == 0 and needs == 0,
                        'legacy report path reported U03 appearance gaps')
            print('corrupt_image_skipped=1')
        finally:
            lib.qwv_close(doc)

        doc = open_pdf(lib, softmask)
        try:
            code, w, h, _, skipped = old_raster(lib, doc, 1000000)
            require(code == 0 and (w, h) == (200, 300),
                    'legacy soft-mask render changed')
            if has_report:
                require(skipped >= 1,
                        'legacy call did not count the corrupt soft-mask image')
                code, w, h, _, skipped, truncated, _, missing, \
                    missing_widgets, needs = new_raster(
                        lib, doc, 1000000, False)
                require(code == 0 and (w, h) == (200, 300) and skipped >= 1
                        and truncated == 0,
                        'report did not count the corrupt soft-mask image')
                require(missing == 0 and missing_widgets == 0 and needs == 0,
                        'legacy report path reported U03 appearance gaps')
            print('softmask_corrupt_image_skipped=%d' % skipped)
        finally:
            lib.qwv_close(doc)

        if args.stress > 0:
            doc = open_pdf(lib, normal)
            try:
                stress(lib, doc, has_report, args.stress)
            finally:
                lib.qwv_close(doc)

    print('raster_report: ok candidate=%s report=%s'
          % (args.candidate.name, 'yes' if has_report else 'no'))
    return 0


if __name__ == '__main__':
    sys.exit(main())
