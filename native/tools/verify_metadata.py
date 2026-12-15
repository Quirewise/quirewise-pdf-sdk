"""Verify the additive ABI 2 document-metadata query through the shim.

Builds deterministic one-page PDFs in a temporary directory, so it runs on
Windows x64 and Linux x64 with only the built dynamic library and Python.
The .NET/PDF metadata decoder is the pinned PDF dependency; this script only
checks the state mapping, UTF-8 output, ownership and snapshot semantics.
"""
import argparse
import ctypes as c
from pathlib import Path
from tempfile import TemporaryDirectory


INFO_ABSENT = 0
INFO_PRESENT = 1
INFO_INVALID = 2
INFO_UNAVAILABLE = 3
ABSENT = 0
EMPTY = 1
PRESENT = 2
INVALID = 3
UNAVAILABLE = 4
INVALID_ARGUMENT = -1
SECURITY = -13

OLD_SYMBOLS = (
    "abi_version", "close", "document_bytes", "free_pixels", "lock_state",
    "open_file", "open_file_with_repair", "outline", "outline_free",
    "page_count", "page_info", "page_text", "page_text_free", "raster_page",
    "repair_count", "unlock",
)
FIELDS = ("title", "author", "subject", "keywords", "creator", "producer",
          "created", "modified")


class MetadataInfo(c.Structure):
    _fields_ = (
        ("struct_size", c.c_size_t),
        ("info_state", c.c_int),
        ("title_state", c.c_int),
        ("author_state", c.c_int),
        ("subject_state", c.c_int),
        ("keywords_state", c.c_int),
        ("creator_state", c.c_int),
        ("producer_state", c.c_int),
        ("created_state", c.c_int),
        ("modified_state", c.c_int),
        ("title", c.c_char_p),
        ("author", c.c_char_p),
        ("subject", c.c_char_p),
        ("keywords", c.c_char_p),
        ("creator", c.c_char_p),
        ("producer", c.c_char_p),
        ("created", c.c_char_p),
        ("modified", c.c_char_p),
    )


def require(condition, message):
    if not condition:
        raise RuntimeError(message)


def bind(path):
    lib = c.CDLL(str(path.resolve(strict=True)))
    for name in OLD_SYMBOLS + ("metadata_info", "metadata_free"):
        require(hasattr(lib, "qwv_" + name), f"missing qwv_{name}")
    lib.qwv_abi_version.restype = c.c_int
    require(lib.qwv_abi_version() == 2, "unexpected native ABI")
    require(c.sizeof(MetadataInfo) == 112, "unexpected metadata struct size")
    lib.qwv_open_file.argtypes = [c.c_char_p, c.c_char_p, c.POINTER(c.c_void_p)]
    lib.qwv_open_file.restype = c.c_int
    lib.qwv_unlock.argtypes = [c.c_void_p, c.c_char_p]
    lib.qwv_unlock.restype = c.c_int
    lib.qwv_close.argtypes = [c.c_void_p]
    lib.qwv_close.restype = None
    lib.qwv_page_count.argtypes = [c.c_void_p, c.POINTER(c.c_size_t)]
    lib.qwv_page_count.restype = c.c_int
    lib.qwv_page_info.argtypes = [c.c_void_p, c.c_size_t,
                                  c.POINTER(c.c_double), c.POINTER(c.c_double),
                                  c.POINTER(c.c_int)]
    lib.qwv_page_info.restype = c.c_int
    lib.qwv_metadata_info.argtypes = [c.c_void_p, c.POINTER(MetadataInfo)]
    lib.qwv_metadata_info.restype = c.c_int
    lib.qwv_metadata_free.argtypes = [c.POINTER(MetadataInfo)]
    lib.qwv_metadata_free.restype = None
    return lib


def open_doc(lib, path, password=None):
    doc = c.c_void_p()
    raw = password.encode("utf-8") if password is not None else None
    code = lib.qwv_open_file(str(path).encode("utf-8"), raw, c.byref(doc))
    require(code == 0 and doc.value, f"open {path.name} failed ({code})")
    return doc


def page_geometry(lib, doc):
    width, height, rotation = c.c_double(), c.c_double(), c.c_int()
    code = lib.qwv_page_info(doc, 0, c.byref(width), c.byref(height),
                             c.byref(rotation))
    return code, width.value, height.value


def page_count(lib, doc):
    value = c.c_size_t()
    require(lib.qwv_page_count(doc, c.byref(value)) == 0, "page_count failed")
    return value.value


def metadata(lib, doc):
    """Returns (states, strings) copied out before the native buffers are freed."""
    info = MetadataInfo()
    info.struct_size = c.sizeof(MetadataInfo)
    code = lib.qwv_metadata_info(doc, c.byref(info))
    require(code == 0, f"qwv_metadata_info failed ({code})")
    try:
        states = {
            "info": info.info_state,
            **{name: getattr(info, name + "_state") for name in FIELDS},
        }
        values = {}
        for name in FIELDS:
            raw = getattr(info, name)
            values[name] = None if raw is None else raw.decode("utf-8")
        return states, values
    finally:
        lib.qwv_metadata_free(c.byref(info))


def expect_metadata(lib, doc, label, info_state, states, values):
    actual_states, actual_values = metadata(lib, doc)
    require(actual_states["info"] == info_state,
            f"{label}: info_state {actual_states['info']} != {info_state}")
    for name, expected in states.items():
        require(actual_states[name] == expected,
                f"{label}: {name}_state {actual_states[name]} != {expected}")
    for name, expected in values.items():
        require(actual_values[name] == expected,
                f"{label}: {name} {actual_values[name]!r} != {expected!r}")
    require(page_count(lib, doc) == 1, f"{label}: page count changed")
    return actual_states, actual_values


# --------------------------------------------------------------- fixtures ---

def hexstr(raw):
    return b"<" + raw.hex().upper().encode("ascii") + b">"


def utf16(text):
    return b"\xfe\xff" + text.encode("utf-16-be")


def utf8bom(text):
    return b"\xef\xbb\xbf" + text.encode("utf-8")


def info_dict(fields):
    parts = [b"<<"]
    for key, value in fields:
        parts.append(b" /" + key.encode("ascii") + b" " + value)
    parts.append(b" >>")
    return b"".join(parts)


def build_pdf(info=None, *, info_obj=None, media=(200, 300), content=None):
    content = content if content is not None else b"q 0 0 1 rg 20 20 80 60 re f Q"
    stream = (b"<< /Length %d >>\nstream\n" % len(content) + content
              + b"\nendstream")
    objects = {
        1: b"<< /Type /Catalog /Pages 2 0 R >>",
        2: b"<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
        3: b"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 %d %d] "
           b"/Resources << >> /Contents 5 0 R >>" % media,
        5: stream,
    }
    if info_obj is not None:
        objects[4] = info_obj
    elif info is not None:
        objects[4] = info
    pdf = bytearray(b"%PDF-1.4\n%\xe2\xe3\xcf\xd3\n")
    offsets = {}
    for number in sorted(objects):
        offsets[number] = len(pdf)
        pdf += b"%d 0 obj\n" % number + objects[number] + b"\nendobj\n"
    xref = len(pdf)
    pdf += b"xref\n0 6\n0000000000 65535 f \n"
    for number in range(1, 6):
        if number in offsets:
            pdf += b"%010d 00000 n \n" % offsets[number]
        else:
            pdf += b"0000000000 65535 f \n"
    pdf += b"trailer\n<< /Size 6 /Root 1 0 R"
    if 4 in objects:
        pdf += b" /Info 4 0 R"
    pdf += b" >>\nstartxref\n%d\n%%%%EOF\n" % xref
    return bytes(pdf)


def fixtures():
    out = {}
    out["rich.pdf"] = build_pdf(info_dict([
        ("Title", hexstr(utf16("文档标题：四季"))),
        ("Author", hexstr(utf16("李雷"))),
        ("Subject", hexstr(utf8bom("主题：四季"))),
        ("Keywords", hexstr(b"four,seasons")),
        ("Creator", hexstr(utf16("Quirewise 测试"))),
        ("Producer", hexstr(utf16("Quirewise SDK"))),
        ("CreationDate", hexstr(b"D:20261215153000+08'00'")),
        ("ModDate", hexstr(b"D:20261215073000Z")),
    ]))
    out["no-info.pdf"] = build_pdf()
    out["missing-fields.pdf"] = build_pdf(info_dict([
        ("Subject", hexstr(b"only subject")),
    ]))
    out["empty.pdf"] = build_pdf(info_dict([
        ("Title", b"()"), ("Author", b"()"), ("Subject", b"(   )"),
        ("Keywords", b"null"),
    ]))
    out["long.pdf"] = build_pdf(info_dict([
        ("Title", hexstr(b"A" * 60000)),
        ("Author", hexstr(utf16("长作者"))),
    ]))
    out["overlong.pdf"] = build_pdf(info_dict([
        ("Title", hexstr(b"T" * 65537)),
        ("Author", hexstr(utf16("正常作者"))),
    ]))
    out["pdfdoc.pdf"] = build_pdf(info_dict([
        ("Title", hexstr(b"Caf\xe9")),
        ("Subject", hexstr(b"\x80")),
    ]))
    out["names.pdf"] = build_pdf(info_dict([
        ("Title", b"/MyTitle"), ("Author", b"/JaneDoe"),
    ]))
    out["damaged-utf16.pdf"] = build_pdf(info_dict([
        ("Title", hexstr(bytes([0xFE, 0xFF, 0xD8, 0x00, 0x00, 0x41]))),
        ("Author", hexstr(bytes([0xFE, 0xFF, 0x00, 0x41, 0x00]))),
        ("Subject", hexstr(bytes([0xFE, 0xFF, 0x00, 0x41, 0x00, 0x00,
                                  0x00, 0x42]))),
    ]))
    out["invalid-types.pdf"] = build_pdf(info_dict([
        ("Title", b"12345"),
        ("Author", b"[(a)]"),
        ("Subject", b"true"),
        ("Keywords", b"null"),
        ("Creator", hexstr(bytes([0xEF, 0xBB, 0xBF, 0xFF, 0xFE]))),
        ("Producer", hexstr(bytes([0xFE, 0xFF, 0x00, 0x41, 0x00, 0x00,
                                   0x00, 0x42]))),
        ("CreationDate", b"17"),
        ("ModDate", hexstr(b"D:20261215073000Z")),
    ]))
    out["broken-ref.pdf"] = build_pdf(info_dict([
        ("Title", b"99 0 R"),
        ("Author", hexstr(utf16("有效作者"))),
    ]))
    out["broken-info.pdf"] = build_pdf(info_obj=b"42")
    out["snapshot-a.pdf"] = build_pdf(info_dict([
        ("Title", hexstr(utf16("快照 A"))),
        ("Author", hexstr(utf16("作者 A"))),
    ]), media=(200, 300))
    out["snapshot-b.pdf"] = build_pdf(info_dict([
        ("Title", hexstr(utf16("快照 B"))),
        ("Author", hexstr(utf16("作者 B"))),
    ]), media=(300, 400))
    return out


# ----------------------------------------------------------------- checks ---

def check_rich(lib, base):
    doc = open_doc(lib, base / "rich.pdf")
    try:
        states, values = expect_metadata(
            lib, doc, "rich", INFO_PRESENT,
            {name: PRESENT for name in FIELDS},
            {
                "title": "文档标题：四季", "author": "李雷",
                "subject": "主题：四季", "keywords": "four,seasons",
                "creator": "Quirewise 测试", "producer": "Quirewise SDK",
                "created": "D:20261215153000+08'00'",
                "modified": "D:20261215073000Z",
            })
        require(states["title"] == PRESENT, "rich title state")
        # Repeated queries copy the same cache; both results free cleanly.
        for _ in range(3):
            again = metadata(lib, doc)
            require(again == (states, values), "repeated metadata differs")
        code, width, height = page_geometry(lib, doc)
        require(code == 0 and (width, height) == (200.0, 300.0),
                "rich page geometry changed")
    finally:
        lib.qwv_close(doc)


def check_missing_and_empty(lib, base):
    doc = open_doc(lib, base / "no-info.pdf")
    try:
        expect_metadata(lib, doc, "no-info", INFO_ABSENT,
                        {name: ABSENT for name in FIELDS},
                        {name: None for name in FIELDS})
    finally:
        lib.qwv_close(doc)

    doc = open_doc(lib, base / "missing-fields.pdf")
    try:
        states, values = expect_metadata(
            lib, doc, "missing-fields", INFO_PRESENT,
            {"title": ABSENT, "author": ABSENT, "subject": PRESENT,
             "keywords": ABSENT, "creator": ABSENT, "producer": ABSENT,
             "created": ABSENT, "modified": ABSENT},
            {"title": None, "author": None, "subject": "only subject"})
        require(values["title"] is None, "missing title is NULL")
    finally:
        lib.qwv_close(doc)

    doc = open_doc(lib, base / "empty.pdf")
    try:
        expect_metadata(
            lib, doc, "empty", INFO_PRESENT,
            {"title": EMPTY, "author": EMPTY, "subject": PRESENT,
             "keywords": ABSENT},
            {"title": "", "author": "", "subject": "   ", "keywords": None})
    finally:
        lib.qwv_close(doc)


def check_encodings_and_bounds(lib, base):
    doc = open_doc(lib, base / "pdfdoc.pdf")
    try:
        expect_metadata(lib, doc, "pdfdoc", INFO_PRESENT,
                        {"title": PRESENT, "subject": PRESENT},
                        {"title": "Café", "subject": "\u2022"})
    finally:
        lib.qwv_close(doc)

    doc = open_doc(lib, base / "names.pdf")
    try:
        expect_metadata(lib, doc, "names", INFO_PRESENT,
                        {"title": PRESENT, "author": PRESENT},
                        {"title": "MyTitle", "author": "JaneDoe"})
    finally:
        lib.qwv_close(doc)

    doc = open_doc(lib, base / "long.pdf")
    try:
        states, values = expect_metadata(
            lib, doc, "long", INFO_PRESENT,
            {"title": PRESENT, "author": PRESENT},
            {"author": "长作者"})
        require(len(values["title"]) == 60000 and
                values["title"][:1] == "A" and values["title"][-1:] == "A",
                "long title was not returned in full")
    finally:
        lib.qwv_close(doc)

    doc = open_doc(lib, base / "overlong.pdf")
    try:
        expect_metadata(lib, doc, "overlong", INFO_PRESENT,
                        {"title": INVALID, "author": PRESENT},
                        {"title": None, "author": "正常作者"})
    finally:
        lib.qwv_close(doc)


def check_damaged(lib, base):
    doc = open_doc(lib, base / "invalid-types.pdf")
    try:
        expect_metadata(
            lib, doc, "invalid-types", INFO_PRESENT,
            {"title": INVALID, "author": INVALID, "subject": INVALID,
             "keywords": ABSENT, "creator": INVALID, "producer": INVALID,
             "created": INVALID, "modified": PRESENT},
            {"title": None, "author": None, "subject": None, "keywords": None,
             "creator": None, "producer": None, "created": None,
             "modified": "D:20261215073000Z"})
        code, width, height = page_geometry(lib, doc)
        require(code == 0 and (width, height) == (200.0, 300.0),
                "damaged metadata changed page geometry")
    finally:
        lib.qwv_close(doc)

    doc = open_doc(lib, base / "broken-ref.pdf")
    try:
        expect_metadata(lib, doc, "broken-ref", INFO_PRESENT,
                        {"title": INVALID, "author": PRESENT},
                        {"title": None, "author": "有效作者"})
    finally:
        lib.qwv_close(doc)

    doc = open_doc(lib, base / "broken-info.pdf")
    try:
        expect_metadata(lib, doc, "broken-info", INFO_INVALID,
                        {name: INVALID for name in FIELDS},
                        {name: None for name in FIELDS})
        code, width, height = page_geometry(lib, doc)
        require(code == 0 and (width, height) == (200.0, 300.0),
                "invalid /Info changed page geometry")
    finally:
        lib.qwv_close(doc)

    doc = open_doc(lib, base / "damaged-utf16.pdf")
    try:
        expect_metadata(lib, doc, "damaged-utf16", INFO_PRESENT,
                        {"title": PRESENT, "author": PRESENT,
                         "subject": INVALID},
                        {"title": "\ufffdA", "author": "A", "subject": None})
    finally:
        lib.qwv_close(doc)


def check_snapshot(lib, base):
    path = base / "snapshot-live.pdf"
    path.write_bytes((base / "snapshot-a.pdf").read_bytes())
    doc = open_doc(lib, path)
    try:
        info = MetadataInfo()
        info.struct_size = c.sizeof(MetadataInfo)
        require(lib.qwv_metadata_info(doc, c.byref(info)) == 0,
                "snapshot A metadata query failed")
        # Replace the path after open: the native query must still see A.
        path.write_bytes((base / "snapshot-b.pdf").read_bytes())
        require(info.title == "快照 A".encode("utf-8"), "snapshot A title")
        states, values = metadata(lib, doc)
        require(values["title"] == "快照 A" and values["author"] == "作者 A",
                "replaced file changed the opened snapshot metadata")
        code, width, height = page_geometry(lib, doc)
        require(code == 0 and (width, height) == (200.0, 300.0),
                "replaced file changed the opened snapshot page")
        # Copies survive close; delete the path and close the handle.
        path.unlink()
        lib.qwv_close(doc)
        doc = None
        require(info.title == "快照 A".encode("utf-8"),
                "metadata copy did not survive close")
        require(info.author == "作者 A".encode("utf-8"),
                "metadata author copy did not survive close")
        lib.qwv_metadata_free(c.byref(info))
    finally:
        if doc is not None:
            lib.qwv_close(doc)
    path.write_bytes((base / "snapshot-b.pdf").read_bytes())
    doc = open_doc(lib, path)
    try:
        expect_metadata(lib, doc, "snapshot-b", INFO_PRESENT,
                        {"title": PRESENT, "author": PRESENT},
                        {"title": "快照 B", "author": "作者 B"})
        code, width, height = page_geometry(lib, doc)
        require(code == 0 and (width, height) == (300.0, 400.0),
                "fresh open did not read snapshot B page")
    finally:
        lib.qwv_close(doc)


def check_encrypted(lib, encrypted):
    doc = open_doc(lib, encrypted)
    try:
        expect_metadata(lib, doc, "locked", INFO_UNAVAILABLE,
                        {name: UNAVAILABLE for name in FIELDS},
                        {name: None for name in FIELDS})
        code, _, _ = page_geometry(lib, doc)
        require(code == SECURITY, f"locked page_info code {code} != {SECURITY}")
        require(lib.qwv_unlock(doc, b"wrong") == SECURITY,
                "wrong password was accepted")
        states, _ = metadata(lib, doc)
        require(states["info"] == INFO_UNAVAILABLE,
                "wrong password exposed metadata")
        require(lib.qwv_unlock(doc, b"secret") == 0, "unlock failed")
        expect_metadata(
            lib, doc, "unlocked", INFO_PRESENT,
            {"title": ABSENT, "author": PRESENT, "subject": ABSENT,
             "keywords": ABSENT, "creator": PRESENT, "producer": PRESENT,
             "created": PRESENT, "modified": ABSENT},
            {
                "title": None,
                "author": "Evangelos Vlachogiannis",
                "creator": "Writer",
                "producer": "OpenOffice.org 2.1",
                "created": "D:20070223175637+02'00'",
                "modified": None,
            })
        code, width, height = page_geometry(lib, doc)
        require(code == 0 and (width, height) == (595.0, 842.0),
                "unlocked page geometry changed")
    finally:
        lib.qwv_close(doc)

    doc = open_doc(lib, encrypted, "secret")
    try:
        states, values = metadata(lib, doc)
        require(states["info"] == INFO_PRESENT and
                values["author"] == "Evangelos Vlachogiannis",
                "password open did not expose metadata")
    finally:
        lib.qwv_close(doc)


def check_arguments(lib, base):
    info = MetadataInfo()
    info.struct_size = c.sizeof(MetadataInfo)
    require(lib.qwv_metadata_info(None, None) == INVALID_ARGUMENT,
            "NULL output was accepted")
    info.struct_size = 0
    require(lib.qwv_metadata_info(None, c.byref(info)) == INVALID_ARGUMENT,
            "short struct_size was accepted")
    info.struct_size = c.sizeof(MetadataInfo)
    require(lib.qwv_metadata_info(None, c.byref(info)) == INVALID_ARGUMENT,
            "NULL handle was accepted")
    require(info.info_state == INFO_UNAVAILABLE and
            info.title_state == UNAVAILABLE and info.title is None,
            "NULL handle defaults are not UNAVAILABLE")
    lib.qwv_metadata_free(None)
    zero = MetadataInfo()
    lib.qwv_metadata_free(c.byref(zero))


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("library", type=Path)
    parser.add_argument("--encrypted-fixture", type=Path, default=None)
    args = parser.parse_args()
    root = Path(__file__).resolve().parents[2]
    encrypted = (args.encrypted_fixture
                 if args.encrypted_fixture is not None
                 else root / "view" / "tests" / "data" / "pdf" /
                 "encrypted-rc4.pdf")
    require(encrypted.is_file(), f"missing encrypted fixture {encrypted}")
    lib = bind(args.library)
    with TemporaryDirectory() as folder:
        base = Path(folder)
        for name, data in fixtures().items():
            (base / name).write_bytes(data)
        check_rich(lib, base)
        check_missing_and_empty(lib, base)
        check_encodings_and_bounds(lib, base)
        check_damaged(lib, base)
        check_snapshot(lib, base)
        check_encrypted(lib, encrypted)
        check_arguments(lib, base)
    print("verify_metadata: ok (ABI 2, qwv_metadata_info, 16 old symbols kept)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
