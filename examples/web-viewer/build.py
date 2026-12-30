"""Build a standalone, relocatable viewer from packaged Scoop libraries."""

import argparse
import hashlib
import json
import os
import shutil
import subprocess
import tempfile
import tomllib
from pathlib import Path
from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo

from release_tree import release_id

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
TARGET = "wasm32-unknown-wasmgc"
FONT = "NotoSansCJKsc-Regular.otf"
FONT_SOURCE = (
    "https://raw.githubusercontent.com/scoop-lang/scoop-ui/"
    "a3ad4359d9dff2864c3b470931715d4c21eed695e4e082f5f734c600a9a5b2fb/"
    "src/scoop.ui.component/examples/shadcn/web/fonts/"
)
FONT_FILES = {
    "Gallery-"
    + FONT: "2c76254f6fc379fddfce0a7e84fb5385bb135d3e399294f6eeb6680d0365b74b",
    "Noto-LICENSE.txt": "6a73f9541c2de74158c0e7cf6b0a58ef774f5a780bf191f2d7ec9cc53efe2bf2",
}


def toolchain():
    if "SCOOP_SYSROOT" in os.environ:
        return Path(os.environ["SCOOP_SYSROOT"]).resolve()
    details = subprocess.check_output(["scoopup", "show"], text=True)
    return Path(next(s[6:] for s in details.splitlines() if s.startswith("Root: ")))


def fonts(work, local):
    for name, digest in FONT_FILES.items():
        path = work / name.removeprefix("Gallery-")
        if local:
            shutil.copyfile(local / name, path)
        else:
            subprocess.run(
                [
                    "curl",
                    "-fsSL",
                    "--retry",
                    "4",
                    "--retry-all-errors",
                    FONT_SOURCE + name,
                    "-o",
                    path,
                ],
                check=True,
            )
        if hashlib.sha256(path.read_bytes()).hexdigest() != digest:
            raise ValueError(f"Unexpected font or license: {name}")


def unpack_candidates(directory, work):
    # Each CI artifact contains one source archive and its target-specific archives.
    candidates = {}
    for name in ("scoop.pdf.reader", "scoop.pdf.writer", "scoop.office.ofd"):
        (source,) = directory.glob(f"*/archives/scoop/{name}/*.tar.zst")
        dest = work / name
        dest.mkdir()
        subprocess.run(["tar", "-xf", source, "-C", dest], check=True)
        if name == "scoop.pdf.reader":
            target = (
                source.parent
                / source.name.removesuffix(".tar.zst")
                / f"{TARGET}.tar.zst"
            )
            subprocess.run(["tar", "-xf", target, "-C", dest], check=True)
        candidates[name] = dest
    return candidates


def packages(project, cache, candidates):
    # Release builds resolve dependencies solely from the public registry.
    lock = tomllib.loads((project / "Cone.lock").read_text())
    (resolution,) = lock["resolutions"]
    if resolution["target"] != TARGET or resolution["purpose"] != "production":
        raise ValueError("Expected one production WebAssembly graph")
    result = {}
    for node in resolution["nodes"]:
        source = node["source"]
        coordinate = node["coordinate"]
        if coordinate == resolution["root-coordinate"] or source["kind"] == "sysroot":
            continue
        group, name, version = coordinate.split(":")
        if source["kind"] == "path" and group == "scoop" and name in candidates:
            result[name] = (project / source["path"]).resolve()
            continue
        if source.get("registry") != "https://registry.scoop-lang.org/":
            raise ValueError(f"Unpublished dependency: {coordinate}")
        # Scoop 0.1.10 uses registry-v6/<registry-id>/src/<group>/<name>/<version>.
        (path,) = (cache / "registry-v6").glob(f"*/src/{group}/{name}/{version}")
        result[name] = path
    return result


def pdfium_headers(reader, native):
    manifest = tomllib.loads((reader / "Cone.toml").read_text())
    (include,) = [
        item["path"]
        for item in manifest["native"]["include"]
        if item["when"].get("arch") == "wasm32" and item["when"].get("env") == "wasmgc"
    ]
    shutil.copytree(reader / include / "pdfium", native / "pdfium")


def notices(work, bundle, sdk, dependencies):
    directory = bundle / "licenses"
    directory.mkdir()
    shutil.copyfile(work / "Noto-LICENSE.txt", directory / "Noto-LICENSE.txt")
    shutil.copyfile(HERE / "about.html", directory / "index.html")
    with ZipFile(directory / "notices.zip", "w") as archive:

        def add(name, path):
            # Stable timestamps keep identical assets at the same URL.
            archive.writestr(
                ZipInfo(name), path.read_bytes(), compress_type=ZIP_DEFLATED
            )

        add("pdf/Cone.lock", work / "engine/Cone.lock")
        add("ofd/Cone.lock", work / "ofd/Cone.lock")
        add("Noto-LICENSE.txt", work / "Noto-LICENSE.txt")
        add("scoop/VERSION", sdk / "VERSION")
        for license_file in sorted(ROOT.glob("LICENSE-*")):
            add(license_file.name, license_file)
        for name, root in {"scoop": sdk / "share/licenses", **dependencies}.items():
            for path in sorted(root.rglob("*")):
                if not path.is_file():
                    continue
                rel = path.relative_to(root)
                if (
                    name == "scoop"
                    or rel.parts[0].lower() == "licenses"
                    or path.name.lower().startswith(
                        ("license", "licence", "notice", "copying", "copyright")
                    )
                ):
                    add(f"{name}/{rel.as_posix()}", path)
        included = archive.namelist()
        for prefix in (
            "scoop.pdf.reader/licenses/pdfium/",
            "scoop.graphics/licenses/skia/",
            "scoop.compression/licenses/",
            "scoop/",
        ):
            if not any(
                name.startswith(prefix) and name != "scoop/VERSION" for name in included
            ):
                raise ValueError(f"Missing notices for {prefix}")


def compile_module(name, source, work, bundle, sdk, cache, offline, candidates):
    project = work / name
    for subdir in ("src", "native"):
        shutil.copytree(source / subdir, project / subdir)
    manifest = project / "Cone.toml"
    shutil.copyfile(source / "Cone.toml", manifest)
    if candidates:
        with manifest.open("a", encoding="utf-8") as out:
            print("\n[overrides]", file=out)
            for package, path in candidates.items():
                location = json.dumps(path.as_posix())
                print(f'"scoop:{package}" = {{ path = {location} }}', file=out)
    flags = ["--target", TARGET, "--sysroot", sdk]
    # resolve prepares the source tree. fetch also materializes the locked
    # target-specific static PDFium archive used by the frozen build.
    pm_flags = [*flags, "--package-cache-dir", cache]
    if offline:
        pm_flags.append("--offline")
    for command in ("resolve", "fetch"):
        subprocess.run(["scoop", "pm", command, project, *pm_flags], check=True)
    dependencies = packages(project, cache, candidates)
    resources = []
    if name == "engine":
        pdfium_headers(dependencies["scoop.pdf.reader"], project / "native")
        # Both modules use this URL. Don't ship a second copy of the 16 MiB font.
        resources = ["--web-resource", work / FONT]
    output = work / f"{name}.web"
    subprocess.run(
        [
            "scoop",
            "build",
            project,
            *flags,
            "--package-cache",
            cache,
            "--frozen",
            "--release",
            *resources,
            "-o",
            output,
        ],
        check=True,
    )
    # Scoop also writes lock files and build records next to the output.
    # Only the public Web application directory belongs in the release.
    shutil.copytree(output, bundle / output.name)
    return dependencies


def compile_viewer(work, bundle, offline, candidates):
    sdk = toolchain()
    cache = Path(os.environ.get("SCOOP_PACKAGE_CACHE_DIR", work / "packages")).resolve()
    dependencies = {}
    for name, source in (("engine", HERE), ("ofd", HERE / "ofd")):
        graph = compile_module(
            name, source, work, bundle, sdk, cache, offline, candidates
        )
        for package, path in graph.items():
            if dependencies.setdefault(package, path) != path:
                raise ValueError(f"Different versions of {package} in the two modules")
    notices(work, bundle, sdk, dependencies)


def stage(site, bundle):
    for path in (HERE / "web").iterdir():
        if path.suffix in (".mjs", ".css", ".svg", ".ofd"):
            shutil.copyfile(path, bundle / path.name)
    shutil.copyfile(HERE.parent / "preview/src/guide.pdf", bundle / "guide.pdf")
    release = "releases/" + release_id(bundle)
    html = (HERE / "web/index.html").read_text()
    (site / "releases").mkdir(parents=True)
    shutil.copytree(bundle, site / release)
    (site / "index.html").write_text(html.replace('="./', f'="./{release}/'))
    print(f"Built {site} ({release})")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("site", type=Path, help="new, empty output directory")
    parser.add_argument(
        "--fonts-dir", type=Path, help="reuse the pinned Scoop UI Gallery fonts"
    )
    parser.add_argument(
        "--offline", action="store_true", help="use the local package and font caches"
    )
    parser.add_argument(
        "--candidates", type=Path, help="use the CI package artifacts for a preview"
    )
    args = parser.parse_args()
    if args.offline and not args.fonts_dir:
        parser.error("--offline requires --fonts-dir")
    if args.site.exists() and any(args.site.iterdir()):
        parser.error("output directory must be empty")
    with tempfile.TemporaryDirectory(prefix="scoop-viewer-") as tmp:
        work = Path(tmp)
        bundle = work / "bundle"
        bundle.mkdir()
        fonts(work, args.fonts_dir)
        candidates = unpack_candidates(args.candidates, work) if args.candidates else {}
        compile_viewer(work, bundle, args.offline, candidates)
        stage(args.site, bundle)


if __name__ == "__main__":
    main()
