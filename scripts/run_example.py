"""Run a desktop example against this checkout and a prebuilt static SDK."""

import argparse
import os
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / ".github/scripts"))
from workspace import example_command, members, prepare_inputs  # noqa: E402


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("example", choices=("preview", "roundtrip", "viewer"))
    parser.add_argument("--archive-dir", type=Path)
    options, rest = parser.parse_known_args()
    if rest and rest[0] != "--":
        parser.error("Use -- before arguments for the example")
    if options.archive_dir:
        options.archive_dir = options.archive_dir.resolve()
    os.chdir(ROOT)
    details = subprocess.check_output(["scoopup", "show"], text=True)
    options.target = next(
        line[6:] for line in details.splitlines() if line.startswith("Host: ")
    )
    with tempfile.TemporaryDirectory() as folder:
        work = Path(folder)
        projects = members()
        sdk, libraries = prepare_inputs(projects, options, work)
        driver = "sco" if os.name == "nt" else "scoop"
        command = example_command(
            driver, projects, work, sdk + libraries, options.example, rest[1:]
        )
        subprocess.run(command, check=True)


if __name__ == "__main__":
    main()
