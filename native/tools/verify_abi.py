#!/usr/bin/env python3
"""Verify the ABI 3 version gate and exported symbol surface of libquirewise.

Usage:
  verify_abi.py <quirewise.dll|libquirewise.so> [--expect-mismatch]

Without --expect-mismatch the library must report ABI 3; all public qwv_*
declarations must be resolvable and no removed ABI 2 symbol may resolve.
With --expect-mismatch the library must report an ABI other than 3 (for example
a real ABI 2 binary); only qwv_abi_version() is called, and exit code 0 means
the old library was correctly rejected before any structure was touched.
"""
import argparse
import pathlib
import sys

from qwv_ctypes import bind, public_symbols, require

REMOVED_ABI2 = [
    "qwv_open_file", "qwv_open_file_with_repair", "qwv_page_info",
    "qwv_page_info_ex", "qwv_page_text", "qwv_page_text_free",
    "qwv_raster_page", "qwv_raster_page_for_purpose", "qwv_raster_page_ex",
    "qwv_raster_page_report", "qwv_raster_page_cancellable",
    "qwv_raster_purpose_mask", "qwv_raster_abi_version",
    "qwv_raster_diagnostic_coverage", "qwv_free_pixels",
    "qwv_raster_report_free", "qwv_cancel_capabilities",
]


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("library", type=pathlib.Path)
    parser.add_argument("--expect-mismatch", action="store_true")
    args = parser.parse_args()
    import ctypes as c
    lib = c.CDLL(str(args.library.resolve()))
    version = lib.qwv_abi_version
    version.restype = c.c_int
    version.argtypes = []
    reported = version()
    if args.expect_mismatch:
        require(reported != 3,
                f"expected an old library, but {args.library} reports ABI 3")
        print(f"ABI_MISMATCH rejected_old_library={reported} "
              f"no_struct_read=1 library={args.library.name}")
        return 0
    require(reported == 3,
            f"incompatible library: qwv_abi_version() returned {reported}, "
            f"need 3")
    bound = bind(args.library)
    require(bound.qwv_abi_check(3) == 0, "qwv_abi_check(3) failed")
    version_string = bound.qwv_version_string()
    require(version_string is not None and version_string.decode() != "",
            "qwv_version_string returned empty")
    caps = bound.qwv_capabilities()
    for bit in (0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13):
        require((caps & (1 << bit)) != 0, f"capability bit {bit} missing")
    require(bound.qwv_status_name(-16) == b"struct_size",
            "qwv_status_name(-16) is not struct_size")
    require(bound.qwv_status_name(-15) == b"abi_mismatch",
            "qwv_status_name(-15) is not abi_mismatch")
    header = (pathlib.Path(__file__).resolve().parent.parent / "include" /
              "quirewise" / "qwv.h")
    expected = public_symbols(header)
    missing = [name for name in expected if not hasattr(lib, name)]
    require(not missing, f"missing public symbols: {' '.join(missing[:20])}")
    present = [name for name in REMOVED_ABI2 if hasattr(lib, name)]
    require(not present,
            f"removed ABI 2 symbols still exported: {' '.join(present)}")
    print(f"verify_abi: ok (abi=3 version={version_string.decode()} "
          f"symbols={len(expected)} removed=0 capabilities=0x{caps:X})")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except RuntimeError as error:
        print(f"verify_abi: {error}", file=sys.stderr)
        sys.exit(1)
