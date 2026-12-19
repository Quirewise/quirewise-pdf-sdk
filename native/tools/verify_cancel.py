#!/usr/bin/env python3
"""Verify ABI 3 cooperative cancellation and operation lifecycle.

Covers pre-start cancellation, idempotent cancel, state/release results,
cancelled raster (no pixels), handle usability after cancel, successful
operation completion/late-cancel, and pre-cancel priority over denied PRINT
permission. In-progress cancellation at raster checkpoints is covered by the
native C test suite (quirewise_pdf_raster_cancel_test).

Usage:
  verify_cancel.py <quirewise.dll|libquirewise.so> [--data-dir DIR]
"""
import argparse
import ctypes as c
import pathlib
import sys

from qwv_ctypes import (
    ABI_VERSION, PURPOSE_PRINT, PURPOSE_VIEW, QwvRasterReport,
    QwvRasterRequest, bind, check_status, gate, open_fixture, require,
)

ACCEPTED, ALREADY, LATE, UNKNOWN_OP = 0, 1, 2, 3
QUEUED, RUNNING, COMPLETED, CANCELLED, FAILED = 1, 2, 3, 4, 5
DONE, UNKNOWN_ID, BUSY = 0, 1, 2


def state_of(lib, operation):
    state, status = c.c_int(), c.c_int()
    check_status(lib.qwv_operation_state(operation, c.byref(state),
                                         c.byref(status)), 0, "op state")
    return state.value, status.value


def cancel(lib, operation, expected, label):
    check_status(lib.qwv_operation_cancel(operation), expected, label)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("library", type=pathlib.Path)
    parser.add_argument("--data-dir", type=pathlib.Path, default=None)
    args = parser.parse_args()
    lib = bind(args.library)
    require(lib.qwv_abi_version() == ABI_VERSION, "not an ABI 3 library")
    root = pathlib.Path(__file__).resolve().parents[2]
    raster_root = root / "raster" / "tests" / "data" / "pdf"
    view_root = args.data_dir or root / "view" / "tests" / "data" / "pdf"

    code, doc = open_fixture(lib, raster_root,
                             "textlayout/std14-helvetica-16.pdf")
    require(code == 0 and doc.value, "cancel fixture opens")
    try:
        operation = c.c_uint64()
        check_status(lib.qwv_operation_open(c.byref(operation)), 0,
                     "operation open")
        op = operation.value
        require(op != 0, "operation id is zero")
        cancel(lib, op, ACCEPTED, "pre-start cancel")
        cancel(lib, op, ALREADY, "repeated cancel")
        state, status = state_of(lib, op)
        require(state == CANCELLED, f"pre-cancelled state {state}")
        request = gate(QwvRasterRequest, purpose=PURPOSE_VIEW, scale=1.0,
                       max_pixels=0, operation_id=op)
        report = gate(QwvRasterReport)
        check_status(lib.qwv_raster(doc, 0, c.byref(request),
                                    c.byref(report)), -12,
                     "pre-cancelled raster")
        require(not report.pixels and report.bytes == 0,
                "cancelled raster allocated pixels")
        lib.qwv_raster_free(c.byref(report))
        check_status(lib.qwv_operation_release(op), DONE, "release")
        check_status(lib.qwv_operation_release(op), UNKNOWN_ID,
                     "double release")
        released_state, released_status = c.c_int(), c.c_int()
        require(lib.qwv_operation_state(op, c.byref(released_state),
                                        c.byref(released_status)) == UNKNOWN_ID,
                "released operation still known")
        cancel(lib, 0xDEADBEEF, UNKNOWN_OP, "unknown operation cancel")

        # The handle stays usable after cancellation.
        snapshot = c.c_void_p()
        check_status(lib.qwv_text_snapshot_open(doc, 0, 0,
                                                c.byref(snapshot)), 0,
                     "snapshot after cancel")
        require(snapshot.value, "snapshot after cancel is empty")
        lib.qwv_text_snapshot_close(snapshot)

        # A successful operation reaches COMPLETED and rejects late cancel.
        operation = c.c_uint64()
        check_status(lib.qwv_operation_open(c.byref(operation)), 0,
                     "second operation open")
        op = operation.value
        request = gate(QwvRasterRequest, purpose=PURPOSE_VIEW, scale=1.0,
                       max_pixels=0, operation_id=op)
        report = gate(QwvRasterReport)
        check_status(lib.qwv_raster(doc, 0, c.byref(request),
                                    c.byref(report)), 0,
                     "operation raster")
        require(report.pixels and report.bytes > 0,
                "operation raster allocated no pixels")
        lib.qwv_raster_free(c.byref(report))
        state, status = state_of(lib, op)
        require(state == COMPLETED and status == 0,
                f"completed operation state {state}/{status}")
        cancel(lib, op, LATE, "late cancel")
        check_status(lib.qwv_operation_release(op), DONE,
                     "completed release")
    finally:
        lib.qwv_close(doc)

    # Pre-cancel outranks an otherwise-denied PRINT permission.
    code, doc = open_fixture(lib, view_root,
                             "permissions-print-denied.pdf", "user")
    require(code == 0 and doc.value, "denied-print fixture opens")
    try:
        operation = c.c_uint64()
        check_status(lib.qwv_operation_open(c.byref(operation)), 0,
                     "permission operation open")
        op = operation.value
        cancel(lib, op, ACCEPTED, "pre-cancel before denied print")
        request = gate(QwvRasterRequest, purpose=PURPOSE_PRINT, scale=1.0,
                       max_pixels=0, operation_id=op)
        report = gate(QwvRasterReport)
        check_status(lib.qwv_raster(doc, 0, c.byref(request),
                                    c.byref(report)), -12,
                     "pre-cancel priority")
        require(not report.pixels, "pre-cancelled PRINT allocated pixels")
        check_status(lib.qwv_operation_release(op), DONE,
                     "permission operation release")
    finally:
        lib.qwv_close(doc)

    print("verify_cancel: ok (pre-start/idempotent cancel, state/release, "
          "no pixels, handle reuse, completion/late cancel, pre-cancel over "
          "denied PRINT)")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except RuntimeError as error:
        print(f"verify_cancel: {error}", file=sys.stderr)
        sys.exit(1)
