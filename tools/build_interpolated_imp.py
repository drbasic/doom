#!/usr/bin/env python3
"""Bake motion-compensated imp animation from original Doom poses, for sixteen directions."""
import argparse
import hashlib
import json
from pathlib import Path
import struct

import cv2
import numpy as np
from PIL import Image

from build_smooth_imp import ROOT, encode_patch, wad_lumps

STEPS = 16
EDGES = ("AB", "BC", "CD", "DA", "AE", "EF", "FG", "GA")


def original(lumps, name, palette):
    data = lumps[name]
    width, height, left, top = struct.unpack_from("<hhhh", data)
    image = Image.new("RGBA", (80, 80))
    for x in range(width):
        offset = struct.unpack_from("<I", data, 8 + x * 4)[0]
        while data[offset] != 255:
            y, count = data[offset], data[offset + 1]
            for j, index in enumerate(data[offset + 3:offset + 3 + count]):
                px, py = 40 - left + x, 64 - top + y + j
                if not (0 <= px < 80 and 0 <= py < 80):
                    raise ValueError(f"{name} does not fit the canonical canvas")
                image.putpixel((px, py), tuple(palette[index * 3:index * 3 + 3]) + (255,))
            offset += count + 4
    return image


def inbetweens(first, last):
    a, b = np.asarray(first), np.asarray(last)
    # Interpolate contours as distances, rather than fading two binary masks.
    # A binary crossfade makes a limb switch abruptly at t=0.5 when flow cannot
    # fully align an occluded foot, producing uneven-looking steps.
    def distance(alpha):
        mask = (alpha >= 128).astype(np.uint8)
        return cv2.distanceTransform(mask, cv2.DIST_L2, 5) - cv2.distanceTransform(1 - mask, cv2.DIST_L2, 5)
    da, db = distance(a[:, :, 3]), distance(b[:, :, 3])
    ga, gb = cv2.cvtColor(a[:, :, :3], cv2.COLOR_RGB2GRAY), cv2.cvtColor(b[:, :, :3], cv2.COLOR_RGB2GRAY)
    forward = cv2.calcOpticalFlowFarneback(ga, gb, None, .5, 4, 17, 5, 7, 1.5, 0)
    backward = cv2.calcOpticalFlowFarneback(gb, ga, None, .5, 4, 17, 5, 7, 1.5, 0)
    yy, xx = np.mgrid[0:a.shape[0], 0:a.shape[1]].astype(np.float32)
    a, b = a.astype(np.float32) / 255, b.astype(np.float32) / 255
    a[:, :, :3] *= a[:, :, 3:4]
    b[:, :, :3] *= b[:, :, 3:4]
    for i in range(STEPS):
        if i == 0:
            yield first.copy()
            continue
        t = i / STEPS
        wa = cv2.remap(a, xx - t * forward[:, :, 0], yy - t * forward[:, :, 1],
                       cv2.INTER_LINEAR, borderMode=cv2.BORDER_CONSTANT)
        wb = cv2.remap(b, xx - (1 - t) * backward[:, :, 0], yy - (1 - t) * backward[:, :, 1],
                       cv2.INTER_LINEAR, borderMode=cv2.BORDER_CONSTANT)
        mixed = wa * (1 - t) + wb * t
        alpha = mixed[:, :, 3:4]
        mixed[:, :, :3] = np.divide(mixed[:, :, :3], alpha,
                                    out=np.zeros_like(mixed[:, :, :3]), where=alpha > 1e-5)
        sda = cv2.remap(da, xx - t * forward[:, :, 0], yy - t * forward[:, :, 1],
                        cv2.INTER_LINEAR, borderMode=cv2.BORDER_CONSTANT, borderValue=-80)
        sdb = cv2.remap(db, xx - (1 - t) * backward[:, :, 0], yy - (1 - t) * backward[:, :, 1],
                        cv2.INTER_LINEAR, borderMode=cv2.BORDER_CONSTANT, borderValue=-80)
        contour = (1 - t) * sda + t * sdb
        # Strong occlusion (especially a standing actor collapsing into a
        # corpse) can make both warped contours miss one another. Preserve a
        # conservative silhouette area instead of producing an empty patch.
        minimum_area = max(1, round(min(np.count_nonzero(da >= 0), np.count_nonzero(db >= 0)) * .35))
        if np.count_nonzero(contour >= 0) < minimum_area:
            contour -= np.partition(contour.ravel(), -minimum_area)[-minimum_area]
        mixed[:, :, 3] = np.clip(.5 + .5 * contour, 0, 1)
        yield Image.fromarray(np.clip(np.rint(mixed * 255), 0, 255).astype(np.uint8))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--iwad", type=Path, default=ROOT / "data/doom.wad")
    args = parser.parse_args()
    lumps = wad_lumps(args.iwad)
    pal = lumps["PLAYPAL"][:768]
    palette = Image.new("P", (1, 1))
    palette.putpalette(pal)
    output = ROOT / "assets/interpolated_imp"
    output.mkdir(parents=True, exist_ok=True)
    unique, indices, seen, frames = [], [], {}, []
    previews = {}
    all_keys = []
    for rotation in range(9):
        if rotation % 2 == 0:
            original_view = rotation // 2 + 1
            source = {letter: original(lumps, "TROO" + letter +
                      (str(original_view) if original_view in (1, 5) else
                       str(original_view) + letter + str(10 - original_view)), pal)
                      for letter in "ABCDEFG"}
        else:
            angle_name = ("22_5", "67_5", "112_5", "157_5")[rotation // 2]
            source = {letter: Image.open(ROOT / "assets/imp_angles/full-v1" /
                      f"{angle_name}-{letter}.png").convert("RGBA") for letter in "ABCDEFG"}
        all_keys.append(source)
        for edge in EDGES:
            for i, image in enumerate(inbetweens(source[edge[0]], source[edge[1]])):
                patch, indexed, alpha = encode_patch(image, palette)
                if patch not in seen:
                    seen[patch] = len(unique)
                    unique.append(patch)
                indices.append(seen[patch])
                frames.append({"rotation": rotation, "edge": edge, "step": i,
                               "patch": seen[patch], "bytes": len(patch)})
                if rotation == 0:
                    native = indexed.convert("RGBA")
                    native.putalpha(alpha)
                    previews[edge, i] = native
        print(f"Baked view {rotation + 1}/9 ({rotation * 22.5} degrees)", flush=True)
    lines = ["/* Generated by tools/build_interpolated_imp.py; do not edit. */"]
    for i, patch in enumerate(unique):
        lines.append(f"static const unsigned char smooth_imp_{i}[] __attribute__((aligned(4))) = {{")
        lines.extend("    " + ", ".join(f"0x{b:02x}" for b in patch[j:j + 16]) + ","
                     for j in range(0, len(patch), 16))
        lines.append("};")
    lines.append("static const unsigned char *const smooth_imp_frames[] = {")
    lines.extend(f"    smooth_imp_{i}," for i in indices)
    lines.append("};")
    lines.append("static const unsigned short smooth_imp_sizes[] = {")
    lines.extend("    " + ", ".join(str(len(unique[i])) for i in indices[j:j + 16]) + ","
                 for j in range(0, len(indices), 16))
    lines.append("};")
    encoded = "\n".join(lines) + "\n"
    (ROOT / "lib/ESP-DOOM/src/smooth_imp_frames.inc").write_text(encoded)
    atlas = Image.new("RGBA", (16 * 80, len(EDGES) * 80))
    for row, edge in enumerate(EDGES):
        for step in range(STEPS):
            atlas.alpha_composite(previews[edge, step], (step * 80, row * 80))
    atlas.save(output / "preview-source.png")
    keys = Image.new("RGBA", (7 * 80, 9 * 80))
    for row, source in enumerate(all_keys):
        for column, letter in enumerate("ABCDEFG"):
            keys.alpha_composite(source[letter], (column * 80, row * 80))
    keys.save(output / "view-keyframes.png")
    from PIL import ImageOps, ImageDraw, ImageFont
    angle_frames = []
    font = ImageFont.truetype("/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", 18)
    for view in range(16):
        image = all_keys[view if view <= 8 else 16 - view]["A"]
        if view > 8:
            mirrored = Image.new("RGBA", (80, 80))
            mirrored.alpha_composite(ImageOps.mirror(image), (1, 0))
            image = mirrored
        canvas = Image.new("RGB", (240, 268), (24, 24, 24))
        ImageDraw.Draw(canvas).text((8, 3), f"{view * 22.5:g} deg", font=font, fill="white")
        image = image.resize((240, 240), Image.Resampling.NEAREST)
        canvas.paste(image, (0, 28), image)
        angle_frames.append(canvas)
    angle_frames[0].save(output / "angles.gif", save_all=True, append_images=angle_frames[1:],
                         duration=400, loop=0, disposal=1)

    from preview_imp import render_all
    render_all(output, previews)
    (output / "manifest.json").write_text(json.dumps({
        "method": "bidirectional Farneback optical flow; premultiplied RGB and signed-distance contours",
        "steps_per_transition": STEPS, "rotations": 9, "display_directions": 16, "frames": len(indices),
        "unique_patches": len(unique), "flash_bytes": sum(map(len, unique)) + 6 * len(indices),
        "palette_sha256": hashlib.sha256(pal).hexdigest(),
        "opencv": cv2.__version__, "numpy": np.__version__, "pillow": Image.__version__,
        "mapping": frames,
    }, indent=2) + "\n")
    print(f"{len(indices)} frames, {len(unique)} unique patches, {sum(map(len, unique))} bytes", flush=True)


if __name__ == "__main__":
    main()
