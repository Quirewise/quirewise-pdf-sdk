#!/usr/bin/env python3
"""Configure, build and collect the Quirewise native library.

Single source of truth for the native build: CI calls it, and it works locally.
Paths come from native/sources.lock.json (pinned commits, cloned by
native/tools/clone_quirewise.py).

ASCII-only output so Windows PowerShell 5.1 never mangles it.
"""
import argparse
import json
import os
import platform
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SRC = os.path.join(ROOT, ".native", "src")
BUILD = os.path.join(ROOT, ".native", "build")
DIST = os.path.join(ROOT, "dist")

# CMake variables required by the pdf-raster superbuild.
SOURCE_VARS = {
    "QUIREWISE_TYPES_SOURCE_DIR": "quirewise-types",
    "QUIREWISE_CORE_SOURCE_DIR": "quirewise-core",
    "QUIREWISE_CRYPTO_SOURCE_DIR": "quirewise-crypto",
    "QUIREWISE_DEFLATE_SOURCE_DIR": "quirewise-deflate",
    "QUIREWISE_PNG_SOURCE_DIR": "quirewise-png",
    "QUIREWISE_JPEG_SOURCE_DIR": "quirewise-jpeg",
    "QUIREWISE_JP2_SOURCE_DIR": "quirewise-jp2",
    "QUIREWISE_JBIG2_SOURCE_DIR": "quirewise-jbig2",
    "QUIREWISE_CCITT_SOURCE_DIR": "quirewise-ccitt",
    "QUIREWISE_PDF_SOURCE_DIR": "quirewise-pdf",
    # view/render/raster come from quirewise-pdf-sdk; native/CMakeLists.txt
    # uses the current SDK checkout directly.
}


def run(args):
    print("+ " + " ".join(args))
    subprocess.check_call(args)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--build-dir", default=BUILD)
    parser.add_argument("--target", default="quirewise_view")
    parser.add_argument("--generator", default="Ninja")
    parser.add_argument("--build-type", default="Release")
    parser.add_argument("--no-clean", action="store_true")
    opts = parser.parse_args()

    with open(os.path.join(ROOT, "native", "sources.lock.json"), encoding="utf-8") as fh:
        lock = json.load(fh)
    missing = [r["name"] for r in lock["repos"] if not os.path.isdir(os.path.join(SRC, r["name"]))]
    if missing:
        print("missing sources: " + ", ".join(missing))
        print("run: python native/tools/clone_quirewise.py")
        return 2

    if os.path.isdir(opts.build_dir) and not opts.no_clean:
        shutil.rmtree(opts.build_dir)

    is_windows = platform.system() == "Windows"
    configure = [
        "cmake",
        "-S", os.path.join(ROOT, "native"),
        "-B", opts.build_dir,
        "-G", opts.generator,
        "-DCMAKE_BUILD_TYPE=" + opts.build_type,
        "-DQUIREWISE_SRC_DIR=" + SRC,
        "-DBUILD_TESTING=OFF",
    ]
    # quirewise-core calls __builtin_return_address(), which MSVC cannot link.
    # clang-cl keeps the MSVC ABI (headers/linker) and provides the builtin.
    if is_windows:
        configure.append("-DCMAKE_C_COMPILER=clang-cl")
    for var, repo in SOURCE_VARS.items():
        configure.append("-D%s=%s" % (var, os.path.join(SRC, repo)))
    run(configure)
    run(["cmake", "--build", opts.build_dir, "--target", opts.target, "--parallel"])

    pattern = "quirewise*.dll" if is_windows else "libquirewise*.so*"
    found = []
    for base, _dirs, files in os.walk(opts.build_dir):
        for name in files:
            if is_windows and name.endswith(".dll") and name.startswith("quirewise"):
                found.append(os.path.join(base, name))
            if (not is_windows) and name.startswith("libquirewise") and ".so" in name:
                found.append(os.path.join(base, name))
    if not found:
        print("no native library found under " + opts.build_dir)
        return 3

    os.makedirs(DIST, exist_ok=True)
    out_name = "quirewise.dll" if is_windows else "libquirewise.so"
    target_path = os.path.join(DIST, out_name)
    shutil.copyfile(found[0], target_path)
    print("artifact: " + target_path + " (" + str(os.path.getsize(target_path)) + " bytes)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
