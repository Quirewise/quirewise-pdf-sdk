"""Small ctypes binding for the Quirewise ABI 3 shared library.

Used by the native/tools/verify_*.py scripts. It intentionally contains only
the ABI 3 structures and methods those probes need. The authoritative
definitions live in native/include/quirewise/qwv.h.
"""
import ctypes as c
import pathlib
import re

ABI_VERSION = 3
STATUS_OK = 0
STATUS_INVALID = -1
STATUS_RESOURCE_LIMIT = -11
STATUS_CANCELLED = -12
STATUS_SECURITY = -13
STATUS_ABI_MISMATCH = -15
STATUS_STRUCT_SIZE = -16

PURPOSE_VIEW = 0
PURPOSE_PRINT = 1
RASTER_FLAG_ALLOW_TRUNCATED = 1
RASTER_REPORT_FLAG_TRUNCATED = 1


class QwvFontOptions(c.Structure):
    _fields_ = (
        ("struct_size", c.c_size_t),
        ("abi_version", c.c_uint32),
        ("reserved", c.c_uint32),
        ("flags", c.c_uint32),
        ("reserved2", c.c_uint32),
        ("user_dir_count", c.c_size_t),
        ("user_dirs", c.POINTER(c.c_char_p)),
        ("system_dir_count", c.c_size_t),
        ("system_dirs", c.POINTER(c.c_char_p)),
    )


class QwvOpenOptions(c.Structure):
    _fields_ = (
        ("struct_size", c.c_size_t),
        ("abi_version", c.c_uint32),
        ("reserved", c.c_uint32),
        ("password", c.c_char_p),
        ("repair_level", c.c_int),
        ("flags", c.c_uint32),
        ("fonts", c.POINTER(QwvFontOptions)),
    )


class QwvPageInfo(c.Structure):
    _fields_ = (
        ("struct_size", c.c_size_t),
        ("abi_version", c.c_uint32),
        ("reserved", c.c_uint32),
        ("index", c.c_size_t),
        ("media_x0", c.c_double), ("media_y0", c.c_double),
        ("media_x1", c.c_double), ("media_y1", c.c_double),
        ("crop_x0", c.c_double), ("crop_y0", c.c_double),
        ("crop_x1", c.c_double), ("crop_y1", c.c_double),
        ("has_crop_box", c.c_int),
        ("rotation", c.c_int),
        ("width", c.c_double),
        ("height", c.c_double),
        ("user_unit", c.c_double),
    )


class QwvTextInfo(c.Structure):
    _fields_ = (
        ("struct_size", c.c_size_t),
        ("abi_version", c.c_uint32),
        ("reserved", c.c_uint32),
        ("page_index", c.c_size_t),
        ("page_count", c.c_size_t),
        ("line_count", c.c_size_t),
        ("cluster_count", c.c_size_t),
        ("char_count", c.c_size_t),
        ("glyph_count", c.c_size_t),
        ("source_count", c.c_size_t),
        ("blank_cluster_count", c.c_size_t),
        ("invisible_cluster_count", c.c_size_t),
        ("unknown_visibility_count", c.c_size_t),
        ("glyphless_cluster_count", c.c_size_t),
        ("unmapped_cluster_count", c.c_size_t),
        ("type3_cluster_count", c.c_size_t),
        ("real_image_count", c.c_size_t),
        ("xobject_image_count", c.c_size_t),
        ("inline_image_count", c.c_size_t),
        ("form_image_count", c.c_size_t),
        ("smask_image_count", c.c_size_t),
        ("synthetic_glyph_image_count", c.c_size_t),
        ("diagnostic_count", c.c_size_t),
        ("flags", c.c_uint32),
        ("refinement", c.c_uint32),
        ("reading_order_flags", c.c_uint32),
        ("reading_order_mode", c.c_uint32),
    )


class QwvTextSearchResult(c.Structure):
    _fields_ = (
        ("struct_size", c.c_size_t),
        ("abi_version", c.c_uint32),
        ("reserved", c.c_uint32),
        ("found", c.c_int),
        ("reserved2", c.c_uint32),
        ("norm_start_u16", c.c_size_t),
        ("norm_end_u16", c.c_size_t),
    )


class QwvSecurityInfo(c.Structure):
    _fields_ = (
        ("struct_size", c.c_size_t),
        ("abi_version", c.c_uint32),
        ("reserved", c.c_uint32),
        ("encryption", c.c_int),
        ("lock_state", c.c_int),
        ("print_permission", c.c_int),
        ("session", c.c_int),
    )


class QwvMetadataInfo(c.Structure):
    _fields_ = (
        ("struct_size", c.c_size_t),
        ("abi_version", c.c_uint32),
        ("reserved", c.c_uint32),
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


class QwvViewPreferences(c.Structure):
    _fields_ = (
        ("struct_size", c.c_size_t),
        ("abi_version", c.c_uint32),
        ("reserved", c.c_uint32),
        ("hide_toolbar", c.c_int),
        ("hide_menubar", c.c_int),
        ("hide_window_ui", c.c_int),
        ("fit_window", c.c_int),
        ("display_doc_title", c.c_int),
        ("direction", c.c_int),
        ("print_scaling_none", c.c_int),
    )


class QwvRasterRequest(c.Structure):
    _fields_ = (
        ("struct_size", c.c_size_t),
        ("abi_version", c.c_uint32),
        ("reserved", c.c_uint32),
        ("purpose", c.c_int),
        ("flags", c.c_uint32),
        ("scale", c.c_double),
        ("max_pixels", c.c_size_t),
        ("has_region", c.c_int),
        ("reserved2", c.c_uint32),
        ("region_x", c.c_double),
        ("region_y", c.c_double),
        ("region_width", c.c_double),
        ("region_height", c.c_double),
        ("operation_id", c.c_uint64),
    )


class QwvRasterReport(c.Structure):
    _fields_ = (
        ("struct_size", c.c_size_t),
        ("abi_version", c.c_uint32),
        ("reserved", c.c_uint32),
        ("purpose", c.c_int),
        ("flags", c.c_uint32),
        ("pixels", c.POINTER(c.c_ubyte)),
        ("width", c.c_int),
        ("height", c.c_int),
        ("bytes", c.c_size_t),
        ("ops_applied", c.c_size_t),
        ("ops_skipped", c.c_size_t),
        ("coverage", c.c_uint32),
        ("reserved2", c.c_uint32),
        ("annotations_missing_appearance", c.c_size_t),
        ("widgets_missing_appearance", c.c_size_t),
        ("needs_appearances", c.c_int),
        ("reserved3", c.c_int),
    )


def bind(library):
    """Bind the common ABI 3 entry points on a loaded library."""
    lib = c.CDLL(str(pathlib.Path(library).resolve()))
    size, number, real, text, ptr = (c.c_size_t, c.c_int, c.c_double,
                                     c.c_char_p, c.c_void_p)
    signatures = {
        "qwv_abi_version": (number, []),
        "qwv_abi_check": (number, [c.c_uint32]),
        "qwv_version_string": (text, []),
        "qwv_status_name": (text, [number]),
        "qwv_capabilities": (c.c_uint32, []),
        "qwv_open_options_init": (None, [c.POINTER(QwvOpenOptions)]),
        "qwv_font_options_init": (None, [c.POINTER(QwvFontOptions)]),
        "qwv_open_document": (number, [text, c.POINTER(QwvOpenOptions),
                                      c.POINTER(ptr)]),
        "qwv_close": (None, [ptr]),
        "qwv_unlock": (number, [ptr, text]),
        "qwv_lock_state": (number, [ptr]),
        "qwv_page_count": (number, [ptr, c.POINTER(size)]),
        "qwv_page_geometry": (number, [ptr, size, c.POINTER(QwvPageInfo)]),
        "qwv_security_info": (number, [ptr, c.POINTER(QwvSecurityInfo)]),
        "qwv_metadata_info": (number, [ptr, c.POINTER(QwvMetadataInfo)]),
        "qwv_metadata_free": (None, [c.POINTER(QwvMetadataInfo)]),
        "qwv_view_preferences": (number, [ptr, c.POINTER(QwvViewPreferences)]),
        "qwv_text_snapshot_open": (number, [ptr, size, c.c_uint32,
                                            c.POINTER(ptr)]),
        "qwv_text_snapshot_close": (None, [ptr]),
        "qwv_text_info": (number, [ptr, c.POINTER(QwvTextInfo)]),
        "qwv_text_source_text": (text, [ptr, c.POINTER(size)]),
        "qwv_text_normalized_text": (text, [ptr, c.POINTER(size)]),
        "qwv_text_search": (number, [ptr, text, size,
                                     c.POINTER(QwvTextSearchResult)]),
        "qwv_text_select_logical": (number, [ptr, size, size,
                                             c.POINTER(ptr)]),
        "qwv_text_select_points": (number, [ptr, real, real, real, real,
                                            c.POINTER(ptr)]),
        "qwv_text_selection_text": (text, [ptr, c.POINTER(size)]),
        "qwv_text_selection_cluster_count": (size, [ptr]),
        "qwv_text_selection_close": (None, [ptr]),
        "qwv_raster": (number, [ptr, size, c.POINTER(QwvRasterRequest),
                                c.POINTER(QwvRasterReport)]),
        "qwv_raster_free": (None, [c.POINTER(QwvRasterReport)]),
        "qwv_operation_open": (number, [c.POINTER(c.c_uint64)]),
        "qwv_operation_cancel": (number, [c.c_uint64]),
        "qwv_operation_state": (number, [c.c_uint64, c.POINTER(c.c_int),
                                         c.POINTER(c.c_int)]),
        "qwv_operation_release": (number, [c.c_uint64]),
    }
    for name, (restype, argtypes) in signatures.items():
        func = getattr(lib, name)
        func.restype = restype
        func.argtypes = argtypes
    return lib


def gate(cls, abi_version=ABI_VERSION, **fields):
    value = cls()
    value.struct_size = c.sizeof(cls)
    value.abi_version = abi_version
    for key, item in fields.items():
        setattr(value, key, item)
    return value


def open_options(password=None):
    options = QwvOpenOptions()
    options.struct_size = c.sizeof(QwvOpenOptions)
    options.abi_version = ABI_VERSION
    if password is not None:
        options.password = password.encode("utf-8") if isinstance(
            password, str) else password
    return options


def open_document(lib, path, password=None):
    options = open_options(password)
    doc = c.c_void_p()
    status = lib.qwv_open_document(str(path).encode("utf-8"), c.byref(options),
                                   c.byref(doc))
    return status, doc


def open_fixture(lib, data_dir, name, password=None):
    return open_document(lib, pathlib.Path(data_dir) / name, password)


def public_symbols(header):
    text = pathlib.Path(header).read_text(encoding="utf-8")
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
    text = re.sub(r"//.*", "", text)
    names = set()
    for match in re.finditer(r"QWV_API\s+[^;]*?\b(qwv_[a-zA-Z0-9_]+)\s*\(",
                             text, re.S):
        names.add(match.group(1))
    return sorted(names)


def require(condition, message):
    if not condition:
        raise RuntimeError(message)


def check_status(actual, expected, message):
    require(actual == expected,
            f"{message}: got {actual}, expected {expected}")
