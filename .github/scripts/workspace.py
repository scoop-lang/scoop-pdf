"""Test local workspace members and resolve only third-party code from the registry."""

import argparse
import json
import os
import shutil
import subprocess
import sys
import tempfile
import tomllib
from contextlib import nullcontext
from pathlib import Path

from integration import run_android_tests, test_environment
from native import headers, pdfium, version_for

ANDROID = "aarch64-linux-android"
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
        ANDROID: {"os": "android", "arch": "aarch64", "env": "bionic"},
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
    if args.suite in ("all", "libraries"):
        test_libraries(driver, projects, args.target, sdk_args, library_args)
        if args.device:
            base = Path("target") / ANDROID / "release" / "scoop"
            products = [
                base / data["cone"]["name"] / "tests" / data["cone"]["name"]
                for data in projects.values()
            ]
            run_android_tests(args.device, products)
    if args.suite == "desktop" or (
        args.suite == "all"
        and sys.platform == "linux"
        and args.target not in (ANDROID, WEB)
    ):
        exercise_examples(driver, projects, work, args.target, sdk_args + library_args)


def test_libraries(driver, projects, target, sdk_args, library_args):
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
        command = [driver, "test", "--workspace", "--release", *sdk_args, *library_args]
        if target == ANDROID:
            command.append("--no-run")
        environment = (
            nullcontext(None)
            if target in (WEB, ANDROID)
            else test_environment(Path.cwd())
        )
        with environment as env:
            subprocess.run(command, check=True, env=env)
    finally:
        workspace.write_bytes(original)


def stage_examples(projects, work, names):
    """Keep products, lockfiles and source overrides out of the checked-out examples."""
    root = work / "examples"
    root.mkdir()
    examples = {}
    for name in names:
        dest = root / name
        shutil.copytree(
            Path("examples", name),
            dest,
            ignore=shutil.ignore_patterns("target", "Cone.lock", ".scoop"),
        )
        examples[name] = tomllib.loads((dest / "Cone.toml").read_text("utf-8"))
    dependencies = {
        key for example in examples.values() for key in example["dependencies"]
    }
    with (root / "Cone.toml").open("w", encoding="utf-8") as manifest:
        print("schema = 1\n[workspace]", file=manifest)
        print(f"members = {json.dumps(list(names))}", file=manifest)
        print(
            '\n[registry]\ndefault = "https://registry.scoop-lang.org/"', file=manifest
        )
        print("\n[overrides]", file=manifest)
        for path, data in projects.items():
            c = data["cone"]
            key = f"{c['group']}:{c['name']}"
            if key in dependencies:
                src = json.dumps(Path(path).resolve().as_posix())
                print(f'"{key}" = {{ path = {src} }}', file=manifest)
    return root, {name: data["cone"] for name, data in examples.items()}


def example_command(driver, projects, work, sdk_args, example, arguments):
    root, _ = stage_examples(projects, work, [example])
    return [driver, "run", root / example, "--release", *sdk_args, "--", *arguments]


def build_examples(driver, projects, work, target, sdk_args):
    # Compile the shared dependency graph once. Window timeouts cover only execution.
    root, cones = stage_examples(projects, work, ["roundtrip", "viewer", "preview"])
    subprocess.run(
        [
            driver,
            "build",
            "--workspace",
            "--release",
            "--enable-stack-trace=true",
            *sdk_args,
        ],
        cwd=root,
        check=True,
    )
    products = root / "target" / target / "release"
    return {
        name: products / cone["group"] / cone["name"] / cone["name"]
        for name, cone in cones.items()
    }


def exercise_examples(driver, projects, work, target, sdk_args):
    """Generate a document, check it with MuPDF, then mount the real UI in Xvfb."""
    tools = build_examples(driver, projects, work, target, sdk_args)
    pdf = work / "roundtrip.pdf"
    subprocess.run([tools["roundtrip"], pdf], check=True, timeout=60)
    subprocess.run([sys.executable, "examples/roundtrip/verify.py", pdf], check=True)
    env = dict(
        os.environ, GDK_BACKEND="x11", LIBGL_ALWAYS_SOFTWARE="1", SCOOP_RENDERER="gles"
    )

    def exercise_window(name, *args):
        command = [tools[name], *args, "--self-test"]
        print(f"Starting {command[0].name} window acceptance", flush=True)
        subprocess.run(
            ["dbus-run-session", "--", "xvfb-run", "-a", *command],
            env=env,
            check=True,
            timeout=120,
        )

    exercise_window("viewer", pdf)
    # Each fresh process gets a different ordering of worker and display callbacks.
    # Every pass is mandatory. Never retry away an intermittent failure.
    for index in range(3):
        print(f"Preview session {index + 1}/3", flush=True)
        exercise_window("preview")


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
    run.add_argument("--device", help="Run Android library tests on this adb serial")
    run.add_argument("--archive-dir", type=Path)
    run.add_argument("--suite", choices=("all", "libraries", "desktop"), default="all")
    args = parser.parse_args()
    if args.command == "test":
        if args.device and args.target != ANDROID:
            parser.error("--device requires an Android target")
        if args.target == ANDROID and args.suite == "desktop":
            parser.error("Desktop examples cannot run on Android")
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
