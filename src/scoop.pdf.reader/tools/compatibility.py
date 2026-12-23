"""Generate the compatibility expansions used by opt-in PDF search.

Pass the Unicode 18.0.0 UCD directory, e.g. scoop-base-cones/vendor/text_backend/unicode.
This tool is not run at build time. Plain NFC and case folding use scoop.charset.
"""
from functools import cache
from hashlib import sha256
from pathlib import Path
import shutil
from struct import pack
import sys

DATA_SHA256 = "0736451de439ae7baf1425136617da495e09ee5afbe6e394374db7009ea08950"


def generate(ucd: Path, dest: Path) -> None:
    data = (ucd / "UnicodeData.txt").read_bytes()
    if sha256(data).hexdigest() != DATA_SHA256:
        raise SystemExit("Expected Unicode 18.0.0 UnicodeData.txt")
    decomposition = {}
    tagged = set()
    for line in data.decode().splitlines():
        fields = line.split(";")
        code = int(fields[0], 16)
        parts = fields[5].split()
        if not parts:
            continue
        if parts[0].startswith("<"):
            tagged.add(code)
            parts.pop(0)
        decomposition[code] = tuple(int(item, 16) for item in parts)

    @cache
    def expand(code: int) -> str:
        if code not in decomposition:
            return chr(code)
        parts = decomposition[code]
        expanded = "".join(map(expand, parts))
        # Canonical-only subtrees are handled by NFC. A canonical parent
        # with a compatibility descendant still needs a search expansion.
        if code in tagged or expanded != "".join(map(chr, parts)):
            return expanded
        return chr(code)

    records = bytearray()
    values = bytearray()
    for code in sorted(decomposition):
        replacement = expand(code)
        if replacement != chr(code):
            encoded = replacement.encode()
            records.extend(pack("<IHH", code, len(values), len(encoded)))
            values.extend(encoded)
    dest.mkdir(parents=True, exist_ok=True)
    (dest / "compatibility.bin").write_bytes(pack("<I", len(records)) + records + values)
    shutil.copyfile(ucd / "LICENSE", dest / "LICENSE")


if __name__ == "__main__":
    generate(Path(sys.argv[1]), Path(__file__).resolve().parents[1] / "src" / "data")
