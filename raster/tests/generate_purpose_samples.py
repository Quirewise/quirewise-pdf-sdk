#!/usr/bin/env python3
"""Generate the synthetic PDFs used by the print/screen purpose matrix.

Every fixture is deterministic and contains no external assets; the Type 3
font used for form and annotation text is defined inline. Run from any
directory:

    python raster/tests/generate_purpose_samples.py

The generated files live in raster/tests/data/purpose/ and are registered in
matrix.json next to it.
"""

from __future__ import annotations

import pathlib
import re
import sys


class PdfBuilder:
    def __init__(self) -> None:
        self.objects: list[bytes | str | None] = [None]

    def reserve(self) -> int:
        self.objects.append(None)
        return len(self.objects) - 1

    def set(self, number: int, body: bytes | str) -> None:
        self.objects[number] = body

    def add(self, body: bytes | str) -> int:
        self.objects.append(body)
        return len(self.objects) - 1

    def add_stream(self, entries: str, data: bytes) -> int:
        body = (
            f"<< {entries} /Length {len(data)} >>\nstream\n".encode("ascii")
            + data
            + b"\nendstream"
        )
        return self.add(body)

    def build(self, root: int) -> bytes:
        out = bytearray(b"%PDF-1.4\n%\xe2\xe3\xcf\xd3\n")
        offsets = [0] * len(self.objects)
        for number in range(1, len(self.objects)):
            body = self.objects[number]
            assert body is not None, f"object {number} was reserved but not set"
            if isinstance(body, str):
                body = body.encode("ascii")
            offsets[number] = len(out)
            out += f"{number} 0 obj\n".encode("ascii")
            out += body
            out += b"\nendobj\n"
        xref = len(out)
        out += f"xref\n0 {len(self.objects)}\n".encode("ascii")
        out += b"0000000000 65535 f \n"
        for number in range(1, len(self.objects)):
            out += f"{offsets[number]:010d} 00000 n \n".encode("ascii")
        out += (
            f"trailer\n<< /Size {len(self.objects)} /Root {root} 0 R >>\n"
            f"startxref\n{xref}\n%%EOF\n"
        ).encode("ascii")
        return bytes(out)


def load_cff_fixture() -> tuple[bytes, bytes]:
    """Return the embedded Type1C program and widths from cff-text.pdf."""
    fixture = pathlib.Path(__file__).resolve().parent / "data" / "pdf" / "cff-text.pdf"
    data = fixture.read_bytes()
    program = re.search(
        rb"/Subtype\s*/Type1C\s*/Length\s+(\d+)\s*>>\s*stream\r?\n", data
    )
    widths = re.search(rb"/Widths\s*\[([^\]]*)\]", data)
    if program is None or widths is None:
        raise RuntimeError(f"cannot extract the CFF font from {fixture}")
    length = int(program.group(1))
    start = program.end()
    return data[start : start + length], widths.group(1)


def add_embedded_cff_font(pdf: PdfBuilder, program: bytes, widths: bytes) -> int:
    font_file = pdf.add_stream("/Subtype /Type1C", program)
    descriptor = pdf.add(
        "<< /Type /FontDescriptor /FontName /ROGFonts /Flags 32 "
        "/FontBBox [0 -200 1000 800] /ItalicAngle 0 /Ascent 800 "
        f"/Descent -200 /CapHeight 700 /StemV 80 /FontFile3 {font_file} 0 R >>"
    )
    return pdf.add(
        "<< /Type /Font /Subtype /Type1 /BaseFont /ROGFonts "
        "/FirstChar 32 /LastChar 126 "
        f"/Widths [{widths.decode('ascii')}] /Encoding /WinAnsiEncoding "
        f"/FontDescriptor {descriptor} 0 R >>"
    )


def add_solid_appearance(
    pdf: PdfBuilder, color: str, *, alpha: float | None = None, size: int = 10
) -> int:
    entries = ""
    if alpha is not None:
        gs = pdf.add(f"<< /ca {alpha} /CA {alpha} >>")
        entries = f"/Resources << /ExtGState << /GS1 {gs} 0 R >> >> "
    content = (
        ("/GS1 gs " if alpha is not None else "") + f"{color} rg 0 0 10 10 re f"
    ).encode("ascii")
    return pdf.add_stream(
        f"/Type /XObject /Subtype /Form /BBox [0 0 {size} {size}] " + entries,
        content,
    )


def add_annotation_pdf(path: pathlib.Path) -> None:
    pdf = PdfBuilder()
    root = pdf.reserve()
    pages = pdf.reserve()
    page = pdf.reserve()
    content = pdf.add_stream(
        "", b"1 1 1 rg 0 0 300 200 re f"
    )
    ann_specs = [
        # name, rect, flags, colour
        ("screen-only", "[20 20 80 70]", 0, "1 0 0"),
        ("print-only", "[90 20 150 70]", 36, "0 1 0"),
        ("hidden", "[160 20 220 70]", 6, "0 0 1"),
        ("both", "[230 20 290 70]", 4, "0.8 0 0.8"),
    ]
    annots = []
    for _name, rect, flags, color in ann_specs:
        appearance = add_solid_appearance(pdf, color)
        annot = pdf.add(
            f"<< /Type /Annot /Subtype /Square /Rect {rect} /F {flags} "
            f"/AP << /N {appearance} 0 R >> >>"
        )
        annots.append(annot)
    pdf.set(
        content,
        pdf.objects[content],
    )
    pdf.set(
        page,
        "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 300 200] "
        f"/Resources << >> /Contents {content} 0 R "
        f"/Annots [{' '.join(f'{n} 0 R' for n in annots)}] >>",
    )
    pdf.set(pages, "<< /Type /Pages /Kids [3 0 R] /Count 1 >>")
    pdf.set(root, "<< /Type /Catalog /Pages 2 0 R >>")
    path.write_bytes(pdf.build(root))


def add_forms_pdf(path: pathlib.Path, rotation: int) -> None:
    pdf = PdfBuilder()
    root = pdf.reserve()
    pages = pdf.reserve()
    page = pdf.reserve()
    content = pdf.add_stream("", b"1 1 1 rg 0 0 300 200 re f")
    program, widths = load_cff_fixture()
    font = add_embedded_cff_font(pdf, program, widths)
    yes_appearance = pdf.add_stream(
        f"/Type /XObject /Subtype /Form /BBox [0 0 80 40] "
        f"/Resources << /Font << /F3 {font} 0 R >> >>",
        b"0 0.7 0 rg 0 0 80 40 re f 0 0 0 rg "
        b"BT /F3 12 Tf 34 14 Td (OK) Tj ET",
    )
    off_appearance = pdf.add_stream(
        f"/Type /XObject /Subtype /Form /BBox [0 0 80 40] "
        f"/Resources << /Font << /F3 {font} 0 R >> >>",
        b"0 0 0 rg 2 w 2 2 76 36 re S "
        b"BT /F3 12 Tf 34 14 Td (OK) Tj ET",
    )
    yes_rect = "[20 120 100 160]"
    off_rect = "[120 120 200 160]"
    missing_rect = "[220 120 300 160]"
    selected = pdf.add(
        f"<< /Type /Annot /Subtype /Widget /FT /Btn /T (Agree) /F 4 "
        f"/Rect {yes_rect} /V /Yes /AS /Yes "
        f"/AP << /N << /Off {off_appearance} 0 R /Yes {yes_appearance} 0 R >> >> >>"
    )
    unselected = pdf.add(
        f"<< /Type /Annot /Subtype /Widget /FT /Btn /T (Decline) /F 4 "
        f"/Rect {off_rect} /V /Off /AS /Off "
        f"/AP << /N << /Off {off_appearance} 0 R /Yes {yes_appearance} 0 R >> >> >>"
    )
    missing = pdf.add(
        f"<< /Type /Annot /Subtype /Widget /FT /Tx /T (Missing) /F 4 "
        f"/Rect {missing_rect} /V (Alice) >>"
    )
    acro_form = pdf.add(
        f"<< /Fields [{selected} 0 R {unselected} 0 R {missing} 0 R] "
        "/NeedAppearances true /DR << >> /DA (/F3 12 Tf 0 g) >>"
    )
    rotate_entry = f"/Rotate {rotation} " if rotation else ""
    pdf.set(
        page,
        "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 300 200] "
        f"{rotate_entry}/Resources << >> /Contents {content} 0 R "
        f"/Annots [{selected} 0 R {unselected} 0 R {missing} 0 R] >>",
    )
    pdf.set(pages, "<< /Type /Pages /Kids [3 0 R] /Count 1 >>")
    pdf.set(root, "<< /Type /Catalog /Pages 2 0 R /AcroForm " +
            f"{acro_form} 0 R >>")
    path.write_bytes(pdf.build(root))


def add_ocg_pdf(path: pathlib.Path) -> None:
    pdf = PdfBuilder()
    root = pdf.reserve()
    pages = pdf.reserve()
    page = pdf.reserve()
    oc1 = pdf.add(
        "<< /Type /OCG /Name (ScreenOnly) /Usage << /View << /ViewState /ON >> "
        "/Print << /PrintState /OFF >> >> >>"
    )
    oc2 = pdf.add(
        "<< /Type /OCG /Name (PrintOnly) /Usage << /View << /ViewState /OFF >> "
        "/Print << /PrintState /ON >> >> >>"
    )
    oc3 = pdf.add("<< /Type /OCG /Name (HiddenAlways) >>")
    fm_view = pdf.add_stream(
        f"/Type /XObject /Subtype /Form /BBox [0 0 80 80] /OC {oc1} 0 R "
        "/Resources << >>",
        b"0 0 1 rg 0 0 80 80 re f",
    )
    fm_print = pdf.add_stream(
        f"/Type /XObject /Subtype /Form /BBox [0 0 80 80] /OC {oc2} 0 R "
        "/Resources << >>",
        b"1 1 0 rg 0 0 80 80 re f",
    )
    im_view = pdf.add_stream(
        f"/Type /XObject /Subtype /Image /Width 1 /Height 1 "
        f"/ColorSpace /DeviceRGB /BitsPerComponent 8 /OC {oc1} 0 R",
        b"\x00\x00\xff",
    )
    im_print = pdf.add_stream(
        f"/Type /XObject /Subtype /Image /Width 1 /Height 1 "
        f"/ColorSpace /DeviceRGB /BitsPerComponent 8 /OC {oc2} 0 R",
        b"\xff\x00\x00",
    )
    content = pdf.add_stream(
        "",
        b"1 1 1 rg 0 0 300 200 re f\n"
        b"/OC /MC1 BDC 1 0 0 rg 10 110 80 80 re f EMC\n"
        b"/OC /MC2 BDC 0 1 0 rg 110 110 80 80 re f EMC\n"
        b"/OC /MC3 BDC 1 0 1 rg 210 110 80 80 re f EMC\n"
        b"q 1 0 0 1 10 10 cm /FmView Do Q\n"
        b"q 1 0 0 1 110 10 cm /FmPrint Do Q\n"
        b"q 40 0 0 80 210 10 cm /ImView Do Q\n"
        b"q 30 0 0 80 260 10 cm /ImPrint Do Q\n",
    )
    pdf.set(
        page,
        "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 300 200] "
        "/Resources << "
        "/Properties << /MC1 " + f"{oc1} 0 R /MC2 {oc2} 0 R /MC3 {oc3} 0 R >> "
        "/XObject << /FmView " + f"{fm_view} 0 R /FmPrint {fm_print} 0 R "
        f"/ImView {im_view} 0 R /ImPrint {im_print} 0 R >> >> "
        f"/Contents {content} 0 R >>",
    )
    pdf.set(pages, "<< /Type /Pages /Kids [3 0 R] /Count 1 >>")
    pdf.set(
        root,
        "<< /Type /Catalog /Pages 2 0 R /OCProperties << "
        f"/OCGs [{oc1} 0 R {oc2} 0 R {oc3} 0 R] "
        f"/D << /ON [{oc1} 0 R {oc2} 0 R] /OFF [{oc3} 0 R] "
        "/AS [ << /Event /View /Category [/View] "
        f"/OCGs [{oc1} 0 R {oc2} 0 R] >> "
        "<< /Event /Print /Category [/Print] "
        f"/OCGs [{oc1} 0 R {oc2} 0 R] >> ] >> >> >>",
    )
    path.write_bytes(pdf.build(root))


def add_transparency_font_pdf(path: pathlib.Path) -> None:
    pdf = PdfBuilder()
    root = pdf.reserve()
    pages = pdf.reserve()
    page = pdf.reserve()
    content = pdf.add_stream(
        "", b"0 0 1 rg 20 20 60 80 re f 1 1 1 rg 90 0 110 120 re f"
    )
    program, widths = load_cff_fixture()
    font = add_embedded_cff_font(pdf, program, widths)
    translucent = add_solid_appearance(pdf, "1 0 0", alpha=0.5)
    text_appearance = pdf.add_stream(
        f"/Type /XObject /Subtype /Form /BBox [0 0 80 80] "
        f"/Resources << /Font << /F3 {font} 0 R >> >>",
        b"0 0 0 rg BT /F3 48 Tf 10 20 Td (OK) Tj ET",
    )
    overlay = pdf.add(
        "<< /Type /Annot /Subtype /Square /Rect [20 20 80 100] /F 4 "
        f"/AP << /N {translucent} 0 R >> >>"
    )
    text_annot = pdf.add(
        "<< /Type /Annot /Subtype /FreeText /Rect [110 20 190 100] /F 4 "
        f"/AP << /N {text_appearance} 0 R >> >>"
    )
    pdf.set(
        page,
        "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 200 120] "
        f"/Resources << >> /Contents {content} 0 R "
        f"/Annots [{overlay} 0 R {text_annot} 0 R] >>",
    )
    pdf.set(pages, "<< /Type /Pages /Kids [3 0 R] /Count 1 >>")
    pdf.set(root, "<< /Type /Catalog /Pages 2 0 R >>")
    path.write_bytes(pdf.build(root))


def add_ocg_nested_pdf(path: pathlib.Path) -> None:
    """OCG on images referenced from inside a Form XObject.

    The top-level Form has no /OC entry; each image XObject draws its own /OC
    so the purpose-aware image lookup inside a form scope is exercised.
    """
    pdf = PdfBuilder()
    root = pdf.reserve()
    pages = pdf.reserve()
    page = pdf.reserve()
    oc1 = pdf.add(
        "<< /Type /OCG /Name (ScreenOnly) /Usage << /View << /ViewState /ON >> "
        "/Print << /PrintState /OFF >> >> >>"
    )
    oc2 = pdf.add(
        "<< /Type /OCG /Name (PrintOnly) /Usage << /View << /ViewState /OFF >> "
        "/Print << /PrintState /ON >> >> >>"
    )
    im_screen = pdf.add_stream(
        f"/Type /XObject /Subtype /Image /Width 1 /Height 1 "
        f"/ColorSpace /DeviceRGB /BitsPerComponent 8 /OC {oc1} 0 R",
        b"\x00\x00\xff",
    )
    im_print = pdf.add_stream(
        f"/Type /XObject /Subtype /Image /Width 1 /Height 1 "
        f"/ColorSpace /DeviceRGB /BitsPerComponent 8 /OC {oc2} 0 R",
        b"\xff\x00\x00",
    )
    nested = pdf.add_stream(
        "/Type /XObject /Subtype /Form /BBox [0 0 100 80] "
        f"/Resources << /XObject << /ImScreen {im_screen} 0 R "
        f"/ImPrint {im_print} 0 R >> >>",
        b"q 40 0 0 80 10 0 cm /ImScreen Do Q "
        b"q 30 0 0 80 60 0 cm /ImPrint Do Q",
    )
    content = pdf.add_stream(
        "",
        b"1 1 1 rg 0 0 300 200 re f\nq 1 0 0 1 10 10 cm /FmNested Do Q\n",
    )
    pdf.set(
        page,
        "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 300 200] "
        "/Resources << /XObject << /FmNested " + f"{nested} 0 R >> >> "
        f"/Contents {content} 0 R >>",
    )
    pdf.set(pages, "<< /Type /Pages /Kids [3 0 R] /Count 1 >>")
    pdf.set(
        root,
        "<< /Type /Catalog /Pages 2 0 R /OCProperties << "
        f"/OCGs [{oc1} 0 R {oc2} 0 R] /D << /ON [{oc1} 0 R {oc2} 0 R] "
        "/OFF [] /AS [ << /Event /View /Category [/View] "
        f"/OCGs [{oc1} 0 R {oc2} 0 R] >> << /Event /Print /Category [/Print] "
        f"/OCGs [{oc1} 0 R {oc2} 0 R] >> ] >> >> >>",
    )
    path.write_bytes(pdf.build(root))


def main() -> int:
    out_dir = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else (
        pathlib.Path(__file__).resolve().parent / "data" / "purpose"
    )
    out_dir.mkdir(parents=True, exist_ok=True)
    add_annotation_pdf(out_dir / "purpose-annotations.pdf")
    add_forms_pdf(out_dir / "purpose-forms.pdf", 0)
    add_forms_pdf(out_dir / "purpose-forms-rot90.pdf", 90)
    add_ocg_pdf(out_dir / "purpose-ocg.pdf")
    add_ocg_nested_pdf(out_dir / "purpose-ocg-nested.pdf")
    add_transparency_font_pdf(out_dir / "purpose-transparency-font.pdf")
    print(f"wrote purpose fixtures to {out_dir}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
