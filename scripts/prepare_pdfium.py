#!/usr/bin/env python3
"""Fetch a pinned scoop-ui-support SDK. Requires Python 3.10+ and curl for online mode."""

import argparse
import hashlib
import json
from pathlib import Path, PurePosixPath
import shutil
import subprocess
import tarfile
import tempfile


LOCK = Path(__file__).with_name("pdfium.lock.json")
RELEASES = "https://github.com/scoop-lang/scoop-ui-support/releases/download"


def digest(path):
    hasher = hashlib.sha256()
    with path.open("rb") as src:
        for chunk in iter(lambda: src.read(1024 * 1024), b""):
            hasher.update(chunk)
    return hasher.hexdigest()


def obtain(archive, sha, url, offline):
    if archive.is_file() and digest(archive) == sha:
        return
    if offline:
        raise ValueError(f"Missing or corrupt offline archive: {archive}")
    archive.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=archive.parent) as name:
        payload = Path(name) / "download"
        subprocess.run(
            ["curl", "-fsSL", "--retry", "4", "-o", str(payload), url], check=True
        )
        if digest(payload) != sha:
            raise ValueError(f"Incorrect SHA-256 for {url}")
        payload.replace(archive)


def unpack(archive, output, target, lock):
    """Unpack in isolation. Never traverse links or trust a path from the archive."""
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output.parent) as name:
        staged = Path(name) / "package"
        with tarfile.open(archive, "r:xz") as bundle:
            for item in bundle:
                path = PurePosixPath(item.name)
                if (path.is_absolute() or ".." in path.parts or ":" in item.name or
                        "\\" in item.name or not (item.isfile() or item.isdir())):
                    raise ValueError(f"Unexpected PDFium entry: {item.name}")
                if item.isdir():
                    continue
                dest = staged.joinpath(*path.parts)
                dest.parent.mkdir(exist_ok=True, parents=True)
                with bundle.extractfile(item) as source, dest.open("xb") as out:
                    shutil.copyfileobj(source, out)
                dest.chmod(0o755 if item.mode & 0o111 else 0o644)
        info = json.loads((staged / "support.json").read_text("utf-8"))
        if "windows" in target:
            library = "bin/pdfium.dll"
        elif "apple-ios" in target:
            library = "lib/pdfium.framework/pdfium"
        elif "apple-darwin" in target:
            library = "lib/libpdfium.dylib"
        else:
            library = "lib/libpdfium.so"
        expected = {
            "schema": 1,
            "component": "pdfium",
            "target": target,
            "pdfium": lock["revision"],
            "version": lock["version"],
            "abi": "pdfium-c",
            "linkage": "framework" if "apple-ios" in target else "shared",
            "library": library,
            "features": {"agg": True, "skia": False, "v8": False, "xfa": False},
        }
        for key, value in expected.items():
            if info.get(key) != value:
                raise ValueError(f"Unexpected PDFium {key} for {target}")
        for required in [library, "licenses/pdfium/LICENSE", "include/pdfium/fpdfview.h"]:
            if not (staged / required).is_file():
                raise ValueError(f"Incomplete PDFium SDK: {required}")
        if output.is_dir() and not any(output.iterdir()):
            output.rmdir()
        if output.exists():
            # Reuse only a byte-identical SDK. Do not merge over unrelated files.
            for src in staged.rglob("*"):
                if src.is_file():
                    dst = output / src.relative_to(staged)
                    if not dst.is_file() or dst.is_symlink() or digest(dst) != digest(src):
                        raise ValueError(f"Existing output differs: {dst}. Use a fresh directory.")
        else:
            staged.rename(output)
        return output / library


def main():
    lock = json.loads(LOCK.read_text("utf-8"))
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--target", required=True, choices=lock["sha256"])
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--archive-dir", type=Path, default=Path("target/pdfium/cache"))
    parser.add_argument("--offline", action="store_true")
    args = parser.parse_args()
    filename = f"pdfium-{args.target}.tar.xz"
    archive = args.archive_dir / filename
    url = f"{RELEASES}/{lock['release']}/{filename}"
    obtain(archive, lock["sha256"][args.target], url, args.offline)
    print(unpack(archive, args.output.resolve(), args.target, lock))


if __name__ == "__main__":
    main()
