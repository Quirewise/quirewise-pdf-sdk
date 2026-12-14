#!/usr/bin/env python3
"""Clone the pinned Quirewise sources for the native build.

Reads native/sources.lock.json and fetches each repo at its exact commit.
Used by CI; also handy locally. ASCII-only messages (Windows PowerShell 5.1 safe).
"""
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
    with open(LOCK, "r", encoding="utf-8") as fh:
        lock = json.load(fh)
    os.makedirs(DST, exist_ok=True)
    for repo in lock["repos"]:
        name = repo["name"]
        sha = repo["commit"]
        path = os.path.join(DST, name)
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
    print("ok: " + DST)


if __name__ == "__main__":
    sys.exit(main())
