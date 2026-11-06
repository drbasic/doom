#!/usr/bin/env python3
"""Bake all available Ultimate Doom sprite animations into bounded compressed blocks."""
import argparse
import hashlib
import json
import re
import struct
import zlib
from pathlib import Path

from PIL import Image
from build_smooth_imp import ROOT, encode_patch, wad_lumps
from build_interpolated_imp import inbetweens
from sprite_catalog import ANGLES, canvas, pose, sprites, states

HEADER = struct.Struct("<8sII32sII")
ENTRY = struct.Struct("<IIIII")
STEPS = 16


def recipes(lumps):
    groups, all_states = sprites(lumps), states()
    by_name = {s["name"]: s for s in all_states}
    incoming = {s["name"]: [] for s in all_states}
    for s in all_states: incoming[s["next"]].append(s)
    result = []
    for s in all_states:
        group = groups.get(s["sprite"])
        if not group or s["name"] == "S_NULL": continue
        frame = s["frame"] & 0x7fff
        letter = chr(65 + frame)
        if not any(p == letter for p, _ in group): continue
        # Merge duplicate visual states (e.g. two 4-tic chase states per pose)
        # while retaining the original action calls and all simulation timing.
        head, elapsed, visited = s, 0, {s["name"]}
        while s["tics"] > 0:
            prev = [p for p in incoming[head["name"]] if p["sprite"] == s["sprite"]
                    and p["frame"] == s["frame"] and p["tics"] > 0]
            if len(prev) != 1 or prev[0]["name"] in visited: break
            head = prev[0]
            visited.add(head["name"])
            elapsed += head["tics"]
        duration, current, visited = 0, head, set()
        target = s
        while current["tics"] > 0 and current["name"] not in visited:
            visited.add(current["name"])
            duration += current["tics"]
            nxt = by_name[current["next"]]
            target = nxt
            if nxt["sprite"] != s["sprite"] or nxt["frame"] != s["frame"]: break
            current = nxt
        to = target["frame"] & 0x7fff
        # Do not morph a weapon muzzle flash before its actual attack action,
        # nor mix fullbright fire into an unlit pose before the state boundary.
        attack = re.search(r"Attack|Fire|Punch|Saw|BFGSpray", target["action"])
        if (s["tics"] <= 0 or target["sprite"] != s["sprite"]
                or not any(p == chr(65 + to) for p, _ in group)
                or (target["frame"] ^ s["frame"]) & 0x8000 or attack):
            to = frame
        directional = (letter, 0) not in group
        # Death/corpse frames that originally face the camera keep that design.
        if directional != ((chr(65 + to), 0) not in group): to = frame
        result.append(dict(state=s["id"], name=s["name"], sprite=s["sprite"],
                           source=frame, target=to, duration=max(duration, 1),
                           elapsed=elapsed, tics=s["tics"], directional=directional))
    return result


def neural_keys(name, group, pal):
    letters = sorted({p for p, r in group if r})
    if not letters: return {}
    folder = ROOT / "assets/sprite_sources" / name / "full-v1"
    result, registrations = {}, []
    size, origin = canvas(group)
    for interval, angle in enumerate(ANGLES):
        path = folder / (angle + ".png")
        if not path.exists(): continue
        sheet = Image.open(path).convert("RGBA")
        rows = (len(letters) + 3) // 4
        for i, letter in enumerate(letters):
            col, row = i % 4, i // 4
            cell = sheet.crop((round(col * sheet.width / 4), round(row * sheet.height / rows),
                               round((col + 1) * sheet.width / 4), round((row + 1) * sheet.height / rows)))
            bbox = cell.getchannel("A").point(lambda a: 255 if a >= 128 else 0).getbbox()
            if not bbox: raise ValueError(f"Empty neural pose {name} {angle} {letter}")
            neighbors = [pose(group, letter, view, pal).getchannel("A").getbbox()
                         for view in (interval + 1, interval + 2)]
            a, b = neighbors
            width = round((a[2] - a[0] + b[2] - b[0]) / 2)
            height = round((a[3] - a[1] + b[3] - b[1]) / 2)
            left, bottom = round((a[0] + b[0]) / 2), round((a[3] + b[3]) / 2)
            image = Image.new("RGBA", size)
            image.alpha_composite(cell.crop(bbox).resize((width, height), Image.Resampling.NEAREST),
                                  (left, bottom - height))
            result[letter, interval * 2 + 1] = image
            registrations.append(dict(angle=angle, letter=letter, bounds=[left,bottom-height,left+width,bottom],
                                      source_sha256=hashlib.sha256(path.read_bytes()).hexdigest()))
    # Preserve the imp artwork already checked on the panel, including its
    # original world-space anchor (40,64); new pain pose can be provided above.
    if name == "TROO":
        for i, angle in enumerate(ANGLES):
            for letter in "ABCDEFG":
                path = ROOT / "assets/imp_angles/full-v1" / f"{angle}-{letter}.png"
                if path.exists():
                    image = Image.new("RGBA", size)
                    image.alpha_composite(Image.open(path).convert("RGBA"), (origin[0]-40, origin[1]-64))
                    result[letter, i * 2 + 1] = image
    return result, registrations


def block(patches):
    raw = bytearray(4 * (STEPS + 1))
    seen = {}
    for i, patch in enumerate(patches):
        if patch not in seen:
            while len(raw) % 4: raw.append(0)
            seen[patch] = len(raw)
            raw.extend(patch)
        struct.pack_into("<I", raw, 4 * i, seen[patch])
    struct.pack_into("<I", raw, STEPS * 4, len(raw))
    return bytes(raw)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--only", help="Comma-separated prefixes for a staged build")
    parser.add_argument("--require-neural", action="store_true")
    args = parser.parse_args()
    wad = ROOT / "data/doom.wad"
    lumps = wad_lumps(wad)
    groups, pal = sprites(lumps), lumps["PLAYPAL"][:768]
    palette = Image.new("P", (1, 1)); palette.putpalette(pal)
    source = (ROOT / "lib/ESP-DOOM/src/info.c").read_text()
    names = re.findall(r'"(\w{4})"', source.split("char *sprnames[] = {", 1)[1].split("};", 1)[0])
    sprite_ids = {name: i for i, name in enumerate(names)}
    selected = set(args.only.split(",")) if args.only else set(groups)
    all_recipes = [r for r in recipes(lumps) if r["sprite"] in selected]
    entries, blobs, report = [], [], []
    output = ROOT / "assets/sprite_pack"
    output.mkdir(parents=True, exist_ok=True)
    for name in sorted(selected):
        group = groups[name]
        transitions = sorted({(r["source"], r["target"], r["directional"]) for r in all_recipes if r["sprite"] == name})
        # Static decorations/unchanging pickups keep original data in the IWAD.
        directional = any(r for _, r in group)
        if not directional and not any(a != b for a,b,_ in transitions): continue
        keys, registrations = neural_keys(name, group, pal) if directional else ({}, [])
        size, origin = canvas(group)
        missing, count, raw_bytes, compressed_bytes = [], 0, 0, 0
        def key(letter, view):
            if (letter, 0) in group: return pose(group, letter, 0, pal)
            if view % 2 == 0: return pose(group, letter, view // 2 + 1, pal)
            if (letter, view) in keys: return keys[letter, view]
            missing.append((letter, view))
            if args.require_neural: raise ValueError(f"Missing neural {name} {letter} view {view}")
            return pose(group, letter, (view + 1) // 2 + 1, pal)
        for start, end, rotate in transitions:
            for view in (range(9) if rotate else (0,)):
                first, last = key(chr(65 + start), view), key(chr(65 + end), view)
                images = inbetweens(first, last) if start != end else [first] * STEPS
                patches = [encode_patch(image, palette, origin)[0] for image in images]
                raw = block(patches)
                packed = zlib.compress(raw, 9)
                ident = sprite_ids[name] << 24 | start << 16 | end << 8 | view
                entries.append((ident, len(blobs), len(packed), len(raw), zlib.crc32(raw)))
                blobs.append(packed)
                count += 1; raw_bytes += len(raw); compressed_bytes += len(packed)
        report.append(dict(sprite=name, blocks=count, patches=count * STEPS, raw_bytes=raw_bytes,
                           compressed_bytes=compressed_bytes, missing_neural=sorted(set(missing)),
                           canvas=size, origin=origin, registrations=registrations))
        print(f"{name}: {count} blocks, {raw_bytes:,} -> {compressed_bytes:,} bytes, missing={len(set(missing))}", flush=True)
    # Sort for binary search, then place compressed payloads after the index.
    entries.sort()
    offset = HEADER.size + len(entries) * ENTRY.size
    index, payload = bytearray(), bytearray()
    for ident, slot, packed, raw, crc in entries:
        index.extend(ENTRY.pack(ident, offset, packed, raw, crc))
        payload.extend(blobs[slot]); offset += packed
    digest = hashlib.sha256(wad.read_bytes()).digest()
    header = HEADER.pack(b"DSPAK01\0", len(entries), ENTRY.size, digest, zlib.crc32(pal), zlib.crc32(index))
    destination = ROOT / "data/sprites.pak"
    destination.write_bytes(header + index + payload)
    active = {r["sprite"] for r in report}
    lines = ["/* Generated by tools/build_sprite_pack.py; do not edit. */",
             f"#define SMOOTH_PACK_INDEX_CRC UINT32_C(0x{zlib.crc32(index):08x})",
             "static const smooth_recipe_t smooth_recipes[NUMSTATES] = {"]
    for r in all_recipes:
        if r["sprite"] not in active: continue
        base = sprite_ids[r["sprite"]] << 24 | r["source"] << 16 | r["target"] << 8
        lines.append(f'    [{r["name"]}] = {{UINT32_C(0x{base:08x}), {r["duration"]}, {r["elapsed"]}, {int(r["directional"])}, 1}},')
    lines.append("};")
    (ROOT / "lib/ESP-DOOM/src/smooth_sprite_recipes.inc").write_text("\n".join(lines) + "\n")
    manifest = dict(version=1, steps=STEPS, iwad_sha256=digest.hex(), pack_sha256=hashlib.sha256(destination.read_bytes()).hexdigest(),
                    pack_bytes=destination.stat().st_size, index_crc32=zlib.crc32(index), groups=report,
                    states=len([r for r in all_recipes if r["sprite"] in active]),
                    method="neural intermediate directions; bidirectional Farneback temporal interpolation; zlib blocks")
    (output / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")
    print(f"Total: {len(report)} sprite groups, {len(entries)} blocks, {destination.stat().st_size:,} bytes")


if __name__ == "__main__": main()
