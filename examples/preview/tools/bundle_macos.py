"""Assemble a local, unsigned macOS app from an existing preview executable."""

import argparse
from pathlib import Path
import plistlib
import shutil
import tempfile
import tomllib


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("licenses", type=Path)
    args = parser.parse_args()

    if not args.executable.is_file() or not args.licenses.is_dir():
        parser.error("Expected an executable file and a directory of license notices")
    name = "PDF 预览"
    destination = args.output / f"{name}.app"
    if destination.exists() or destination.is_symlink():
        parser.error(f"Choose a new destination. {destination} already exists")
    if args.output.resolve().is_relative_to(args.licenses.resolve()):
        parser.error("The output directory cannot be inside the supplied license tree")

    manifest = Path(__file__).resolve().parents[1] / "Cone.toml"
    with manifest.open("rb") as file:
        cone = tomllib.load(file)["cone"]
    info = {
        "CFBundleDevelopmentRegion": "zh_CN",
        "CFBundleDisplayName": name,
        "CFBundleExecutable": cone["name"],
        "CFBundleIdentifier": "org.scoop.examples.pdf-preview",
        "CFBundleInfoDictionaryVersion": "6.0",
        "CFBundleName": name,
        "CFBundlePackageType": "APPL",
        "CFBundleShortVersionString": cone["version"],
        "CFBundleVersion": cone["version"],
        "NSHighResolutionCapable": True,
    }

    args.output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=args.output) as work:
        stage = Path(work) / destination.name
        contents = stage / "Contents"
        binary = contents / "MacOS" / cone["name"]
        binary.parent.mkdir(parents=True)
        shutil.copyfile(args.executable, binary)
        binary.chmod(0o755)
        shutil.copytree(args.licenses, contents / "Resources" / "Licenses")
        (contents / "Info.plist").write_bytes(plistlib.dumps(info))
        stage.rename(destination)
    print(destination)


if __name__ == "__main__":
    main()
