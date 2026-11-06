#!/usr/bin/env python3
"""Inventory actual Ultimate Doom sprites and state transitions, without changing logic."""
import json
import re
import struct
from pathlib import Path
from PIL import Image, ImageOps
from build_smooth_imp import ROOT, wad_lumps

ANGLES = ("22_5", "67_5", "112_5", "157_5")


def states():
    source = (ROOT / "lib/ESP-DOOM/src/info.c").read_text()
    pattern = r"\{SPR_(\w+),(\d+),(-?\d+),\{([^}]+)\},(S_\w+),0,0\},?\s*//\s*(S_\w+)"
    result = [dict(sprite=s, frame=int(f), tics=int(t), action=a, next=n, name=name)
              for s, f, t, a, n, name in re.findall(pattern, source)]
    assert len(result) == 967, f"State parser missed entries: {len(result)}"
    enum = re.findall(r"^\s*(S_\w+),", (ROOT / "lib/ESP-DOOM/src/info.h").read_text(), re.M)
    assert [s["name"] for s in result] == enum, "State IDs disagree with engine enum"
    for i, state in enumerate(result):
        state["id"] = i
    return result


def sprites(lumps):
    result = {}
    active = False
    for name, data in lumps.items():
        if name == "S_START": active = True; continue
        if name == "S_END": break
        if not active: continue
        group = result.setdefault(name[:4], {})
        for i in range(4, len(name), 2):
            letter, rotation = name[i], int(name[i + 1])
            group[letter, rotation] = (data, i == 6)
    return result


def canvas(group):
    # Bounds in world coordinates retain native anchors for monsters, guns,
    # flying effects and corpses; no rescaling into an 80-pixel imp canvas.
    bounds = []
    for data, flip in group.values():
        w, h, left, top = struct.unpack_from("<hhhh", data)
        x = left if not flip else w - 1 - left
        bounds.append((-x, -top, w - x, h - top))
    left, top = min(b[0] for b in bounds) - 4, min(b[1] for b in bounds) - 4
    right, bottom = max(b[2] for b in bounds) + 4, max(b[3] for b in bounds) + 4
    return (right - left, bottom - top), (-left, -top)


def decode(data, pal):
    w, h, left, top = struct.unpack_from("<hhhh", data)
    image = Image.new("RGBA", (w, h))
    for x in range(w):
        offset = struct.unpack_from("<I", data, 8 + 4 * x)[0]
        while data[offset] != 255:
            y, count = data[offset:offset + 2]
            for j, index in enumerate(data[offset + 3:offset + 3 + count]):
                image.putpixel((x, y + j), tuple(pal[index * 3:index * 3 + 3]) + (255,))
            offset += count + 4
    return image, (left, top)


def pose(group, letter, view, pal):
    size, origin = canvas(group)
    data, flip = group.get((letter, view), group.get((letter, 0), (None, False)))
    if data is None: raise ValueError(f"Missing pose {letter}{view}")
    image, (left, top) = decode(data, pal)
    if flip:
        image = ImageOps.mirror(image)
        left = image.width - 1 - left
    out = Image.new("RGBA", size)
    out.alpha_composite(image, (origin[0] - left, origin[1] - top))
    return out


def inventory(lumps):
    groups = sprites(lumps)
    return {name: {"poses": "".join(sorted({p for p, _ in group})),
                   "directional_poses": "".join(sorted({p for p, r in group if r})),
                   "canvas": canvas(group)[0], "origin": canvas(group)[1],
                   "states": [s for s in states() if s["sprite"] == name]}
            for name, group in groups.items()}


def references(name):
    lumps = wad_lumps(ROOT / "data/doom.wad")
    group, pal = sprites(lumps)[name], lumps["PLAYPAL"][:768]
    letters = "".join(sorted({p for p, r in group if r}))
    rows = (len(letters) + 3) // 4
    for interval, angle in enumerate(ANGLES):
        ref = Image.new("RGBA", (8 * 160, rows * 160))
        for i, letter in enumerate(letters):
            for side in range(2):
                image = pose(group, letter, interval + side + 1, pal)
                image.thumbnail((144, 144), Image.Resampling.NEAREST)
                ref.alpha_composite(image, ((i % 4 * 2 + side) * 160 + (160 - image.width) // 2,
                                            i // 4 * 160 + 144 - image.height))
        ref.save(f"/tmp/{name}-{angle}-ref.png")
    print(name, letters, rows, canvas(group))


def all_references():
    lumps = wad_lumps(ROOT / "data/doom.wad")
    pal = lumps["PLAYPAL"][:768]
    for name, group in sprites(lumps).items():
        letters = "".join(sorted({p for p, r in group if r}))
        if not letters: continue
        ref = Image.new("RGBA", (len(letters) * 160, 5 * 160))
        for view in range(1, 6):
            for i, letter in enumerate(letters):
                image = pose(group, letter, view, pal)
                image.thumbnail((144, 144), Image.Resampling.NEAREST)
                scale = min(144 // image.width, 144 // image.height)
                if scale > 1: image = image.resize((image.width * scale, image.height * scale), Image.Resampling.NEAREST)
                ref.alpha_composite(image, (i * 160 + (160 - image.width) // 2,
                                            (view - 1) * 160 + 150 - image.height))
        ref.save(f"/tmp/{name}-all-ref.png")


if __name__ == "__main__":
    import argparse
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--references")
    parser.add_argument("--all-references", action="store_true")
    args = parser.parse_args()
    if args.all_references:
        all_references()
    elif args.references:
        references(args.references)
    else:
        dest = ROOT / "assets/sprite_sources/catalog.json"
        dest.parent.mkdir(parents=True, exist_ok=True)
        dest.write_text(json.dumps(inventory(wad_lumps(ROOT / "data/doom.wad")), indent=2) + "\n")
        print(dest)
