#!/usr/bin/env python3
"""Verify ABI 3 document metadata states and ownership.

Covers an absent /Info (bookmarks fixture), a syntactically valid /Info with
Title and Author, the metadata layout gate, and free/reopen independence.

Usage:
  verify_metadata.py <quirewise.dll|libquirewise.so> [--data-dir DIR]
"""
import argparse
import ctypes as c
import pathlib
import sys
import tempfile

from qwv_ctypes import (
    ABI_VERSION, QwvMetadataInfo, bind, check_status, gate, open_document,
    open_fixture, require,
)


def minimal_info_pdf():
    objects = [
        b'<< /Type /Catalog /Pages 2 0 R >>',
        b'<< /Type /Pages /Kids [3 0 R] /Count 1 >>',
        b'<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 100] >>',
        b'<< /Title (Hello) /Author (World) >>',
    ]
    pdf = bytearray(b'%PDF-1.4\n%\xe2\xe3\xcf\xd3\n')
    entries = [b'0000000000 65535 f \n']
    for index, obj in enumerate(objects, 1):
        entries.append(b'%010d 00000 n \n' % len(pdf))
        pdf += b'%d 0 obj\n' % index + obj + b'\nendobj\n'
    xref = len(pdf)
    pdf += b'xref\n0 %d\n' % len(entries) + b''.join(entries)
    pdf += (b'trailer\n<< /Size %d /Root 1 0 R /Info 4 0 R >>\nstartxref\n%d\n'
            b'%%%%EOF\n' % (len(entries), xref))
    return bytes(pdf)


def query(lib, doc):
    info = gate(QwvMetadataInfo)
    check_status(lib.qwv_metadata_info(doc, c.byref(info)), 0,
                 "metadata query")
    return info


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("library", type=pathlib.Path)
    parser.add_argument("--data-dir", type=pathlib.Path, default=None)
    args = parser.parse_args()
    lib = bind(args.library)
    require(lib.qwv_abi_version() == ABI_VERSION, "not an ABI 3 library")
    root = pathlib.Path(__file__).resolve().parents[2]
    data_dir = args.data_dir or root / "view" / "tests" / "data" / "pdf"

    # Absent /Info: every string is NULL and no allocation is owned.
    code, doc = open_fixture(lib, data_dir, "bookmarks.pdf")
    require(code == 0 and doc.value, "bookmarks fixture opens")
    try:
        info = query(lib, doc)
        require(info.info_state == 0, "absent /Info not reported ABSENT")
        require(info.title_state == 0 and info.author_state == 0,
                "absent fields not reported ABSENT")
        require(not info.title and not info.author,
                "absent metadata allocated strings")
        lib.qwv_metadata_free(c.byref(info))
        pages = c.c_size_t()
        require(lib.qwv_page_count(doc, c.byref(pages)) == 0 and pages.value == 2,
                "metadata disturbed page count")
    finally:
        lib.qwv_close(doc)

    # Present /Info: strings are owned copies independent of the handle.
    with tempfile.TemporaryDirectory() as folder:
        path = pathlib.Path(folder, "info.pdf")
        path.write_bytes(minimal_info_pdf())
        code, doc = open_document(lib, path)
        require(code == 0 and doc.value, "rich metadata fixture opens")
        info = query(lib, doc)
        try:
            require(info.info_state == 1, "/Info not reported PRESENT")
            require(info.title_state == 2 and info.author_state == 2,
                    "Title/Author not reported PRESENT")
            require(info.title == b"Hello" and info.author == b"World",
                    f"unexpected metadata {info.title!r}/{info.author!r}")
            require(info.subject is None and info.created_state == 0,
                    "absent Subject did not stay NULL/ABSENT")
            lib.qwv_close(doc)
            doc = c.c_void_p()
            # The copies stay valid after close until qwv_metadata_free.
            require(info.title == b"Hello" and info.author == b"World",
                    "metadata strings did not survive close")
        finally:
            lib.qwv_metadata_free(c.byref(info))
            lib.qwv_close(doc)

    # Metadata layout gate: old/short structures fail before any field write.
    short = gate(QwvMetadataInfo, struct_size=c.sizeof(QwvMetadataInfo) - 8)
    code, doc = open_fixture(lib, data_dir, "bookmarks.pdf")
    require(code == 0 and doc.value, "gate fixture opens")
    try:
        require(lib.qwv_metadata_info(doc, c.byref(short)) == -16,
                "wrong metadata size not rejected")
        short.struct_size = c.sizeof(QwvMetadataInfo)
        short.abi_version = 2
        require(lib.qwv_metadata_info(doc, c.byref(short)) == -15,
                "wrong metadata ABI not rejected")
    finally:
        lib.qwv_close(doc)

    print("verify_metadata: ok (ABI 3 absent/present /Info, ownership across "
          "close, layout gate)")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except RuntimeError as error:
        print(f"verify_metadata: {error}", file=sys.stderr)
        sys.exit(1)
