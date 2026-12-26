"""Build the redistributable notices and check the native payload."""
from pathlib import Path
import hashlib
import json
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]


def check(condition, message):
    if not condition:
        raise SystemExit(message)


def main(library, sources):
    image = library.read_bytes()
    pdf = sources / "quirewise-pdf"
    asset_dir = pdf / "assets"
    fonts = (asset_dir / "NOTICE-fonts.txt").read_text(encoding="utf-8")
    for name in ("font.ttf", "cjk.ttf"):
        data = (asset_dir / name).read_bytes()
        check(data and data in image, f"Missing embedded font: {name}")
        check(hashlib.sha256(data).hexdigest() in fonts, f"Review font notice: {name}")
    profile = asset_dir / "sRGB.icc"
    if profile.exists():
        check(profile.read_bytes() not in image, "Writer ICC profile in reader library")
    check(b"Hewlett-Packard Company" not in image, "Review embedded ICC data")
    lock = json.loads((ROOT / "native/sources.lock.json").read_text(encoding="utf-8"))
    notices = [
        "Quirewise PDF SDK " + (ROOT / "VERSION").read_text().strip(),
        (ROOT / "NOTICE").read_text(encoding="utf-8"),
        (ROOT / "LICENSE").read_text(encoding="utf-8"),
        (ROOT / "native/NOTICE").read_text(encoding="utf-8"),
        (ROOT / "native/LICENSES/MIT.txt").read_text(encoding="utf-8"),
        "Pinned Apache-2.0 dependencies with earlier MIT notices:",
    ]
    mit = (ROOT / "LICENSES/MIT.txt").read_text(encoding="utf-8").strip()
    apache = (ROOT / "LICENSE").read_text(encoding="utf-8").strip()
    check(hashlib.sha256((apache + "\n").encode()).hexdigest() ==
          "cfc7749b96f63bd31c3c42b5c471bf756814053e847c10f3eb003417bc523d30",
          "Review Apache license text")
    for dep in lock["repos"]:
        path = sources / dep["name"]
        head = subprocess.check_output(
            ["git", "-C", str(path), "rev-parse", "HEAD"], text=True
        ).strip()
        check(head == dep["commit"], f"Source mismatch: {path.name}")
        check((path / "LICENSE").read_text(encoding="utf-8").strip() == apache,
              f"Review license: {path.name}")
        check((path / "LICENSES/MIT.txt").read_text(encoding="utf-8").strip() == mit,
              f"Review historical attribution: {path.name}")
        notices.append(f"{path.name} @ {head}")
    notices.extend([mit, fonts, (asset_dir / "OFL.txt").read_text(encoding="utf-8")])
    output = library.parent / "NOTICES.txt"
    output.write_bytes(("\n\n".join(n.strip() for n in notices) + "\n").encode("utf-8"))
    print(f"Verified {library.name} and wrote {output.name}")


if __name__ == "__main__":
    main(Path(sys.argv[1]), Path(sys.argv[2]) if len(sys.argv) > 2 else ROOT / ".native/src")
