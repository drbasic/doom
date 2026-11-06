#!/usr/bin/env python3
"""Validate all pack records against actual IWAD states and the flash budget."""
import hashlib
import json
import struct
import zlib
from build_smooth_imp import ROOT, wad_lumps
from build_sprite_pack import HEADER, ENTRY, recipes
from sprite_catalog import sprites, states


def main():
    data = (ROOT / "data/sprites.pak").read_bytes()
    magic, count, size, digest, palette_crc, index_crc = HEADER.unpack_from(data)
    lumps = wad_lumps(ROOT / "data/doom.wad")
    assert magic == b"DSPAK01\0" and size == ENTRY.size
    assert digest == hashlib.sha256((ROOT / "data/doom.wad").read_bytes()).digest()
    assert palette_crc == zlib.crc32(lumps["PLAYPAL"][:768])
    assert index_crc == zlib.crc32(data[HEADER.size:HEADER.size+count*size])
    previous, phases = -1, 0
    for i in range(count):
        key, offset, packed, raw_size, crc = ENTRY.unpack_from(data, HEADER.size+i*size)
        assert key > previous and offset >= HEADER.size+count*size and offset+packed <= len(data)
        raw = zlib.decompress(data[offset:offset+packed])
        assert len(raw) == raw_size and zlib.crc32(raw) == crc
        offsets = struct.unpack_from("<17I", raw)
        assert offsets[-1] == len(raw)
        for start in offsets[:16]:
            w,h,_,_ = struct.unpack_from("<hhhh", raw, start)
            assert w > 0 and 0 < h <= 254 and start % 4 == 0
            for x in range(w):
                pos = start + struct.unpack_from("<I", raw, start+8+x*4)[0]
                while raw[pos] != 255:
                    y,n = raw[pos:pos+2]
                    assert n and y+n <= h and pos+n+4 <= len(raw)
                    pos += n+4
            phases += 1
        previous = key
    manifest = json.loads((ROOT / "assets/sprite_pack/manifest.json").read_text())
    assert manifest["pack_sha256"] == hashlib.sha256(data).hexdigest()
    missing = {g["sprite"]:g["missing_neural"] for g in manifest["groups"] if g["missing_neural"]}
    total = sum(p.stat().st_size for p in (ROOT / "data").rglob("*") if p.is_file())
    # Leave room for LittleFS's block and directory overhead, not just payload.
    partition = next(l for l in (ROOT / "partitions.csv").read_text().splitlines() if l.startswith("spiffs,"))
    capacity = int(partition.split(",")[4].strip(), 0)
    print(f"PASS: {count} blocks, {phases} phases, {len(data):,} pack bytes")
    print(f"LittleFS payload {total:,}/{capacity:,} bytes; reserve {capacity-total:,}")
    if missing: print(f"MISSING NEURAL DIRECTIONS: {missing}")
    if total + 512*1024 > capacity: raise SystemExit("LittleFS needs a larger partition or a smaller package")


if __name__ == "__main__": main()
