#!/usr/bin/env python3
"""Download and verify the shareware WAD used by the demo build."""
import hashlib
from pathlib import Path
import struct
from urllib.request import urlopen

ROOT = Path(__file__).resolve().parents[1]
URL = (
    "https://raw.githubusercontent.com/rear16/ESP-DOOM/"
    "92bd5c3968197683041e7917e5f9e709164ba1fd/"
    "examples/Minimal/data/doom1.wad"
)
SHA256 = "1d7d43be501e67d927e415e0b8f3e29c3bf33075e859721816f652a526cac771"


def verify(data):
    if hashlib.sha256(data).hexdigest() != SHA256:
        raise ValueError("Unexpected doom1.wad SHA-256")
    magic, count, offset = struct.unpack_from("<4sII", data)
    if magic != b"IWAD" or offset + count * 16 > len(data):
        raise ValueError("Invalid IWAD directory")
    lumps = {
        struct.unpack_from("<II8s", data, offset + i * 16)[2].rstrip(b"\0")
        for i in range(count)
    }
    if not {b"E1M1", b"DEMO1", b"DEMO2", b"DEMO3"} <= lumps:
        raise ValueError("Shareware maps or attract demos missing")


def main():
    destination = ROOT / "data" / "doom1.wad"
    if destination.exists():
        verify(destination.read_bytes())
        print(f"Verified existing {destination}")
        return
    with urlopen(URL, timeout=60) as response:
        data = response.read()
    verify(data)
    destination.parent.mkdir(parents=True, exist_ok=True)
    destination.write_bytes(data)
    print(f"Downloaded {destination}: {len(data)} bytes, SHA-256 {SHA256}")


if __name__ == "__main__":
    main()
