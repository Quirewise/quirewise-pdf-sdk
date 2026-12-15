#!/usr/bin/env python3
"""Generate the U09 page-content-flag samples.

Five required classes plus two detail samples:

  01-scan-only.pdf      pure scanned page (image only, no text layer)
  02-hidden-ocr.pdf     invisible OCR text layer: Tr 3, clipped text, hidden OCG
  03-normal-text.pdf    ordinary visible, extractable text
  04-transparent.pdf    alpha, image /SMask, transparent form group, soft mask
  05-unknown.pdf        content that cannot be decoded/analysed
  06-form-annot.pdf     text in Form XObject / annotation appearance; annotation alpha
  07-combined.pdf       text combined with transparency

Every PDF is built by hand (no third-party package) so the bytes are stable and
the expected flags are documented next to the producer. Run from anywhere:

    python gen_content_flag_samples.py [output-dir]

The output directory defaults to `samples/` next to this script. The script also
writes `expectations.json` with the expected tri-state flags per page and a
SHA-256 manifest. `has_text` / `has_visible_text` / `has_searchable_text` /
`has_transparency` values are `true`, `false` or `null` (unknown).
"""

import hashlib
import json
import sys
import zlib
from pathlib import Path


def flate(data: bytes) -> bytes:
    return zlib.compress(data, 9)


def rgb_rows(width: int = 32, height: int = 32) -> bytes:
    rows = bytearray()
    for y in range(height):
        for x in range(width):
            rows += bytes(((x * 8) % 256, (y * 8) % 256, 128))
    return bytes(rows)


def gray_rows(width: int = 32, height: int = 32) -> bytes:
    rows = bytearray()
    for y in range(height):
        for x in range(width):
            rows.append((x * 8 + y * 4) % 256)
    return bytes(rows)


class Pdf:
    def __init__(self) -> None:
        self.objects: dict[int, bytes] = {}
        self._next = 1

    def reserve(self) -> int:
        number = self._next
        self._next += 1
        return number

    def add(self, body: bytes | str) -> int:
        number = self.reserve()
        self.objects[number] = body.encode("latin-1") if isinstance(body, str) else body
        return number

    def stream(self, dict_entries: str, data: bytes, *, compress: bool = False) -> int:
        if compress:
            data = flate(data)
            dict_entries = (dict_entries + " /Filter /FlateDecode").strip()
        head = ("<< /Length %d %s >>\nstream\n" % (len(data), dict_entries)).encode(
            "latin-1"
        )
        return self.add(head + data + b"\nendstream")

    def build(self, root: int) -> bytes:
        out = bytearray(b"%PDF-1.7\n%\xe2\xe3\xcf\xd3\n")
        offsets: dict[int, int] = {}
        for number in sorted(self.objects):
            offsets[number] = len(out)
            out += ("%d 0 obj\n" % number).encode("latin-1")
            out += self.objects[number]
            out += b"\nendobj\n"
        xref_pos = len(out)
        largest = max(self.objects)
        out += ("xref\n0 %d\n" % (largest + 1)).encode("latin-1")
        out += b"0000000000 65535 f \n"
        for number in range(1, largest + 1):
            if number in offsets:
                out += ("%010d 00000 n \n" % offsets[number]).encode("latin-1")
            else:
                out += b"0000000000 65535 f \n"
        out += (
            "trailer\n<< /Size %d /Root %d 0 R >>\nstartxref\n%d\n%%%%EOF\n"
            % (largest + 1, root, xref_pos)
        ).encode("latin-1")
        return bytes(out)


def skeleton(pdf: Pdf, page_ids: list[int], *, catalog_extra: str = "") -> int:
    catalog = pdf.reserve()
    pages = pdf.reserve()
    pdf.objects[catalog] = (
        "<< /Type /Catalog /Pages %d 0 R %s >>" % (pages, catalog_extra)
    ).encode("latin-1")
    kids = " ".join("%d 0 R" % page for page in page_ids)
    pdf.objects[pages] = (
        "<< /Type /Pages /Kids [%s] /Count %d >>" % (kids, len(page_ids))
    ).encode("latin-1")
    return catalog


def page(pdf: Pdf, parent: int, resources: str, contents: str) -> int:
    return pdf.add(
        "<< /Type /Page /Parent %d 0 R /MediaBox [0 0 300 200] "
        "/Resources %s /Contents %s >>" % (parent, resources, contents)
    )


def base_font(pdf: Pdf) -> int:
    return pdf.add("<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>")


def rgb_image(pdf: Pdf, *, smask: int | None = None) -> int:
    extra = " /Type /XObject /Subtype /Image /Width 32 /Height 32 " \
            "/ColorSpace /DeviceRGB /BitsPerComponent 8"
    if smask is not None:
        extra += " /SMask %d 0 R" % smask
    return pdf.stream(extra, rgb_rows(), compress=True)


def gray_smask(pdf: Pdf) -> int:
    return pdf.stream(
        "/Type /XObject /Subtype /Image /Width 32 /Height 32 "
        "/ColorSpace /DeviceGray /BitsPerComponent 8",
        gray_rows(),
        compress=True,
    )


def make_scan_only() -> tuple[bytes, list[dict]]:
    pdf = Pdf()
    catalog = pdf.reserve()
    pages = pdf.reserve()
    image = rgb_image(pdf)
    content = pdf.stream("", b"q 260 0 0 160 20 20 cm /Im0 Do Q\n")
    page0 = page(
        pdf,
        pages,
        "<< /XObject << /Im0 %d 0 R >> >>" % image,
        "%d 0 R" % content,
    )
    pdf.objects[catalog] = (
        "<< /Type /Catalog /Pages %d 0 R >>" % pages
    ).encode("latin-1")
    pdf.objects[pages] = (
        "<< /Type /Pages /Kids [%d 0 R] /Count 1 >>" % page0
    ).encode("latin-1")
    expectations = [
        dict(
            page=0,
            kind="pure-scan",
            has_text=False,
            has_visible_text=False,
            has_searchable_text=False,
            has_transparency=False,
            page_text_runs=False,
            unknown=False,
            note="Image XObject only; no text operators, no alpha/SMask/Mask/group.",
        )
    ]
    return pdf.build(catalog), expectations


def make_hidden_ocr() -> tuple[bytes, list[dict]]:
    pdf = Pdf()
    catalog = pdf.reserve()
    pages = pdf.reserve()
    font = base_font(pdf)
    image = rgb_image(pdf)
    ocg = pdf.add("<< /Type /OCG /Name (Hidden layer) >>")

    content0 = pdf.stream(
        "",
        (
            b"q 260 0 0 160 20 20 cm /Im0 Do Q\n"
            b"BT /F1 12 Tf 3 Tr 30 150 Td (Hidden OCR text layer) Tj ET\n"
        ),
    )
    page0 = page(
        pdf,
        pages,
        "<< /XObject << /Im0 %d 0 R >> /Font << /F1 %d 0 R >> >>"
        % (image, font),
        "%d 0 R" % content0,
    )

    content1 = pdf.stream(
        "",
        (
            b"q\n10 10 20 20 re W n\n"
            b"BT /F1 12 Tf 200 100 Td (Clipped away text) Tj ET\nQ\n"
        ),
    )
    page1 = page(
        pdf,
        pages,
        "<< /Font << /F1 %d 0 R >> >>" % font,
        "%d 0 R" % content1,
    )

    content2 = pdf.stream(
        "",
        (
            b"q\n/OC /OC1 BDC\n"
            b"BT /F1 12 Tf 30 100 Td (Hidden layer text) Tj ET\n"
            b"EMC\nQ\n"
        ),
    )
    page2 = page(
        pdf,
        pages,
        "<< /Font << /F1 %d 0 R >> /Properties << /OC1 %d 0 R >> >>"
        % (font, ocg),
        "%d 0 R" % content2,
    )

    pdf.objects[catalog] = (
        "<< /Type /Catalog /Pages %d 0 R "
        "/OCProperties << /OCGs [%d 0 R] /D << /Name (Default) "
        "/Order [%d 0 R] /OFF [%d 0 R] >> >> >>" % (pages, ocg, ocg, ocg)
    ).encode("latin-1")
    pdf.objects[pages] = (
        "<< /Type /Pages /Kids [%d 0 R %d 0 R %d 0 R] /Count 3 >>"
        % (page0, page1, page2)
    ).encode("latin-1")
    expectations = [
        dict(
            page=0,
            kind="hidden-ocr-invisible",
            has_text=True,
            has_visible_text=False,
            has_searchable_text=True,
            has_transparency=False,
            page_text_runs=True,
            unknown=False,
            note="Image plus OCR text painted with render mode 3 (Tr 3).",
        ),
        dict(
            page=1,
            kind="hidden-ocr-clipped",
            has_text=True,
            has_visible_text=False,
            has_searchable_text=True,
            has_transparency=False,
            page_text_runs=True,
            unknown=False,
            note="Text at (200,100) under a 10..30 x 10..30 clip; Tr 0 but clipped away.",
        ),
        dict(
            page=2,
            kind="hidden-ocr-ocg",
            has_text=True,
            has_visible_text=False,
            has_searchable_text=True,
            has_transparency=False,
            page_text_runs=True,
            unknown=False,
            note="Text inside an OCG listed in /OCProperties /D /OFF.",
        ),
    ]
    return pdf.build(catalog), expectations


def make_normal_text() -> tuple[bytes, list[dict]]:
    pdf = Pdf()
    catalog = pdf.reserve()
    pages = pdf.reserve()
    font = base_font(pdf)
    content = pdf.stream(
        "", b"BT /F1 24 Tf 30 100 Td (Hello Quirewise) Tj ET\n"
    )
    page0 = page(
        pdf, pages, "<< /Font << /F1 %d 0 R >> >>" % font, "%d 0 R" % content
    )
    pdf.objects[catalog] = (
        "<< /Type /Catalog /Pages %d 0 R >>" % pages
    ).encode("latin-1")
    pdf.objects[pages] = (
        "<< /Type /Pages /Kids [%d 0 R] /Count 1 >>" % page0
    ).encode("latin-1")
    expectations = [
        dict(
            page=0,
            kind="normal-text",
            has_text=True,
            has_visible_text=True,
            has_searchable_text=True,
            has_transparency=False,
            page_text_runs=True,
            unknown=False,
            note="Helvetica 24pt at (30,100), Tr 0, inside the page and clip.",
        )
    ]
    return pdf.build(catalog), expectations


def make_transparent() -> tuple[bytes, list[dict]]:
    pdf = Pdf()
    catalog = pdf.reserve()
    pages = pdf.reserve()

    smask = gray_smask(pdf)
    image = rgb_image(pdf)
    masked_image = rgb_image(pdf, smask=smask)

    content0 = pdf.stream(
        "", b"q /GS0 gs 1 0 0 rg 40 40 200 100 re f Q\n"
    )
    page0 = page(
        pdf,
        pages,
        "<< /ExtGState << /GS0 << /ca 0.5 >> >> >>",
        "%d 0 R" % content0,
    )

    content1 = pdf.stream("", b"q 200 0 0 200 50 0 cm /Im1 Do Q\n")
    page1 = page(
        pdf,
        pages,
        "<< /XObject << /Im1 %d 0 R >> >>" % masked_image,
        "%d 0 R" % content1,
    )

    form = pdf.stream(
        "/Type /XObject /Subtype /Form /BBox [0 0 100 100] "
        "/Group << /S /Transparency /CS /DeviceRGB /I true >> "
        "/Resources << >>",
        b"1 0 0 rg 0 0 100 100 re f\n",
    )
    content2 = pdf.stream("", b"q 1 0 0 1 100 50 cm /Fm0 Do Q\n")
    page2 = page(
        pdf,
        pages,
        "<< /XObject << /Fm0 %d 0 R >> >>" % form,
        "%d 0 R" % content2,
    )

    mask_form = pdf.stream(
        "/Type /XObject /Subtype /Form /BBox [0 0 100 100] "
        "/Group << /S /Transparency /CS /DeviceGray >> /Resources << >>",
        b"0.5 g 0 0 100 100 re f\n",
    )
    content3 = pdf.stream(
        "", b"q /GS0 gs 1 0 0 rg 40 40 100 100 re f Q\n"
    )
    page3 = page(
        pdf,
        pages,
        "<< /ExtGState << /GS0 << /SMask << /S /Luminosity /G %d 0 R >> >> >> >>"
        % mask_form,
        "%d 0 R" % content3,
    )

    pdf.objects[catalog] = (
        "<< /Type /Catalog /Pages %d 0 R >>" % pages
    ).encode("latin-1")
    pdf.objects[pages] = (
        "<< /Type /Pages /Kids [%d 0 R %d 0 R %d 0 R %d 0 R] /Count 4 >>"
        % (page0, page1, page2, page3)
    ).encode("latin-1")
    expectations = [
        dict(
            page=0,
            kind="transparent-alpha",
            has_text=False,
            has_visible_text=False,
            has_searchable_text=False,
            has_transparency=True,
            page_text_runs=False,
            unknown=False,
            note="/ExtGState /ca 0.5 used with gs before a filled rectangle.",
        ),
        dict(
            page=1,
            kind="transparent-image-smask",
            has_text=False,
            has_visible_text=False,
            has_searchable_text=False,
            has_transparency=True,
            page_text_runs=False,
            unknown=False,
            note="Image XObject drawn with /SMask.",
        ),
        dict(
            page=2,
            kind="transparent-form-group",
            has_text=False,
            has_visible_text=False,
            has_searchable_text=False,
            has_transparency=True,
            page_text_runs=False,
            unknown=False,
            note="Invoked Form XObject with /Group /S /Transparency; no text.",
        ),
        dict(
            page=3,
            kind="transparent-softmask",
            has_text=False,
            has_visible_text=False,
            has_searchable_text=False,
            has_transparency=True,
            page_text_runs=False,
            unknown=False,
            note="/ExtGState /SMask with a luminosity group form.",
        ),
    ]
    return pdf.build(catalog), expectations


def make_unknown() -> tuple[bytes, list[dict]]:
    pdf = Pdf()
    catalog = pdf.reserve()
    pages = pdf.reserve()
    font = base_font(pdf)
    image = rgb_image(pdf)

    bad_content = pdf.stream(
        "/Filter /DCTDecode",
        b"BT /F1 12 Tf 30 100 Td (Unreadable content) Tj ET\n",
    )
    page0 = page(
        pdf,
        pages,
        "<< /Font << /F1 %d 0 R >> /XObject << /Im0 %d 0 R >> >>"
        % (font, image),
        "%d 0 R" % bad_content,
    )

    bad_form = pdf.stream(
        "/Type /XObject /Subtype /Form /BBox [0 0 300 200] "
        "/Filter /DCTDecode /Resources << /Font << /F1 %d 0 R >> >>" % font,
        b"BT /F1 12 Tf 30 100 Td (Hidden in form) Tj ET\n",
    )
    content1 = pdf.stream("", b"q 1 0 0 1 0 0 cm /Fm0 Do Q\n")
    page1 = page(
        pdf,
        pages,
        "<< /XObject << /Fm0 %d 0 R >> >>" % bad_form,
        "%d 0 R" % content1,
    )

    content2 = pdf.stream("", b"q /Missing Do Q\n")
    page2 = page(pdf, pages, "<< >>", "%d 0 R" % content2)

    pdf.objects[catalog] = (
        "<< /Type /Catalog /Pages %d 0 R >>" % pages
    ).encode("latin-1")
    pdf.objects[pages] = (
        "<< /Type /Pages /Kids [%d 0 R %d 0 R %d 0 R] /Count 3 >>"
        % (page0, page1, page2)
    ).encode("latin-1")
    expectations = [
        dict(
            page=0,
            kind="unknown-content-filter",
            has_text=None,
            has_visible_text=None,
            has_searchable_text=None,
            has_transparency=None,
            page_text_runs=False,
            unknown=True,
            reason_bits=["content_filter"],
            note="Page /Contents stream uses /DCTDecode, which the parser "
                 "drops as an unsupported content filter; nothing was decoded.",
        ),
        dict(
            page=1,
            kind="unknown-form-filter",
            has_text=None,
            has_visible_text=None,
            has_searchable_text=False,
            has_transparency=None,
            page_text_runs=False,
            unknown=True,
            reason_bits=["stream_decode"],
            note="Page content is readable but invokes a Form whose content "
                 "cannot be decoded; searchability is still known (extractors "
                 "do not descend into Form XObjects).",
        ),
        dict(
            page=2,
            kind="unknown-missing-resource",
            has_text=None,
            has_visible_text=None,
            has_searchable_text=False,
            has_transparency=None,
            page_text_runs=False,
            unknown=True,
            reason_bits=["resource"],
            note="Content calls Do with an XObject name that does not resolve.",
        ),
    ]
    return pdf.build(catalog), expectations


def make_form_annot() -> tuple[bytes, list[dict]]:
    pdf = Pdf()
    catalog = pdf.reserve()
    pages = pdf.reserve()
    font = base_font(pdf)

    form = pdf.stream(
        "/Type /XObject /Subtype /Form /BBox [0 0 300 200] "
        "/Resources << /Font << /F1 %d 0 R >> >>" % font,
        b"BT /F1 14 Tf 40 120 Td (Text inside a form) Tj ET\n",
    )
    content0 = pdf.stream("", b"q 1 0 0 1 0 0 cm /Fm0 Do Q\n")
    page0 = page(
        pdf,
        pages,
        "<< /XObject << /Fm0 %d 0 R >> >>" % form,
        "%d 0 R" % content0,
    )

    ap_text = pdf.stream(
        "/Type /XObject /Subtype /Form /BBox [0 0 200 40] "
        "/Resources << /Font << /F1 %d 0 R >> >>" % font,
        b"BT /F1 12 Tf 4 12 Td (Annotation text) Tj ET\n",
    )
    annot_text = pdf.add(
        "<< /Type /Annot /Subtype /Text /Rect [40 40 240 80] "
        "/AP << /N %d 0 R >> >>" % ap_text
    )
    page1 = page(
        pdf,
        pages,
        "<< >>",
        "%d 0 R" % pdf.stream("", b""),
    )
    # Attach /Annots to page 1 after creation.
    pdf.objects[page1] = pdf.objects[page1][:-3] + (
        b" /Annots [%d 0 R] >>" % annot_text
    )

    ap_alpha = pdf.stream(
        "/Type /XObject /Subtype /Form /BBox [0 0 100 100] "
        "/Resources << /ExtGState << /GS0 << /ca 0.4 >> >> >>",
        b"q /GS0 gs 1 0 0 rg 10 10 80 80 re f Q\n",
    )
    annot_alpha = pdf.add(
        "<< /Type /Annot /Subtype /Square /Rect [50 50 150 150] "
        "/AP << /N %d 0 R >> >>" % ap_alpha
    )
    page2 = page(pdf, pages, "<< >>", "%d 0 R" % pdf.stream("", b""))
    pdf.objects[page2] = pdf.objects[page2][:-3] + (
        b" /Annots [%d 0 R] >>" % annot_alpha
    )

    pdf.objects[catalog] = (
        "<< /Type /Catalog /Pages %d 0 R >>" % pages
    ).encode("latin-1")
    pdf.objects[pages] = (
        "<< /Type /Pages /Kids [%d 0 R %d 0 R %d 0 R] /Count 3 >>"
        % (page0, page1, page2)
    ).encode("latin-1")
    expectations = [
        dict(
            page=0,
            kind="form-text",
            has_text=True,
            has_visible_text=True,
            has_searchable_text=False,
            has_transparency=False,
            page_text_runs=False,
            unknown=False,
            note="Text lives only inside an invoked Form XObject; the engine "
                 "text extractor does not descend into forms.",
        ),
        dict(
            page=1,
            kind="annotation-text",
            has_text=True,
            has_visible_text=True,
            has_searchable_text=False,
            has_transparency=False,
            page_text_runs=False,
            unknown=False,
            note="Text only in an annotation normal appearance; annotations "
                 "are rendered but not extracted as page text.",
        ),
        dict(
            page=2,
            kind="annotation-alpha",
            has_text=False,
            has_visible_text=False,
            has_searchable_text=False,
            has_transparency=True,
            page_text_runs=False,
            unknown=False,
            note="Annotation appearance uses /ExtGState /ca 0.4.",
        ),
    ]
    return pdf.build(catalog), expectations


def make_combined() -> tuple[bytes, list[dict]]:
    pdf = Pdf()
    catalog = pdf.reserve()
    pages = pdf.reserve()
    font = base_font(pdf)

    content0 = pdf.stream(
        "",
        b"q /GS0 gs BT /F1 14 Tf 30 120 Td (Faded text) Tj ET Q\n",
    )
    page0 = page(
        pdf,
        pages,
        "<< /Font << /F1 %d 0 R >> /ExtGState << /GS0 << /ca 0.6 >> >> >>"
        % font,
        "%d 0 R" % content0,
    )

    form = pdf.stream(
        "/Type /XObject /Subtype /Form /BBox [0 0 300 200] "
        "/Group << /S /Transparency /CS /DeviceRGB /I true >> "
        "/Resources << /Font << /F1 %d 0 R >> >>" % font,
        b"BT /F1 14 Tf 40 120 Td (Group text) Tj ET\n",
    )
    content1 = pdf.stream("", b"q 1 0 0 1 0 0 cm /Fm0 Do Q\n")
    page1 = page(
        pdf,
        pages,
        "<< /XObject << /Fm0 %d 0 R >> >>" % form,
        "%d 0 R" % content1,
    )

    pdf.objects[catalog] = (
        "<< /Type /Catalog /Pages %d 0 R >>" % pages
    ).encode("latin-1")
    pdf.objects[pages] = (
        "<< /Type /Pages /Kids [%d 0 R %d 0 R] /Count 2 >>" % (page0, page1)
    ).encode("latin-1")
    expectations = [
        dict(
            page=0,
            kind="visible-text-with-alpha",
            has_text=True,
            has_visible_text=True,
            has_searchable_text=True,
            has_transparency=True,
            page_text_runs=True,
            unknown=False,
            note="Tr 0 text with /ca 0.6; visible and searchable, transparency present.",
        ),
        dict(
            page=1,
            kind="form-text-in-transparency-group",
            has_text=True,
            has_visible_text=True,
            has_searchable_text=False,
            has_transparency=True,
            page_text_runs=False,
            unknown=False,
            note="Text in an invoked Form that is a transparency group.",
        ),
    ]
    return pdf.build(catalog), expectations


SAMPLES = {
    "01-scan-only.pdf": make_scan_only,
    "02-hidden-ocr.pdf": make_hidden_ocr,
    "03-normal-text.pdf": make_normal_text,
    "04-transparent.pdf": make_transparent,
    "05-unknown.pdf": make_unknown,
    "06-form-annot.pdf": make_form_annot,
    "07-combined.pdf": make_combined,
}


def main() -> int:
    out_dir = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).with_name("samples")
    out_dir.mkdir(parents=True, exist_ok=True)
    manifest: dict[str, dict] = {}
    expectations: dict[str, list[dict]] = {}
    for name, factory in SAMPLES.items():
        data, pages = factory()
        path = out_dir / name
        path.write_bytes(data)
        manifest[name] = {
            "bytes": len(data),
            "sha256": hashlib.sha256(data).hexdigest(),
            "pages": len(pages),
        }
        expectations[name] = pages
        print("%-22s %5d bytes  %d page(s)  %s" % (name, len(data), len(pages), manifest[name]["sha256"][:16]))
    (out_dir / "expectations.json").write_text(
        json.dumps(expectations, indent=2, ensure_ascii=False) + "\n", encoding="utf-8"
    )
    (out_dir / "manifest.json").write_text(
        json.dumps(manifest, indent=2, sort_keys=True) + "\n", encoding="utf-8"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
