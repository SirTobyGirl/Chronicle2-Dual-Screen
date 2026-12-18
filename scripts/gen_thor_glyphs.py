#!/usr/bin/env python3
"""Make the AYN Thor face-button atlases from the repo's Xbox atlas (port/assets/glyphs/xbox.png).

The Thor's caps read A (right), B (bottom), X (top), Y (left) and the Android build binds the game's actions by those
letters and draws the Xbox style, whose face glyphs carry the same letters. These atlases are copies of xbox.png with
only the four face glyphs recoloured, one per choice on the first-start screen (ChronicleTwoSetupActivity):

  thor_white.png    white buttons, black letters
  thor_black.png    black buttons, white letters
  thor_rainbow.png  white letters on A red, B yellow, Y green, X blue

Each pixel of a face glyph is split into rim, disc and letter (anti-aliased edges keep their blend) and repainted.
Needs Pillow:  python3 scripts/gen_thor_glyphs.py
"""
import json
import math
import pathlib

from PIL import Image

ROOT = pathlib.Path(__file__).resolve().parent.parent
GLYPHS = ROOT / "port" / "assets" / "glyphs"

# Xbox style rectangles by position name -> the letter on that glyph.
FACES = {"cross": "A", "circle": "B", "square": "X", "triangle": "Y"}
RAINBOW = {"A": (214, 40, 40), "B": (242, 192, 0), "Y": (52, 160, 70), "X": (30, 108, 214)}
DISC = (15, 14, 23)  # the Xbox glyph's disc
RIM_WIDTH = 3.0


def darker(colour, amount=0.55):
    return tuple(int(c * amount) for c in colour)


def scheme(style, letter):
    """(disc, letter, rim) colours for one face glyph."""
    if style == "white":
        return (245, 245, 245), (18, 18, 22), (60, 60, 70)
    if style == "black":
        return DISC, (255, 255, 255), (70, 68, 90)
    colour = RAINBOW[letter]
    return colour, (255, 255, 255), darker(colour)


def mix(a, b, t):
    return tuple(round(x + (y - x) * t) for x, y in zip(a, b))


def recolour(glyph, style, letter):
    width, height = glyph.size
    pixels = glyph.load()
    # The letter's own colour: the pixel farthest from the disc colour.
    letter_colour = max(
        (pixels[x, y][:3] for y in range(height) for x in range(width) if pixels[x, y][3] > 200),
        key=lambda p: sum((c - d) ** 2 for c, d in zip(p, DISC)),
    )
    span = [c - d for c, d in zip(letter_colour, DISC)]
    span_sq = sum(s * s for s in span) or 1
    disc, ink, rim = scheme(style, letter)
    cx, cy, radius = (width - 1) / 2, (height - 1) / 2, min(width, height) / 2
    out = glyph.copy()
    target = out.load()
    for y in range(height):
        for x in range(width):
            r, g, b, a = pixels[x, y]
            if a == 0:
                continue
            distance = math.hypot(x - cx, y - cy)
            if distance >= radius - RIM_WIDTH:
                colour = rim
            else:
                t = sum((c - d) * s for c, d, s in zip((r, g, b), DISC, span)) / span_sq
                colour = mix(disc, ink, min(1.0, max(0.0, t)))
            target[x, y] = (*colour, a)
    return out


def main():
    atlas = Image.open(GLYPHS / "xbox.png").convert("RGBA")
    rects = json.loads((GLYPHS / "glyphs.json").read_text())["styles"]["xbox"]["glyphs"]
    for style in ("white", "black", "rainbow"):
        image = atlas.copy()
        for name, letter in FACES.items():
            x, y, w, h = rects[name]
            image.paste(recolour(atlas.crop((x, y, x + w, y + h)), style, letter), (x, y))
        path = GLYPHS / f"thor_{style}.png"
        image.save(path, optimize=True)
        print("wrote", path.relative_to(ROOT))


if __name__ == "__main__":
    main()
