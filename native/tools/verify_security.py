#!/usr/bin/env python3
"""Verify ABI 3 security facts and PRINT permission enforcement.

Uses the synthetic permission fixtures in view/tests/data/pdf by default so it
runs on Windows x64 and Linux x64 with only the library and Python.

Usage:
  verify_security.py <quirewise.dll|libquirewise.so> [--data-dir DIR]
"""
import argparse
import ctypes as c
import pathlib
import sys

from qwv_ctypes import (
    PURPOSE_PRINT, PURPOSE_VIEW, QwvRasterReport, QwvRasterRequest,
    QwvSecurityInfo, QwvViewPreferences, bind, check_status, gate, open_fixture,
    require,
)

ENCRYPTED = 2
UNLOCKED, LOCKED, WRONG = 0, 1, 2
PRINT_UNKNOWN, PRINT_ALLOWED, PRINT_REDUCED, PRINT_DENIED = 0, 1, 2, 3
SESSION_NONE, SESSION_USER, SESSION_OWNER = 1, 2, 3


def security(lib, doc):
    info = gate(QwvSecurityInfo)
    check_status(lib.qwv_security_info(doc, c.byref(info)), 0,
                 "security query")
    return (info.encryption, info.lock_state, info.print_permission,
            info.session)


def raster(lib, doc, purpose):
    request = gate(QwvRasterRequest, purpose=purpose, scale=1.0, max_pixels=0)
    report = gate(QwvRasterReport)
    code = lib.qwv_raster(doc, 0, c.byref(request), c.byref(report))
    allocated = bool(report.pixels)
    lib.qwv_raster_free(c.byref(report))
    return code, allocated


def expect(lib, data_dir, name, password, expected, print_code,
           print_enforce=True):
    code, doc = open_fixture(lib, data_dir, name, password)
    require(code == 0 and doc.value, f"{name}: open failed ({code})")
    try:
        actual = security(lib, doc)
        require(actual == expected,
                f"{name} ({password!r}): security {actual} != {expected}")
        view_code, view_pixels = raster(lib, doc, PURPOSE_VIEW)
        require(view_code == 0 and view_pixels,
                f"{name}: VIEW failed ({view_code})")
        if print_enforce:
            code, pixels = raster(lib, doc, PURPOSE_PRINT)
            require(code == print_code,
                    f"{name}: PRINT returned {code}, expected {print_code}")
            if print_code == 0:
                require(pixels, f"{name}: PRINT allocated no pixels")
            else:
                require(not pixels, f"{name}: denied PRINT allocated pixels")
    finally:
        lib.qwv_close(doc)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("library", type=pathlib.Path)
    parser.add_argument("--data-dir", type=pathlib.Path, default=None)
    args = parser.parse_args()
    lib = bind(args.library)
    require(lib.qwv_abi_version() == 3, "not an ABI 3 library")
    root = pathlib.Path(__file__).resolve().parents[2]
    data_dir = args.data_dir or root / "view" / "tests" / "data" / "pdf"

    # Locked: encryption known, session none, permission unknown.
    code, doc = open_fixture(lib, data_dir, "permissions-print-denied.pdf")
    require(code == 0 and doc.value, "locked fixture opens")
    try:
        require(security(lib, doc) ==
                (ENCRYPTED, LOCKED, PRINT_UNKNOWN, SESSION_NONE),
                "locked security matrix")
        require(lib.qwv_lock_state(doc) == LOCKED, "lock_state locked")
        require(lib.qwv_unlock(doc, b"wrong") == -13,
                "wrong password not rejected")
        require(lib.qwv_lock_state(doc) == WRONG, "lock_state wrong")
        require(security(lib, doc)[2] == PRINT_UNKNOWN,
                "wrong password granted a permission")
        require(lib.qwv_unlock(doc, b"owner") == 0,
                "owner unlock after wrong password")
        require(security(lib, doc) ==
                (ENCRYPTED, UNLOCKED, PRINT_ALLOWED, SESSION_OWNER),
                "owner after wrong password")
        print_code, pixels = raster(lib, doc, PURPOSE_PRINT)
        require(print_code == 0 and pixels, "owner PRINT denied")
        require(lib.qwv_unlock(doc, b"") == 0, "unlock is idempotent")
    finally:
        lib.qwv_close(doc)

    # User denied for print; owner gets every permission.
    expect(lib, data_dir, "permissions-print-denied.pdf", "user",
           (ENCRYPTED, UNLOCKED, PRINT_DENIED, SESSION_USER), -13)
    expect(lib, data_dir, "permissions-print-denied.pdf", "owner",
           (ENCRYPTED, UNLOCKED, PRINT_ALLOWED, SESSION_OWNER), 0)
    expect(lib, data_dir, "permissions-print-allowed.pdf", "user",
           (ENCRYPTED, UNLOCKED, PRINT_ALLOWED, SESSION_USER), 0)
    expect(lib, data_dir, "permissions-print-reduced.pdf", "user",
           (ENCRYPTED, UNLOCKED, PRINT_REDUCED, SESSION_USER), 0)
    expect(lib, data_dir, "permissions-print-reduced.pdf", "owner",
           (ENCRYPTED, UNLOCKED, PRINT_ALLOWED, SESSION_OWNER), 0)
    # An empty user password opens unlocked as USER, never as OWNER.
    expect(lib, data_dir, "permissions-empty-user.pdf", None,
           (ENCRYPTED, UNLOCKED, PRINT_ALLOWED, SESSION_USER), 0)
    # /PrintScaling /None is a preference, never a permission grant.
    expect(lib, data_dir, "permissions-print-denied-scaling-none.pdf", "user",
           (ENCRYPTED, UNLOCKED, PRINT_DENIED, SESSION_USER), -13)
    code, doc = open_fixture(lib, data_dir,
                             "permissions-print-denied-scaling-none.pdf", "user")
    require(code == 0 and doc.value, "scaling fixture opens")
    try:
        prefs = gate(QwvViewPreferences)
        check_status(lib.qwv_view_preferences(doc, c.byref(prefs)), 0,
                     "preferences")
        require(prefs.print_scaling_none == 1,
                "PrintScaling /None not reported")
    finally:
        lib.qwv_close(doc)

    # Locked text/geometry analysis fails with SECURITY; unlock restores it.
    code, doc = open_fixture(lib, data_dir, "encrypted-rc4.pdf")
    require(code == 0 and doc.value, "rc4 fixture opens")
    try:
        snapshot = c.c_void_p()
        require(lib.qwv_text_snapshot_open(doc, 0, 0, c.byref(snapshot)) == -13
                and not snapshot.value, "locked text snapshot not denied")
        require(lib.qwv_unlock(doc, b"secret") == 0, "rc4 unlock")
        check_status(lib.qwv_text_snapshot_open(doc, 0, 0, c.byref(snapshot)),
                     0, "unlocked text snapshot")
        require(snapshot.value, "unlocked snapshot is empty")
        lib.qwv_text_snapshot_close(snapshot)
    finally:
        lib.qwv_close(doc)

    print("verify_security: ok (ABI 3 security matrix, PRINT fail-closed, "
          "owner override, empty-user and /PrintScaling checks)")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except RuntimeError as error:
        print(f"verify_security: {error}", file=sys.stderr)
        sys.exit(1)
