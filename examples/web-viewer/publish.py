"""Check the release tree and optionally publish it to the registry bucket."""

import argparse
import os
from pathlib import Path
import re
import subprocess
import tempfile
import time

from release_tree import ASSETS, release_id

PREFIX = "artifacts/pdf-viewer/"
PUBLIC = "https://registry.scoop-lang.org/" + PREFIX
TYPES = {
    ".html": "text/html; charset=utf-8",
    ".css": "text/css; charset=utf-8",
    ".mjs": "text/javascript",
    ".svg": "image/svg+xml",
    ".wasm": "application/wasm",
    ".json": "application/json",
    ".otf": "font/otf",
    ".pdf": "application/pdf",
    ".ofd": "application/ofd",
    ".txt": "text/plain; charset=utf-8",
    ".zip": "application/zip",
}


def validate(site):
    entry = (site / "index.html").read_text()
    (release,) = (site / "releases").iterdir()
    if not re.fullmatch(r"[a-f0-9]{24}", release.name):
        raise ValueError("Expected a content-addressed release")
    prefix = f"releases/{release.name}/"
    expected = {prefix + name for name in ASSETS}
    actual = set()
    for path in site.rglob("*"):
        if path.is_symlink():
            raise ValueError(f"Unexpected symlink: {path}")
        if path.is_file():
            if not path.stat().st_size:
                raise ValueError(f"Empty file: {path}")
            actual.add(path.relative_to(site).as_posix())
    changes = actual ^ (expected | {"index.html"})
    if changes:
        raise ValueError(f"Missing or unexpected release files: {sorted(changes)}")
    if release_id(release) != release.name:
        raise ValueError("Release contents changed after staging")
    for url in re.findall(r'(?:src|href)="([^"]+)"', entry):
        if not url.startswith("./") or url[2:] not in expected:
            raise ValueError(f"Invalid index reference: {url}")
    print(f"Checked {len(expected)} assets in {prefix}", flush=True)
    return sorted(expected)


def upload(path, key, cache):
    subprocess.run(
        [
            "aws",
            "s3api",
            "put-object",
            "--endpoint-url",
            os.environ["R2_ENDPOINT_URL"],
            "--bucket",
            os.environ["R2_BUCKET_NAME"],
            "--key",
            PREFIX + key,
            "--body",
            path,
            "--content-type",
            TYPES[path.suffix],
            "--cache-control",
            cache,
        ],
        stdout=subprocess.DEVNULL,
        check=True,
    )


def verify(path, key, download):
    expected = TYPES[path.suffix].split(";")[0]
    for attempt in range(5):
        result = subprocess.run(
            [
                "curl",
                "-fsS",
                "--max-time",
                "90",
                "--output",
                download,
                "--write-out",
                "%{content_type}",
                PUBLIC + key,
            ],
            capture_output=True,
            text=True,
        )
        if (
            result.returncode == 0
            and result.stdout.split(";")[0] == expected
            and download.read_bytes() == path.read_bytes()
        ):
            print("Verified", PUBLIC + key, flush=True)
            return
        if attempt < 4:
            time.sleep(2**attempt)
    raise RuntimeError(
        f"Public bytes or Content-Type mismatch at {PUBLIC}{key} "
        f"(expected {expected}, got {result.stdout}, {result.stderr})"
    )


def publish(site, assets):
    if (os.environ.get("GITHUB_EVENT_NAME"), os.environ.get("GITHUB_REF")) != (
        "workflow_dispatch",
        "refs/heads/main",
    ):
        raise ValueError("Only a manual main branch run may publish the viewer")
    for name in (
        "AWS_ACCESS_KEY_ID",
        "AWS_SECRET_ACCESS_KEY",
        "R2_BUCKET_NAME",
        "R2_ENDPOINT_URL",
    ):
        if not os.environ.get(name):
            raise ValueError(f"Missing {name}")
    with tempfile.TemporaryDirectory() as tmp:
        download = Path(tmp) / "download"
        # Old tabs continue to address the old release. Never delete that tree.
        for key in assets:
            upload(site / key, key, "public, max-age=31536000, immutable")
            verify(site / key, key, download)
        # R2 has no default index document for trailing-slash paths.
        for key in ("index.html", ""):
            upload(site / "index.html", key, "no-cache")
            verify(site / "index.html", key, download)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("site", type=Path)
    parser.add_argument("--publish", action="store_true")
    args = parser.parse_args()
    assets = validate(args.site)
    if args.publish:
        publish(args.site, assets)
