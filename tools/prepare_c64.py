"""Prepare the pinned zlib-licensed Chips emulator core for the launcher."""
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[1]
SOURCE = "https://github.com/floooh/chips.git"
REVISION = "7ef8776f637a6424ac615da64de6b968b06de791"


def prepare():
    checkout = ROOT / ".tools/c64-chips"
    checkout.parent.mkdir(exist_ok=True)
    if not checkout.exists():
        subprocess.run(["git", "clone", "--no-checkout", SOURCE, checkout], check=True)
    revision = subprocess.check_output(["git", "-C", checkout, "rev-parse", "HEAD"], text=True).strip()
    if revision != REVISION or not (checkout / "systems/c64.h").is_file():
        subprocess.run(["git", "-C", checkout, "checkout", "--detach", REVISION], check=True)


if __name__ == "__main__":
    prepare()
