"""Select flash payload without removing source files from data/."""
import hashlib
from pathlib import Path

ULTIMATE_MD5 = "c4fe9fd920207691a9f493668e0a2083"


def files(root):
    root = Path(root)
    full = root / "doom.wad"
    have_ultimate = (full.is_file() and full.stat().st_size == 12408292
                     and hashlib.md5(full.read_bytes()).hexdigest() == ULTIMATE_MD5)
    return [p for p in sorted(root.rglob("*")) if p.is_file()
            and not (have_ultimate and p == root / "doom1.wad")]


def capacity(partitions):
    line = next(l for l in Path(partitions).read_text().splitlines() if l.startswith("spiffs,"))
    return int(line.split(",")[4].strip(), 0)
