"""Stage exactly the pinned static SDK and provider headers, for CI and packaging."""

import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
import tomllib

PROJECT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(PROJECT / "scripts"))

from prepare_pdfium import prepare  # noqa: E402

REGISTRY = "https://registry.scoop-lang.org"
PROVIDERS = {
    "skia": ("scoop.graphics", "include/skia", "include/core/SkCanvas.h"),
    "openssl": ("scoop.crypto", "openssl/include", "openssl/cms.h"),
}


def source_archive(name, version, work):
    if not re.fullmatch(r"\d+\.\d+\.\d+", version):
        raise ValueError(f"Expected a concrete {name} version")
    curl = ["curl", "-fsSL", "--retry", "4"]
    index_path = f"packages/scoop/{name}.json"
    path = f"archives/scoop/{name}/{version}.tar.zst"
    cache = os.getenv("SCOOP_PDF_REGISTRY_CACHE")
    if cache:
        registry = Path(cache)
        index = json.loads((registry / f"index/scoop/{name}.json").read_bytes())
        archive = registry / f"cache/scoop/{name}/{version}.tar.zst"
    else:
        index = json.loads(subprocess.check_output([*curl, f"{REGISTRY}/{index_path}"]))
        archive = work / "source.tar.zst"
        subprocess.run([*curl, "-o", archive, f"{REGISTRY}/{path}"], check=True)
    rows = [
        row
        for row in index["versions"]
        if row["version"] == version and row["archive"] == path and not row["yanked"]
    ]
    with archive.open("rb") as stream:
        if (
            len(rows) != 1
            or hashlib.file_digest(stream, "sha256").hexdigest() != rows[0]["sha256"]
        ):
            raise ValueError(f"Incorrect {name} source archive for {version}")
    return archive


def headers(component, version, facts, work, output, vendor=None):
    provider, include, required = PROVIDERS[component]
    archive = source_archive(provider, version, work)
    source = work / "source.tar"
    subprocess.run(["zstd", "-dq", archive, "-o", source], check=True)
    base = Path("native/headers") / component
    licenses = Path("licenses") / component
    with tarfile.open(source) as bundle:
        for item in bundle:
            path = Path(item.name)
            if item.isfile() and (
                path == Path("Cone.toml")
                or path.is_relative_to(base)
                or path.is_relative_to(licenses)
            ):
                bundle.extract(item, work, filter="data")
    manifest = tomllib.loads((work / "Cone.toml").read_text("utf-8"))
    if vendor:
        shutil.copytree(work / licenses, vendor / component, dirs_exist_ok=True)
    for target, predicate in facts.items():
        # Providers deduplicate identical trees, so the directory name need
        # not match the consuming target. Always select by the full predicate.
        paths = [
            Path(entry["path"])
            for entry in manifest["native"]["include"]
            if isinstance(entry, dict)
            and entry.get("when") == predicate
            and Path(entry["path"]).parent == base
        ]
        if len(paths) != 1 or not (work / paths[0] / required).is_file():
            raise ValueError(f"Missing or ambiguous {component} headers for {target}")
        shutil.copytree(work / paths[0], output / target / include, dirs_exist_ok=True)


def pdfium(target, work, output, archive_dir=None):
    sdk = work / target
    if archive_dir is None and os.getenv("SCOOP_PDF_ARCHIVE_DIR"):
        archive_dir = Path(os.environ["SCOOP_PDF_ARCHIVE_DIR"])
    library = prepare(target, sdk, archive_dir)
    root = output / target
    shutil.copytree(sdk / "include/pdfium", root / "include/pdfium", dirs_exist_ok=True)
    shutil.copytree(sdk / "licenses", root / "pdfium-licenses", dirs_exist_ok=True)
    # The registry uses a single canonical archive filename, also for COFF.
    shutil.copyfile(library, root / "libscoop_pdfium.a")
    if library.suffix == ".lib":
        shutil.copyfile(library, root / library.name)


def version_for(manifest, component):
    dependency = manifest["dependencies"]["scoop:" + PROVIDERS[component][0]]
    return dependency if isinstance(dependency, str) else dependency["version"]


def main():
    plan = json.loads(os.environ["CONE_PLAN"])
    manifest = tomllib.loads((PROJECT / plan["path"] / "Cone.toml").read_text("utf-8"))
    dest = Path("native")
    matrix = plan["matrix"]["include"]
    for component in {recipe for row in matrix for recipe in row["recipes"]}:
        targets = {
            row["target"]: plan["facts"][row["target"]]
            for row in matrix
            if component in row["recipes"]
        }
        with tempfile.TemporaryDirectory(dir=".") as temp:
            if component == "pdfium":
                for target in targets:
                    pdfium(target, Path(temp), dest)
            elif component in PROVIDERS:
                headers(
                    component,
                    version_for(manifest, component),
                    targets,
                    Path(temp),
                    dest,
                    PROJECT / "vendor",
                )
            else:
                raise ValueError(f"Unexpected component {component}")


if __name__ == "__main__":
    main()
