"""Test local workspace members and resolve only third-party code from the registry."""

import argparse
from contextlib import nullcontext
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import tomllib

from native import headers, pdfium, version_for
from integration import test_environment

WEB = "wasm32-unknown-wasmgc"


def members():
    paths = tomllib.loads(Path("Cone.toml").read_text("utf-8"))["workspace"]["members"]
    if not paths:
        raise ValueError("Missing workspace members")
    return {p: tomllib.loads(Path(p, "Cone.toml").read_text("utf-8")) for p in paths}


def prepare_inputs(projects, work, archive_dir=None, target=None):
    details = subprocess.check_output(["scoopup", "show"], text=True).splitlines()
    host = next(line[6:] for line in details if line.startswith("Host: "))
    # Host identifies the compiler binary. Windows ships a gnullvm-hosted
    # compiler whose default application SDK is MSVC UCRT.
    target = target or ("x86_64-pc-windows-msvc-ucrt" if os.name == "nt" else host)
    root = Path(next(line[6:] for line in details if line.startswith("Root: ")))
    if not (root / "lib" / target).is_dir():
        raise ValueError(f"Missing Scoop target SDK: {target}")
    sdk = work / "sysroot"
    shutil.copytree(root, sdk)
    facts = {
        WEB: {"os": "none", "arch": "wasm32", "env": "wasmgc"},
        "x86_64-unknown-linux-gnu": {"os": "linux", "arch": "x86_64", "env": "gnu"},
        "x86_64-pc-windows-msvc-ucrt": {
            "os": "windows",
            "arch": "x86_64",
            "env": "msvc-ucrt",
        },
        "aarch64-apple-darwin": {"os": "darwin", "arch": "aarch64", "env": "none"},
        "x86_64-apple-darwin": {"os": "darwin", "arch": "x86_64", "env": "none"},
        "aarch64-unknown-linux-gnu": {"os": "linux", "arch": "aarch64", "env": "gnu"},
    }
    providers = {"skia": "writer"}
    if target != WEB:
        providers["openssl"] = "signature"
    for component, name in providers.items():
        version = version_for(projects["src/scoop.pdf." + name], component)
        folder = work / component
        folder.mkdir()
        headers(component, version, {target: facts[target]}, folder, sdk / "lib")
    pdfium(target, work / "pdfium", sdk / "lib", archive_dir)
    return ["--sysroot", str(sdk), "--target", target], [
        "--library-path",
        str(sdk / "lib" / target),
    ]


def test(projects, args, work):
    driver = "sco" if os.name == "nt" else "scoop"
    sdk_args, library_args = prepare_inputs(
        projects, work, args.archive_dir, args.target
    )
    workspace = Path("Cone.toml")
    original = workspace.read_bytes()
    try:
        with workspace.open("a", encoding="utf-8") as out:
            print("\n[overrides]", file=out)
            for path, data in projects.items():
                c = data["cone"]
                print(f'"{c["group"]}:{c["name"]}" = {{ path = "{path}" }}', file=out)
        subprocess.run(
            [driver, "check", "--workspace", "--release", *sdk_args], check=True
        )
        environment = (
            nullcontext(None) if args.target == WEB else test_environment(Path.cwd())
        )
        with environment as env:
            subprocess.run(
                [driver, "test", "--workspace", "--release", *sdk_args, *library_args],
                check=True,
                env=env,
            )
    finally:
        workspace.write_bytes(original)

    if sys.platform == "linux" and args.target != WEB:
        exercise_examples(driver, projects, work, sdk_args + library_args)


def example_command(driver, projects, work, sdk_args, example, arguments):
    root = work / example
    shutil.copytree(
        Path("examples", example),
        root,
        ignore=shutil.ignore_patterns("target", "Cone.lock"),
    )
    required = {
        "roundtrip": {"scoop.pdf", "scoop.pdf.reader", "scoop.pdf.writer"},
        "viewer": {"scoop.pdf", "scoop.pdf.reader", "scoop.pdf.ui"},
        "preview": {
            "scoop.pdf",
            "scoop.pdf.reader",
            "scoop.pdf.ui",
            "scoop.pdf.remote",
            "scoop.pdf.signature",
        },
    }[example]
    with (root / "Cone.toml").open("a", encoding="utf-8") as manifest:
        print("\n[overrides]", file=manifest)
        for path, data in projects.items():
            c = data["cone"]
            if c["name"] in required:
                src = json.dumps(Path(path).resolve().as_posix())
                print(f'"{c["group"]}:{c["name"]}" = {{ path = {src} }}', file=manifest)
    return [driver, "run", root, "--release", *sdk_args, "--", *arguments]


def exercise_examples(driver, projects, work, sdk_args):
    """Generate a document, check it with MuPDF, then mount the real UI in Xvfb."""
    pdf = work / "roundtrip.pdf"

    def consumer(example):
        args = ["--self-test"] if example == "preview" else [pdf]
        return example_command(driver, projects, work, sdk_args, example, args)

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
    subprocess.run(
        ["dbus-run-session", "--", "xvfb-run", "-a", *consumer("preview")],
        env=env,
        check=True,
        timeout=900,
    )


def validate_release_targets(projects):
    """Every platform-specific package ships for the entire locked SDK set."""
    lock = json.loads(Path("scripts/pdfium.lock.json").read_bytes())
    targets = set(lock["sha256"])
    if not targets or not lock["release"]:
        raise ValueError("Release candidates require a published PDFium SDK")
    for project in projects.values():
        cone = project["cone"]
        if cone["name"] == "scoop.pdf":
            continue  # Pure value types have no target restrictions.
        declared = cone["supported-targets"]
        if set(declared) != targets or len(declared) != len(targets):
            raise ValueError(f"Target mismatch between {cone['name']} and PDFium SDKs")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    commands.add_parser("tags")
    run = commands.add_parser("test")
    run.add_argument("--target", required=True)
    run.add_argument("--archive-dir", type=Path)
    args = parser.parse_args()
    projects = members()
    if args.command == "tags":
        validate_release_targets(projects)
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
