#!/usr/bin/env python3
"""Clone the pinned Quirewise sources for the native build.

Reads native/sources.lock.json and fetches each repo at its exact commit.
Used by CI; also handy locally. ASCII-only messages (Windows PowerShell 5.1 safe).
"""
import argparse
import json
import os
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
LOCK = os.path.join(ROOT, "native", "sources.lock.json")
DST = os.path.join(ROOT, ".native", "src")


def run(args):
    subprocess.check_call(args, stdout=subprocess.DEVNULL)


def _head_sha(path):
    try:
        out = subprocess.check_output(
            ["git", "-C", path, "rev-parse", "HEAD"], stderr=subprocess.DEVNULL
        )
        return out.decode().strip()
    except (subprocess.CalledProcessError, OSError):
        return None





def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--lock", default=LOCK)
    parser.add_argument("--dst", default=DST)
    opts = parser.parse_args()
    with open(opts.lock, "r", encoding="utf-8") as fh:
        lock = json.load(fh)
    os.makedirs(opts.dst, exist_ok=True)
    for repo in lock["repos"]:
        name = repo["name"]
        sha = repo["commit"]
        path = os.path.join(opts.dst, name)
        if os.path.isdir(path):
            if _head_sha(path) == sha:
                print("skip  " + name)
                continue
            # The clone is shallow and may not contain the pinned commit;
            # re-cloning is cheaper and more predictable than fixing it up.
            print("repin " + name + " -> " + sha[:12])
            shutil.rmtree(path)
        print("fetch " + name + " @" + sha[:12])
        url = "https://github.com/Quirewise/" + name + ".git"
        run(["git", "init", "-q", path])
        run(["git", "-C", path, "remote", "add", "origin", url])
        run(["git", "-C", path, "fetch", "--depth", "1", "origin", sha])
        run(["git", "-C", path, "checkout", "-q", "FETCH_HEAD"])
        actual = _head_sha(path)
        if actual != sha:
            print("checkout mismatch for %s: expected %s, found %s" %
                  (name, sha, actual or "no git HEAD"))
            return 2
    print("ok: " + opts.dst)


if __name__ == "__main__":
    sys.exit(main())
