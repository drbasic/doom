#!/usr/bin/env python3
"""Register neural angle sheets against the canonical Doom sprite coordinates."""
import hashlib
import json
from pathlib import Path

from PIL import Image

from build_smooth_imp import ROOT, encode_patch, wad_lumps
from build_interpolated_imp import original

ANGLES = ("22_5", "67_5", "112_5", "157_5")


def main():
    lumps = wad_lumps(ROOT / "data/doom.wad")
    pal = lumps["PLAYPAL"][:768]
    palette = Image.new("P", (1, 1))
    palette.putpalette(pal)
    folder = ROOT / "assets/imp_angles/full-v1"
    records = []
    atlas = Image.new("RGBA", (7 * 80, 4 * 80))
    for interval, angle in enumerate(ANGLES):
        path = folder / (angle + ".png")
        sheet = Image.open(path).convert("RGBA")
        for pose, letter in enumerate("ABCDEFG"):
            neighbors = []
            for view in (interval + 1, interval + 2):
                name = "TROO" + letter + (str(view) if view in (1, 5)
                                          else str(view) + letter + str(10 - view))
                neighbors.append(original(lumps, name, pal).getchannel("A").getbbox())
            column, row = pose % 4, pose // 4
            cell = sheet.crop((round(column * sheet.width / 4), round(row * sheet.height / 2),
                               round((column + 1) * sheet.width / 4), round((row + 1) * sheet.height / 2)))
            bbox = cell.getchannel("A").point(lambda a: 255 if a >= 128 else 0).getbbox()
            if bbox is None: raise ValueError(f"Missing {angle} {letter}")
            a, b = neighbors
            width = round(((a[2] - a[0]) + (b[2] - b[0])) / 2)
            height = round(((a[3] - a[1]) + (b[3] - b[1])) / 2)
            left = round((a[0] + b[0]) / 2)
            bottom = round((a[3] + b[3]) / 2)
            native = Image.new("RGBA", (80, 80))
            sprite = cell.crop(bbox).resize((width, height), Image.Resampling.NEAREST)
            native.alpha_composite(sprite, (left, bottom - height))
            patch, indexed, alpha = encode_patch(native, palette)
            native = indexed.convert("RGBA")
            native.putalpha(alpha)
            destination = folder / f"{angle}-{letter}.png"
            native.save(destination)
            atlas.alpha_composite(native, (pose * 80, interval * 80))
            records.append({"angle": float(angle.replace("_", ".")), "pose": letter,
                            "source_sha256": hashlib.sha256(path.read_bytes()).hexdigest(),
                            "registered_bounds": [left, bottom - height, left + width, bottom],
                            "native_sha256": hashlib.sha256(patch).hexdigest()})
    atlas.save(folder / "native-keys.png")
    (folder / "registration.json").write_text(json.dumps(records, indent=2) + "\n")
    print("Registered 28 neural poses against neighboring original sprite anchors")


if __name__ == "__main__":
    main()
