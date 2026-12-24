"""Use the pinned Scoop registry tooling with this workspace's extra SDK provider."""

from pathlib import Path
import sys

tools = Path(sys.argv.pop(1)).resolve()
sys.path.insert(0, str(tools / "scripts/registry"))

import native_inputs  # noqa: E402
import release  # noqa: E402

native_inputs.COMPONENTS["pdfium"] = {
    "archives": {"scoop_pdfium": "scoop:scoop.pdf.reader"},
    "headers": ["pdfium"],
    "target-licenses": True,
}
native_inputs.ARCHIVES = native_inputs.archive_catalog(native_inputs.COMPONENTS)

if __name__ == "__main__":
    release.main()
