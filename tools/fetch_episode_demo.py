#!/usr/bin/env python3
"""Prepare the DSDA demo playlist and validate a licensed Ultimate Doom IWAD."""
import argparse
import hashlib
import io
import json
from pathlib import Path
import struct
from urllib.request import urlopen
import zipfile

ROOT = Path(__file__).resolve().parents[1]
IWAD_MD5 = "c4fe9fd920207691a9f493668e0a2083"


def validate_wad(data):
    if len(data) != 12408292 or hashlib.md5(data).hexdigest() != IWAD_MD5:
        raise ValueError("Expected the original Ultimate Doom v1.9 DOOM.WAD")
    magic, count, directory = struct.unpack_from("<4sII", data)
    if magic != b"IWAD" or directory + count * 16 > len(data):
        raise ValueError("Invalid IWAD directory")
    names = {struct.unpack_from("<II8s", data, directory + i * 16)[2].rstrip(b"\0")
             for i in range(count)}
    if not {f"E1M{n}".encode() for n in range(1, 10)} | {b"E4M1"} <= names:
        raise ValueError("Required Ultimate Doom maps are missing")


def validate_demo(data, entry):
    if hashlib.sha256(data).hexdigest() != entry["sha256"]:
        raise ValueError("Unexpected demo SHA-256")
    if list(data[:13]) != [109, 3, entry["episode"], 1, 0, 0, 0, 0, 0, 1, 0, 0, 0]:
        raise ValueError("Expected a single-player v1.9 UV episode demo")
    for offset in range(13, len(data), 4):
        if data[offset] == 0x80:
            ticks = (offset - 13) // 4
            if ticks != entry["ticks"]:
                raise ValueError("Unexpected playback duration")
            return ticks
    raise ValueError("Missing demo end marker")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--iwad", type=Path, default=ROOT / "data/doom.wad")
    args = parser.parse_args()
    wad = args.iwad.read_bytes()
    validate_wad(wad)
    destination = ROOT / "data"
    destination.mkdir(exist_ok=True)
    if args.iwad.resolve() != (destination / "doom.wad").resolve():
        (destination / "doom.wad").write_bytes(wad)
    entries = json.loads((ROOT / "tools/demo_playlist.json").read_text())
    if not 1 <= len(entries) <= 16:
        raise ValueError("Expected 1–16 demos")
    names = set()
    total_ticks = 0
    for entry in entries:
        name = entry["name"]
        if not name.isascii() or not name.isalnum() or not 1 <= len(name) <= 8 or name.upper() in names:
            raise ValueError("Demo names must be unique 1–8 character ASCII lump names")
        names.add(name.upper())
        demo_path = destination / (name + ".lmp")
        if demo_path.exists():
            demo = demo_path.read_bytes()
        else:
            with urlopen(entry["url"], timeout=60) as response:
                archive = zipfile.ZipFile(io.BytesIO(response.read()))
            demo = archive.read(entry["member"])
        ticks = validate_demo(demo, entry)
        if not demo_path.exists():
            demo_path.write_bytes(demo)
        total_ticks += ticks
        print(f"Verified E{entry['episode']} {entry['player']} {entry['time']}: {ticks / 35:.1f}s")
    (destination / "playlist.txt").write_text("".join(f"/{e['name']}.lmp\n" for e in entries))
    print(f"Verified Ultimate Doom v1.9: MD5 {IWAD_MD5}")
    print(f"Playlist: {len(entries)} demos, {total_ticks / 35 / 60:.1f} minutes including intermissions")



if __name__ == "__main__":
    main()
