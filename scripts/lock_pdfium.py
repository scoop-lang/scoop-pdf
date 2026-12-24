"""Pin a complete, validated static SDK set assembled by scoop-ui-support."""

import argparse
import json
from pathlib import Path
import re
import tempfile
import tomllib

from prepare_pdfium import LOCK, digest, unpack


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    parser.add_argument(
        "--release", help="Published tag. Omit to pin local archives only."
    )
    parser.add_argument("--output", type=Path, default=LOCK)
    args = parser.parse_args()
    if args.release and not re.fullmatch(r"v\d+\.\d+\.\d+", args.release):
        parser.error("Expected a vX.Y.Z release")
    reader = LOCK.parent.parent / "src/scoop.pdf.reader/Cone.toml"
    targets = tomllib.loads(reader.read_text("utf-8"))["cone"]["supported-targets"]
    lock = {
        "release": args.release,
        "revision": "2be387ab2df44893ceeafda0a692c20c48bad941",
        "version": "162.0.8230.0",
        "sha256": {},
    }
    with tempfile.TemporaryDirectory() as tmp:
        for target in targets:
            archive = args.directory / f"pdfium-{target}.tar.xz"
            unpack(archive, Path(tmp) / target, target, lock)
            lock["sha256"][target] = digest(archive)
    args.output.write_text(json.dumps(lock, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
