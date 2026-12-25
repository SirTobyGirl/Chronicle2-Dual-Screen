#!/usr/bin/env python3
"""Draws the "Dual Screen" line under the title logo: port/assets/title/dual-screen-{chronicle,cloud}.png.

    dual_screen_logo.py Risque-Regular.ttf     (OFL, https://fonts.google.com/specimen/Risque)

Own artwork: letters of a free font, set unevenly, stretched and lit to sit with the game's own logo. Nothing of the
disc is used. Needs numpy, scipy and Pillow.
"""
import pathlib
import sys

import numpy as np
from PIL import Image, ImageDraw, ImageFont
from scipy import ndimage as nd

K = 4  # drawn this much larger
WIDTH, HEIGHT = 760, 168
# letter, size, drop of its foot, turn, space after it
LETTERS = [("D", 150, 10, 0, -3), ("U", 104, -4, -2, -2), ("A", 112, 3, 0, -3), ("L", 122, 8, 2, 34),
           ("S", 150, 10, 0, -3), ("C", 104, -3, 0, -2), ("R", 110, 3, -1, -1), ("E", 100, -4, 0, 0),
           ("E", 106, 1, 1, -1), ("N", 124, 8, 0, 0)]
SCALE = 0.86
TALL = 1.3
STYLES = {  # top, middle, foot, mottle, edge
    "chronicle": ((255, 196, 66), (247, 152, 34), (232, 98, 26), 0.13, (62, 24, 8)),
    "cloud": ((255, 226, 74), (255, 198, 22), (240, 150, 14), 0.06, (74, 34, 6)),
}


def letters(font):
    line = Image.new("L", (WIDTH * K * 2, HEIGHT * K), 0)
    x, foot = 60 * K, int(HEIGHT * 0.79) * K
    for char, size, drop, turn, space in LETTERS:
        face = ImageFont.truetype(font, int(size * SCALE * K))
        box = face.getbbox(char, anchor="ls")
        pad = 40 * K
        cell = Image.new("L", (box[2] - box[0] + pad * 2, -box[1] + box[3] + pad * 2), 0)
        ImageDraw.Draw(cell).text((pad - box[0], pad - box[1]), char, font=face, fill=255, anchor="ls")
        cell = cell.resize((cell.width, int(cell.height * TALL)), Image.LANCZOS).rotate(turn, Image.BICUBIC)
        base = int((pad - box[1]) * TALL)
        old = line.crop((x - pad, foot + drop * K - base, x - pad + cell.width, foot + drop * K - base + cell.height))
        line.paste(Image.fromarray(np.maximum(np.asarray(old), np.asarray(cell))), (x - pad, foot + drop * K - base))
        x += box[2] - box[0] + int(space * SCALE * K)
    left, _, right, _ = line.getbbox()
    middle = (left + right) // 2
    if right - left > (WIDTH - 24) * K:
        raise SystemExit("the line is too wide: %d" % ((right - left) // K))
    return np.asarray(line.crop((middle - WIDTH * K // 2, 0, middle + WIDTH * K // 2, HEIGHT * K)), np.float32) / 255


def draw(shape, style):
    top, mid, foot, mottle, edge = STYLES[style]
    shape = np.clip((nd.gaussian_filter(shape, 1.1 * K) - 0.40) * 5 + 0.5, 0, 1)  # a touch heavier, corners softened
    inside = shape > 0.5
    depth = nd.distance_transform_edt(inside) / K
    outside = nd.distance_transform_edt(~inside) / K
    h, w = shape.shape
    y = np.linspace(0, 1, h)[:, None]
    ramp = np.stack([np.interp(y, (0.12, 0.5, 0.9), c) for c in zip(top, mid, foot)], -1)
    rng = np.random.default_rng(2003)
    noise = sum(nd.zoom(rng.normal(size=(h // s + 2, w // s + 2)), s, order=1)[:h, :w] * g
                for s, g in ((40, 0.5), (14, 0.35), (6, 0.25)))
    face = ramp * (1 + mottle * noise[..., None] * np.array([0.5, 1.0, 1.0]))
    # Lit from above on the left: the slope just inside the edge.
    hill = nd.gaussian_filter(np.minimum(depth, 4.0), 0.9 * K)
    gy, gx = np.gradient(hill)
    light = np.clip((gx + gy) * K * 0.75, -1, 1)[..., None]
    face = np.where(light > 0, face + (np.array([255, 244, 190]) - face) * light * 0.55, face * (1 + light * 0.5))
    rim = np.clip(3.4 - outside, 0, 1)  # the dark edge round it
    face_a = shape[..., None]
    rgb = face * face_a + np.array(edge, float) * (1 - face_a)
    alpha = np.maximum(shape, rim)
    cast = nd.shift(np.maximum(shape, rim), (6 * K, 5 * K), order=1)
    cast = nd.gaussian_filter(cast, 2.6 * K) * 0.8
    out = alpha + cast * (1 - alpha)
    rgb = rgb * (alpha / np.maximum(out, 1e-6))[..., None]
    small = lambda a: a.reshape(HEIGHT, K, WIDTH, K, -1).mean((1, 3))
    a = small(out)
    colour = small(rgb * out[..., None]) / np.maximum(a, 1e-6)
    image = np.concatenate([np.clip(colour, 0, 255), a * 255], -1)
    return Image.fromarray(np.round(image).astype(np.uint8), "RGBA")


if __name__ == "__main__":
    folder = pathlib.Path(__file__).resolve().parents[2] / "port/assets/title"
    line = letters(sys.argv[1])
    for name in STYLES:
        draw(line, name).save(folder / f"dual-screen-{name}.png", optimize=True)
