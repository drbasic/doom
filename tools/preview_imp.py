#!/usr/bin/env python3
"""Render GIF comparisons at 50 FPS with browser-safe 20 ms frame delays."""
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parents[1]
EDGES = ("AB", "BC", "CD", "DA", "AE", "EF", "FG", "GA")


def phase(kind, tick):
    if kind == "walk":
        tick %= 24
        edge = int(tick / 6)
        local, duration = tick - edge * 6, 6
    else:
        tick %= 22
        if tick < 4: edge, local, duration = 4, tick, 4
        elif tick < 8: edge, local, duration = 5, tick - 4, 4
        elif tick < 16: edge, local, duration = 6, tick - 8, 8
        else: edge, local, duration = 7, tick - 16, 6
    return edge, min(15, int(local * 16 / duration))


def render_all(output, previews=None):
    if previews is None:
        atlas = Image.open(output / "preview-source.png").convert("RGBA")
        previews = {(edge, i): atlas.crop((i * 80, row * 80, (i + 1) * 80, (row + 1) * 80))
                    for row, edge in enumerate(EDGES) for i in range(16)}
    font = ImageFont.truetype("/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", 20)

    def make_frame(tick, kinds):
        canvas = Image.new("RGB", (640, 48 + len(kinds) * 352), (24, 24, 24))
        draw = ImageDraw.Draw(canvas)
        draw.text((90, 8), "Оригинал", font=font, fill="white")
        draw.text((380, 8), "Интерполяция", font=font, fill="white")
        for row, kind in enumerate(kinds):
            y = 48 + row * 352
            draw.text((8, y), "Ходьба" if kind == "walk" else "Атака", font=font, fill=(180, 180, 180))
            edge, step = phase(kind, tick)
            original = 5 if edge == 4 else edge
            for x, image in ((0, previews[EDGES[original], 0]), (320, previews[EDGES[edge], step])):
                image = image.resize((320, 320), Image.Resampling.NEAREST)
                canvas.paste(image, (x, y + 32), image)
        return canvas

    for name, kinds, ticks in (("walk", ("walk",), 24), ("attack", ("attack",), 22),
                               ("comparison", ("walk", "attack"), 264)):
        total_ms = round(ticks * 1000 / 35 / 10) * 10
        count = total_ms // 20
        durations = [20] * count
        durations[-1] += total_ms - count * 20
        images = [make_frame((i * 20 / total_ms) * ticks, kinds) for i in range(count)]
        images[0].save(output / (name + ".gif"), save_all=True, append_images=images[1:],
                       duration=durations, loop=0, disposal=1, optimize=True)
        print(output / (name + ".gif"), flush=True)


if __name__ == "__main__":
    render_all(ROOT / "assets/interpolated_imp")
