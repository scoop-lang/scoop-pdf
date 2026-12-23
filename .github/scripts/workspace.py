"""Test local workspace members and resolve only third-party code from the registry."""

import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import tomllib


def members():
    paths = tomllib.loads(Path("Cone.toml").read_text("utf-8"))["workspace"]["members"]
    if not paths:
        raise ValueError("Missing workspace members")
    return {p: tomllib.loads(Path(p, "Cone.toml").read_text("utf-8")) for p in paths}


def prepare_graphics(ui, target, sdk, work, version):
    """Reuse the same header selection as the upstream graphics.text package."""
    sys.path.insert(0, str(ui.resolve() / ".github/scripts"))
    from graphics_headers import download, stage

    facts = {
        "x86_64-unknown-linux-gnu": {"os": "linux", "arch": "x86_64", "env": "gnu"},
        "x86_64-pc-windows-msvc-ucrt": {
            "os": "windows",
            "arch": "x86_64",
            "env": "msvc-ucrt",
        },
        "aarch64-apple-darwin": {"os": "darwin", "arch": "aarch64", "env": "none"},
    }
    plan = {
        "matrix": {"include": [{"recipes": ["skia"]}]},
        "targets": [target],
        "facts": {target: facts[target]},
    }
    stage(download(version, work), work, plan, sdk / "lib")


def test(projects, args, work):
    driver = "sco" if os.name == "nt" else "scoop"
    sdk_args = []
    version = {
        data["dependencies"]["scoop:scoop.graphics"]
        for data in projects.values()
        if any(
            isinstance(item, dict)
            and item.get("sysroot", "").startswith("include/skia")
            for item in data.get("native", {}).get("include", [])
        )
    }
    if version:
        if len(version) != 1:
            raise ValueError("Native packages must select the same graphics headers")
        show = subprocess.check_output(["scoopup", "show"], text=True)
        root = next(line[6:] for line in show.splitlines() if line.startswith("Root: "))
        sdk = work / "sysroot"
        shutil.copytree(root, sdk)
        prepare_graphics(args.ui, args.target, sdk, work, version.pop())
        sdk_args = ["--sysroot", str(sdk)]

    if "src/scoop.pdf.reader" in projects:
        prefix = work / "pdfium"
        subprocess.run(
            [
                sys.executable,
                "scripts/prepare_pdfium.py",
                "--target",
                args.target,
                "--output",
                prefix,
            ],
            check=True,
        )
        library = (
            prefix
            / {
                "linux": "lib/libpdfium.so",
                "darwin": "lib/libpdfium.dylib",
                "win32": "bin/pdfium.dll",
            }[sys.platform]
        )
        if not library.is_file():
            raise FileNotFoundError(library)
        os.environ["SCOOP_PDFIUM_LIBRARY"] = str(library)

    workspace = Path("Cone.toml")
    original = workspace.read_bytes()
    try:
        with workspace.open("a", encoding="utf-8") as out:
            print("\n[overrides]", file=out)
            for path, data in projects.items():
                c = data["cone"]
                print(f'"{c["group"]}:{c["name"]}" = {{ path = "{path}" }}', file=out)
        for command in ("check", "test"):
            subprocess.run(
                [driver, command, "--workspace", "--release", *sdk_args], check=True
            )
    finally:
        workspace.write_bytes(original)

    if sys.platform == "linux":
        exercise_examples(driver, projects, work, sdk_args)


def exercise_examples(driver, projects, work, sdk_args):
    """Generate a document, check it with MuPDF, then mount the real UI in Xvfb."""
    pdf = work / "roundtrip.pdf"

    def consumer(example):
        root = work / example
        shutil.copytree(
            Path("examples", example),
            root,
            ignore=shutil.ignore_patterns("target", "Cone.lock"),
        )
        with (root / "Cone.toml").open("a", encoding="utf-8") as manifest:
            print("\n[overrides]", file=manifest)
            for path, data in projects.items():
                c = data["cone"]
                if example == "roundtrip" and c["name"] == "scoop.pdf.ui":
                    continue
                if example == "viewer" and c["name"] == "scoop.pdf.writer":
                    continue
                src = json.dumps(Path(path).resolve().as_posix())
                print(f'"{c["group"]}:{c["name"]}" = {{ path = {src} }}', file=manifest)
        return [driver, "run", root, "--release", *sdk_args, "--", pdf]

    subprocess.run(consumer("roundtrip"), check=True)
    subprocess.run([sys.executable, "examples/roundtrip/verify.py", pdf], check=True)
    env = dict(
        os.environ, GDK_BACKEND="x11", LIBGL_ALWAYS_SOFTWARE="1", SCOOP_RENDERER="gles"
    )
    subprocess.run(
        [
            "dbus-run-session",
            "--",
            "xvfb-run",
            "-a",
            *consumer("viewer"),
            "--self-test",
        ],
        env=env,
        check=True,
        timeout=480,
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    commands.add_parser("tags")
    run = commands.add_parser("test")
    run.add_argument("--target", required=True)
    run.add_argument("--ui", type=Path, required=True)
    args = parser.parse_args()
    projects = members()
    if args.command == "tags":
        tags = []
        for data in projects.values():
            c = data["cone"]
            tags.append(f"{c['group']}/{c['name']}/v{c['version']}")
        print("tags=" + json.dumps(tags))
    else:
        with tempfile.TemporaryDirectory() as work:
            test(projects, args, Path(work))


if __name__ == "__main__":
    main()
