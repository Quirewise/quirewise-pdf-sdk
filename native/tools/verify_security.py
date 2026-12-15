"""Verify the additive ABI 2 security query through the quirewise_view shim.

Uses the synthetic permission fixtures in view/tests/data/pdf, so it runs on
Windows x64 and Linux x64 with only the built dynamic library and Python.
"""
import argparse
import ctypes as c
from pathlib import Path


ENCRYPTION_NONE = 1
ENCRYPTION_ENCRYPTED = 2
LOCK_UNLOCKED = 0
LOCK_LOCKED = 1
LOCK_WRONG = 2
PRINT_UNKNOWN = 0
PRINT_ALLOWED = 1
PRINT_REDUCED = 2
PRINT_DENIED = 3
SESSION_NONE = 1
SESSION_USER = 2
SESSION_OWNER = 3
INVALID_ARGUMENT = -1
SECURITY = -13


class SecurityInfo(c.Structure):
    _fields_ = (
        ("struct_size", c.c_size_t),
        ("encryption", c.c_int),
        ("lock_state", c.c_int),
        ("print_permission", c.c_int),
        ("session", c.c_int),
    )


def require(condition, message):
    if not condition:
        raise RuntimeError(message)


def bind(path):
    lib = c.CDLL(str(path.resolve(strict=True)))
    ptr, number, size = c.c_void_p, c.c_int, c.c_size_t

    def api(name, result, *args):
        function = getattr(lib, "qwv_" + name)
        function.argtypes = args
        function.restype = result
        return function

    require(api("abi_version", number)() == 2, "unexpected native ABI")
    api("open_file", number, c.c_char_p, c.c_char_p, c.POINTER(ptr))
    api("unlock", number, ptr, c.c_char_p)
    api("close", None, ptr)
    api("security_info", number, ptr, c.POINTER(SecurityInfo))
    return lib


def security(lib, doc):
    info = SecurityInfo()
    info.struct_size = c.sizeof(SecurityInfo)
    code = lib.qwv_security_info(doc, c.byref(info))
    require(code == 0, f"qwv_security_info failed ({code})")
    return (info.encryption, info.lock_state, info.print_permission,
            info.session)


def open_doc(lib, path, password=None):
    doc = c.c_void_p()
    raw = password.encode("utf-8") if password is not None else None
    code = lib.qwv_open_file(str(path).encode("utf-8"), raw, c.byref(doc))
    require(code == 0 and doc.value, f"open {path.name} failed ({code})")
    return doc


def check(lib, fixtures, name, password, expected):
    doc = open_doc(lib, fixtures / name, password)
    try:
        actual = security(lib, doc)
        require(actual == expected,
                f"{name} password={password!r}: {actual} != {expected}")
    finally:
        lib.qwv_close(doc)


def verify(path, fixtures):
    lib = bind(path)
    unencrypted = (ENCRYPTION_NONE, LOCK_UNLOCKED, PRINT_ALLOWED, SESSION_NONE)
    locked = (ENCRYPTION_ENCRYPTED, LOCK_LOCKED, PRINT_UNKNOWN, SESSION_NONE)
    wrong = (ENCRYPTION_ENCRYPTED, LOCK_WRONG, PRINT_UNKNOWN, SESSION_NONE)
    user_denied = (ENCRYPTION_ENCRYPTED, LOCK_UNLOCKED, PRINT_DENIED,
                   SESSION_USER)
    owner_denied = (ENCRYPTION_ENCRYPTED, LOCK_UNLOCKED, PRINT_ALLOWED,
                    SESSION_OWNER)
    user_reduced = (ENCRYPTION_ENCRYPTED, LOCK_UNLOCKED, PRINT_REDUCED,
                    SESSION_USER)
    user_allowed = (ENCRYPTION_ENCRYPTED, LOCK_UNLOCKED, PRINT_ALLOWED,
                    SESSION_USER)

    check(lib, fixtures, "print-scaling-none.pdf", None, unencrypted)
    check(lib, fixtures, "permissions-empty-user.pdf", None, user_allowed)
    check(lib, fixtures, "permissions-print-allowed.pdf", None, locked)
    check(lib, fixtures, "permissions-print-allowed.pdf", "user", user_allowed)
    check(lib, fixtures, "permissions-print-allowed.pdf", "owner",
          (ENCRYPTION_ENCRYPTED, LOCK_UNLOCKED, PRINT_ALLOWED, SESSION_OWNER))
    check(lib, fixtures, "permissions-print-denied.pdf", None, locked)
    check(lib, fixtures, "permissions-print-denied.pdf", "user", user_denied)
    check(lib, fixtures, "permissions-print-denied.pdf", "owner", owner_denied)
    check(lib, fixtures, "permissions-print-reduced.pdf", "user", user_reduced)
    check(lib, fixtures, "permissions-print-reduced.pdf", "owner",
          owner_denied)
    check(lib, fixtures, "permissions-print-denied-scaling-none.pdf", "user",
          user_denied)

    # Wrong password, then owner unlock on the same handle: the encryption
    # fact must stay ENCRYPTED and the permission must follow the session.
    doc = open_doc(lib, fixtures / "permissions-print-denied.pdf")
    try:
        require(lib.qwv_unlock(doc, b"wrong") == SECURITY,
                "wrong password was not rejected")
        require(security(lib, doc) == wrong,
                "wrong-password state is not conservative")
        require(lib.qwv_unlock(doc, b"owner") == 0,
                "owner password was rejected")
        require(security(lib, doc) == owner_denied,
                "owner permission was not reported after unlock")
    finally:
        lib.qwv_close(doc)

    # Empty password is only a user-password attempt.
    doc = open_doc(lib, fixtures / "permissions-print-allowed.pdf")
    try:
        require(lib.qwv_unlock(doc, b"") == SECURITY,
                "empty password accepted for a non-empty user password")
        require(security(lib, doc) == wrong,
                "empty-password rejection is not conservative")
    finally:
        lib.qwv_close(doc)

    # unlock() is idempotent once unlocked; it does not silently upgrade the
    # session to owner.  A new open is required for owner permission.
    doc = open_doc(lib, fixtures / "permissions-print-denied.pdf", "user")
    try:
        require(lib.qwv_unlock(doc, b"owner") == 0,
                "unlock on an already open handle failed")
        require(security(lib, doc) == user_denied,
                "idempotent unlock changed the session identity")
    finally:
        lib.qwv_close(doc)

    # A short struct is rejected and must not be read past its size.
    doc = open_doc(lib, fixtures / "print-scaling-none.pdf")
    try:
        short = SecurityInfo()
        short.struct_size = c.sizeof(SecurityInfo) - 1
        require(lib.qwv_security_info(doc, c.byref(short)) == INVALID_ARGUMENT,
                "short security struct was accepted")
    finally:
        lib.qwv_close(doc)

    print("verify_security: ok (ABI 2, qwv_security_info)")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("candidate", type=Path)
    parser.add_argument("--fixtures", type=Path, default=(
        Path(__file__).resolve().parents[2] / "view" / "tests" / "data" / "pdf"))
    args = parser.parse_args()
    verify(args.candidate, args.fixtures)


if __name__ == "__main__":
    main()
