#!/usr/bin/env python3
"""Verify the U07 cancellation / single-operation ABI of libquirewise.

Works against both the new library and the pre-U07 ABI 2 baseline:
  python native/tools/verify_cancel.py <libquirewise.dll|.so> \
      --data-dir raster/tests/data/cancel --pdf-dir raster/tests/data/pdf
  python native/tools/verify_cancel.py <old-lib> --expect-old ...

The checks cover: legacy ABI 2 symbols kept, capability probe, pre-start
cancel, in-progress cancel from another thread, repeated cancel, late cancel,
operation release, next-page reuse, pixel budget/truncation composition,
locked-document status and old-library fallback. ASCII-only output.
"""
import argparse
import ctypes
import os
import sys
import threading
import time

LEGACY_SYMBOLS = [
    "qwv_abi_version", "qwv_open_file", "qwv_open_file_with_repair",
    "qwv_repair_count", "qwv_document_bytes", "qwv_unlock", "qwv_lock_state",
    "qwv_page_count", "qwv_page_info", "qwv_raster_page", "qwv_free_pixels",
    "qwv_close", "qwv_outline", "qwv_outline_free", "qwv_page_text",
    "qwv_page_text_free",
]
CANCEL_SYMBOLS = [
    "qwv_cancel_capabilities", "qwv_operation_open", "qwv_operation_cancel",
    "qwv_operation_state", "qwv_operation_release",
    "qwv_raster_page_cancellable",
]
STATE_QUEUED, STATE_RUNNING, STATE_COMPLETED = 1, 2, 3
STATE_CANCELLED, STATE_FAILED = 4, 5
CANCEL_ACCEPTED, CANCEL_ALREADY, CANCEL_LATE, CANCEL_UNKNOWN = 0, 1, 2, 3
ERR_OK, ERR_ARG, ERR_LIMIT, ERR_CANCEL, ERR_SECURITY = 0, -1, -11, -12, -13


class Checker:
    def __init__(self):
        self.checks = 0
        self.failures = 0

    def check(self, condition, message):
        self.checks += 1
        if not condition:
            self.failures += 1
            print("FAIL: " + message)


class Lib:
    def __init__(self, path):
        self.path = path
        self.cdll = ctypes.CDLL(path)
        self.names = set()
        for name in LEGACY_SYMBOLS + CANCEL_SYMBOLS:
            try:
                getattr(self.cdll, name)
                self.names.add(name)
            except AttributeError:
                pass
        self.cdll.qwv_abi_version.restype = ctypes.c_int
        self.cdll.qwv_open_file.argtypes = [
            ctypes.c_char_p, ctypes.c_char_p, ctypes.POINTER(ctypes.c_void_p)]
        self.cdll.qwv_open_file.restype = ctypes.c_int
        self.cdll.qwv_close.argtypes = [ctypes.c_void_p]
        self.cdll.qwv_free_pixels.argtypes = [ctypes.c_void_p]
        self.cdll.qwv_page_count.argtypes = [
            ctypes.c_void_p, ctypes.POINTER(ctypes.c_size_t)]
        self.cdll.qwv_page_count.restype = ctypes.c_int
        self.cdll.qwv_raster_page.argtypes = [
            ctypes.c_void_p, ctypes.c_size_t, ctypes.c_double, ctypes.c_size_t,
            ctypes.POINTER(ctypes.POINTER(ctypes.c_ubyte)),
            ctypes.POINTER(ctypes.c_int), ctypes.POINTER(ctypes.c_int),
            ctypes.POINTER(ctypes.c_size_t), ctypes.POINTER(ctypes.c_size_t)]
        self.cdll.qwv_raster_page.restype = ctypes.c_int
        if "qwv_cancel_capabilities" in self.names:
            self.cdll.qwv_cancel_capabilities.restype = ctypes.c_uint
            self.cdll.qwv_operation_open.argtypes = [
                ctypes.POINTER(ctypes.c_ulonglong)]
            self.cdll.qwv_operation_open.restype = ctypes.c_int
            self.cdll.qwv_operation_cancel.argtypes = [ctypes.c_ulonglong]
            self.cdll.qwv_operation_cancel.restype = ctypes.c_int
            self.cdll.qwv_operation_state.argtypes = [
                ctypes.c_ulonglong, ctypes.POINTER(ctypes.c_int),
                ctypes.POINTER(ctypes.c_int)]
            self.cdll.qwv_operation_state.restype = ctypes.c_int
            self.cdll.qwv_operation_release.argtypes = [ctypes.c_ulonglong]
            self.cdll.qwv_operation_release.restype = ctypes.c_int
            self.cdll.qwv_raster_page_cancellable.argtypes = [
                ctypes.c_void_p, ctypes.c_size_t, ctypes.c_double,
                ctypes.c_size_t, ctypes.c_int, ctypes.c_ulonglong,
                ctypes.POINTER(ctypes.POINTER(ctypes.c_ubyte)),
                ctypes.POINTER(ctypes.c_int), ctypes.POINTER(ctypes.c_int),
                ctypes.POINTER(ctypes.c_size_t),
                ctypes.POINTER(ctypes.c_size_t)]
            self.cdll.qwv_raster_page_cancellable.restype = ctypes.c_int
        self._states = _SharedState(self)

    def supports_cancel(self):
        return all(name in self.names for name in CANCEL_SYMBOLS)

    def open(self, path):
        doc = ctypes.c_void_p()
        rc = self.cdll.qwv_open_file(path.encode("utf-8"), None,
                                     ctypes.byref(doc))
        if rc != 0:
            raise RuntimeError("open failed %s rc=%d" % (path, rc))
        return doc

    def close(self, doc):
        self.cdll.qwv_close(doc)

    def raster(self, doc, page, scale, max_pixels, allow_truncated, op_id):
        pixels = ctypes.POINTER(ctypes.c_ubyte)()
        width = ctypes.c_int()
        height = ctypes.c_int()
        nbytes = ctypes.c_size_t()
        skipped = ctypes.c_size_t()
        if op_id is None:
            rc = self.cdll.qwv_raster_page(
                doc, page, scale, max_pixels, ctypes.byref(pixels),
                ctypes.byref(width), ctypes.byref(height),
                ctypes.byref(nbytes), ctypes.byref(skipped))
        else:
            rc = self.cdll.qwv_raster_page_cancellable(
                doc, page, scale, max_pixels, allow_truncated, op_id,
                ctypes.byref(pixels), ctypes.byref(width),
                ctypes.byref(height), ctypes.byref(nbytes),
                ctypes.byref(skipped))
        has_pixels = bool(ctypes.cast(pixels, ctypes.c_void_p).value)
        result = dict(rc=rc, width=width.value, height=height.value,
                      bytes=nbytes.value, skipped=skipped.value,
                      has_pixels=has_pixels)
        if has_pixels:
            self.cdll.qwv_free_pixels(pixels)
        return result


class _SharedState:
    def __init__(self, lib):
        self.lib = lib
        self.rc = None
        self.result = None
        self.cancel_at = 0.0
        self.returned_at = 0.0


def wait_running(lib, op_id, timeout_s=5.0):
    deadline = time.perf_counter() + timeout_s
    while time.perf_counter() < deadline:
        state = ctypes.c_int()
        if lib.cdll.qwv_operation_state(op_id, ctypes.byref(state), None) == 0:
            if state.value == STATE_RUNNING:
                return True
        time.sleep(0.001)
    return False


def worker(lib, shared, doc, page, scale, max_pixels, op_id):
    shared.rc = lib.raster(doc, page, scale, max_pixels, 0, op_id)
    shared.returned_at = time.perf_counter()


def test_new_lib(check, lib, data_dir, pdf_dir):
    check.check(lib.cdll.qwv_abi_version() == 2, "qwv_abi_version stays 2")
    for name in LEGACY_SYMBOLS:
        check.check(name in lib.names, "legacy ABI 2 symbol kept: " + name)
    check.check(lib.supports_cancel(), "cancel symbols present")
    caps = lib.cdll.qwv_cancel_capabilities()
    check.check(caps == 15, "qwv_cancel_capabilities == 15 (got %d)" % caps)

    scan = os.path.join(data_dir, "scan-large.pdf")
    vector = os.path.join(data_dir, "vector-heavy.pdf")
    locked = os.path.join(pdf_dir, "encrypted-rc4.pdf")

    # --- pre-start cancel, repeated cancel, release and unknown op ---------
    doc = lib.open(scan)
    try:
        op = ctypes.c_ulonglong()
        check.check(lib.cdll.qwv_operation_open(ctypes.byref(op)) == 0
                    and op.value != 0, "operation_open allocates an id")
        state = ctypes.c_int()
        status = ctypes.c_int()
        check.check(lib.cdll.qwv_operation_state(op.value, ctypes.byref(state),
                                                 ctypes.byref(status)) == 0
                    and state.value == STATE_QUEUED, "new op is queued")
        check.check(lib.cdll.qwv_operation_cancel(op.value) ==
                    CANCEL_ACCEPTED, "queued cancel accepted")
        check.check(lib.cdll.qwv_operation_cancel(op.value) ==
                    CANCEL_ALREADY, "queued repeated cancel is idempotent")
        check.check(lib.cdll.qwv_operation_state(op.value, ctypes.byref(state),
                                                 ctypes.byref(status)) == 0
                    and state.value == STATE_CANCELLED
                    and status.value == ERR_CANCEL,
                    "queued cancel state/status CANCELLED/-12")
        result = lib.raster(doc, 0, 2.0, 0, 0, op.value)
        check.check(result["rc"] == ERR_CANCEL,
                    "pre-cancelled call returns -12")
        check.check(not result["has_pixels"] and result["bytes"] == 0,
                    "pre-cancelled call allocates no pixels")
        check.check(lib.cdll.qwv_operation_cancel(op.value) ==
                    CANCEL_ALREADY, "repeated cancel after call is idempotent")
        check.check(lib.cdll.qwv_operation_release(op.value) == 0,
                    "pre-cancelled op releases")
        check.check(lib.cdll.qwv_operation_cancel(op.value) == CANCEL_UNKNOWN,
                    "cancel after release is unknown")
        check.check(lib.cdll.qwv_operation_state(op.value, ctypes.byref(state),
                                                 None) == 1,
                    "state after release is unknown")

        # --- budget / truncation composition --------------------------------
        op = ctypes.c_ulonglong()
        lib.cdll.qwv_operation_open(ctypes.byref(op))
        lib.cdll.qwv_operation_cancel(op.value)
        result = lib.raster(doc, 0, 2.0, 1000, 0, op.value)
        check.check(result["rc"] == ERR_CANCEL,
                    "pre-cancel wins over the pixel budget")
        lib.cdll.qwv_operation_release(op.value)
        op = ctypes.c_ulonglong()
        lib.cdll.qwv_operation_open(ctypes.byref(op))
        result = lib.raster(doc, 0, 2.0, 1000, 0, op.value)
        check.check(result["rc"] == ERR_LIMIT,
                    "over-budget call returns -11")
        check.check(not result["has_pixels"], "over-budget allocates no pixels")
        lib.cdll.qwv_operation_state(op.value, ctypes.byref(state),
                                     ctypes.byref(status))
        check.check(state.value == STATE_FAILED and status.value == ERR_LIMIT,
                    "limit marks operation FAILED/-11")
        lib.cdll.qwv_operation_release(op.value)
        op = ctypes.c_ulonglong()
        lib.cdll.qwv_operation_open(ctypes.byref(op))
        result = lib.raster(doc, 0, 2.0, 2000, 1, op.value)
        check.check(result["rc"] == ERR_OK and result["has_pixels"]
                    and result["width"] * result["height"] <= 2000,
                    "allow_truncated stays within budget")
        lib.cdll.qwv_operation_release(op.value)
        op = ctypes.c_ulonglong()
        lib.cdll.qwv_operation_open(ctypes.byref(op))
        lib.cdll.qwv_operation_cancel(op.value)
        result = lib.raster(doc, 0, 2.0, 2000, 1, op.value)
        check.check(result["rc"] == ERR_CANCEL and not result["has_pixels"],
                    "pre-cancel wins over allow_truncated")
        lib.cdll.qwv_operation_release(op.value)

        # --- completed -> late cancel; result stays valid --------------------
        op = ctypes.c_ulonglong()
        lib.cdll.qwv_operation_open(ctypes.byref(op))
        result = lib.raster(doc, 1, 1.0, 0, 0, op.value)
        check.check(result["rc"] == ERR_OK and result["width"] == 600
                    and result["height"] == 800 and result["bytes"] == 600 * 800 * 4,
                    "completed page render returns pixels")
        check.check(lib.cdll.qwv_operation_cancel(op.value) == CANCEL_LATE,
                    "cancel after completion is too late")
        check.check(lib.cdll.qwv_operation_cancel(op.value) == CANCEL_LATE,
                    "repeated late cancel is still too late")
        lib.cdll.qwv_operation_state(op.value, ctypes.byref(state),
                                     ctypes.byref(status))
        check.check(state.value == STATE_COMPLETED and status.value == 0,
                    "completed state preserved")
        check.check(lib.cdll.qwv_operation_release(op.value) == 0,
                    "completed op releases")
    finally:
        lib.close(doc)

    # --- in-progress cancel from another thread ------------------------------
    for name, page, scale, delay, bound in [
        ("scan-large.pdf", 0, 4.0, 0.02, 1.5),
        ("vector-heavy.pdf", 0, 2.0, 0.02, 1.0),
    ]:
        path = os.path.join(data_dir, name)
        doc = lib.open(path)
        try:
            op = ctypes.c_ulonglong()
            lib.cdll.qwv_operation_open(ctypes.byref(op))
            shared = _SharedState(lib)
            thread = threading.Thread(
                target=worker,
                args=(lib, shared, doc, page, scale, 40000000, op.value),
                daemon=True)
            thread.start()
            check.check(wait_running(lib, op.value), "%s reaches RUNNING" % name)
            time.sleep(delay)
            state = ctypes.c_int()
            lib.cdll.qwv_operation_state(op.value, ctypes.byref(state), None)
            check.check(state.value == STATE_RUNNING,
                        "%s still running when cancel is requested" % name)
            shared.cancel_at = time.perf_counter()
            cancel_rc = lib.cdll.qwv_operation_cancel(op.value)
            thread.join(timeout=15.0)
            latency_ms = (shared.returned_at - shared.cancel_at) * 1000.0
            check.check(cancel_rc in (CANCEL_ACCEPTED, CANCEL_ALREADY),
                        "%s in-progress cancel accepted" % name)
            check.check(shared.rc["rc"] == ERR_CANCEL,
                        "%s in-progress call returns -12" % name)
            check.check(not shared.rc["has_pixels"] and shared.rc["bytes"] == 0,
                        "%s cancelled call allocates no pixels" % name)
            check.check(latency_ms <= bound * 1000.0,
                        "%s cancel latency %.2f ms exceeds %.1f s"
                        % (name, latency_ms, bound))
            lib.cdll.qwv_operation_state(op.value, ctypes.byref(state),
                                         ctypes.byref(ctypes.c_int()))
            check.check(state.value == STATE_CANCELLED,
                        "%s state is CANCELLED" % name)
            check.check(lib.cdll.qwv_operation_cancel(op.value) ==
                        CANCEL_ALREADY, "%s repeated cancel is idempotent" % name)
            check.check(lib.cdll.qwv_operation_release(op.value) == 0,
                        "%s cancelled op releases" % name)
            print("cancel-case %-16s latency_ms=%.2f" % (name, latency_ms))
            # next page works on the same handle
            next_op = ctypes.c_ulonglong()
            lib.cdll.qwv_operation_open(ctypes.byref(next_op))
            result = lib.raster(doc, 1, 1.0, 0, 0, next_op.value)
            check.check(result["rc"] == ERR_OK and result["width"] == 600
                        and result["height"] == 800,
                        "%s next page renders after cancel" % name)
            lib.cdll.qwv_operation_release(next_op.value)
        finally:
            lib.close(doc)

    # --- locked document: page keeps -13; pre-cancel still wins --------------
    doc = lib.open(locked)
    try:
        op = ctypes.c_ulonglong()
        lib.cdll.qwv_operation_open(ctypes.byref(op))
        state = ctypes.c_int()
        status = ctypes.c_int()
        result = lib.raster(doc, 0, 1.0, 0, 0, op.value)
        check.check(result["rc"] == ERR_SECURITY,
                    "locked doc returns -13 through the op entry")
        lib.cdll.qwv_operation_state(op.value, ctypes.byref(state),
                                     ctypes.byref(status))
        check.check(state.value == STATE_FAILED and status.value == ERR_SECURITY,
                    "locked op marks FAILED/-13")
        lib.cdll.qwv_operation_release(op.value)
        op = ctypes.c_ulonglong()
        lib.cdll.qwv_operation_open(ctypes.byref(op))
        lib.cdll.qwv_operation_cancel(op.value)
        result = lib.raster(doc, 0, 1.0, 0, 0, op.value)
        check.check(result["rc"] == ERR_CANCEL,
                    "pre-cancel observed before the lock check")
        lib.cdll.qwv_operation_release(op.value)
        result = lib.raster(doc, 0, 1.0, 0, 0, None)
        check.check(result["rc"] == ERR_SECURITY,
                    "legacy qwv_raster_page still returns -13 when locked")
    finally:
        lib.close(doc)
    print("ok: new library cancellation ABI verified")
    return check


def test_old_lib(check, lib, data_dir):
    check.check(lib.cdll.qwv_abi_version() == 2, "old qwv_abi_version is 2")
    for name in LEGACY_SYMBOLS:
        check.check(name in lib.names, "old library has " + name)
    for name in CANCEL_SYMBOLS:
        check.check(name not in lib.names,
                    "old library lacks " + name + " (fallback required)")
    check.check(not lib.supports_cancel(), "old library reports no cancel")
    doc = lib.open(os.path.join(data_dir, "scan-large.pdf"))
    try:
        result = lib.raster(doc, 1, 1.0, 0, 0, None)
        check.check(result["rc"] == ERR_OK and result["width"] == 600
                    and result["height"] == 800,
                    "old library still renders small page")
    finally:
        lib.close(doc)
    print("ok: old library verified (no cancel symbols; legacy raster path works)")
    return check


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("library")
    parser.add_argument("--data-dir", default="raster/tests/data/cancel")
    parser.add_argument("--pdf-dir", default="raster/tests/data/pdf")
    parser.add_argument("--expect-old", action="store_true")
    opts = parser.parse_args()

    lib = Lib(opts.library)
    check = Checker()
    if opts.expect_old:
        test_old_lib(check, lib, opts.data_dir)
    else:
        test_new_lib(check, lib, opts.data_dir, opts.pdf_dir)
    print("verify_cancel: checks=%d failures=%d" % (check.checks,
                                                    check.failures))
    return 0 if check.failures == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
